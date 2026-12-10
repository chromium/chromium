// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <optional>

#include "base/callback_list.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/current_thread.h"
#include "base/test/run_until.h"
#include "base/test/test_timeouts.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/collaboration/messaging/messaging_backend_service_factory.h"
#include "chrome/browser/performance_manager/public/background_tab_loading_policy.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/chrome_tab_restore_service_client.h"
#include "chrome/browser/sessions/session_restore_test_helper.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/sessions/tab_restore_service_load_waiter.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_init_state.h"
#include "chrome/browser/ui/browser_live_tab_context.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_web_contents_delegate/browser_web_contents_delegate.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_action_context_desktop.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/unload_controller.h"
#include "chrome/browser/ui/window_metadata/window_metadata_controller.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/collaboration/public/messaging/empty_messaging_backend_service.h"
#include "components/find_in_page/find_notification_details.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/saved_tab_groups/internal/saved_tab_group_model.h"
#include "components/saved_tab_groups/public/features.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/sessions/content/content_test_helper.h"
#include "components/sessions/core/command_storage_backend.h"
#include "components/sessions/core/command_storage_features.h"
#include "components/sessions/core/command_storage_manager.h"
#include "components/sessions/core/command_storage_manager_test_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_service_impl.h"
#include "components/sessions/core/tab_restore_service_observer.h"
#include "components/sessions/core/tab_restore_types.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_group.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/blink/public/common/features_generated.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/range/range.h"
#include "url/gurl.h"

namespace sessions {
class TabRestoreTest : public InProcessBrowserTest {
 public:
  TabRestoreTest()
      : animation_mode_reset_(gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED)) {
    url1_ = chrome_test_utils::GetTestUrl(
        base::FilePath().AppendASCII("session_history"),
        base::FilePath().AppendASCII("bot1.html"));
    url2_ = chrome_test_utils::GetTestUrl(
        base::FilePath().AppendASCII("session_history"),
        base::FilePath().AppendASCII("bot2.html"));
    os_crypt_async_ = os_crypt_async::GetTestOSCryptAsyncForTesting(true);
  }

  TabRestoreTest(const TabRestoreTest&) = delete;
  TabRestoreTest& operator=(const TabRestoreTest&) = delete;

 protected:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    content::SetupCrossSiteRedirector(embedded_test_server());
  }

  // Adds tabs to the given browser, all navigated to url1_(Uses a file://
  // scheme). Returns the final number of tabs.
  int AddFileSchemeTabs(BrowserWindowInterface* browser, int how_many) {
    int starting_tab_count = browser->GetTabStripModel()->count();

    for (int i = 0; i < how_many; ++i) {
      ui_test_utils::NavigateToURLWithDisposition(
          browser, url1_, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
    }
    int tab_count = browser->GetTabStripModel()->count();
    EXPECT_EQ(starting_tab_count + how_many, tab_count);
    return tab_count;
  }

  // Same as AddSomeTabs but uses the https:// scheme instead of url1_ which
  // uses a file scheme path.
  int AddHTTPSSchemeTabs(BrowserWindowInterface* browser, int num_tabs) {
    int starting_tab_count = browser->GetTabStripModel()->count();

    for (int i = 0; i < num_tabs; ++i) {
      ui_test_utils::NavigateToURLWithDisposition(
          browser,
          GURL(std::string("https://www.") + base::NumberToString(i) +
               std::string(".com")),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
    }
    int tab_count = browser->GetTabStripModel()->count();
    EXPECT_EQ(starting_tab_count + num_tabs, tab_count);
    return tab_count;
  }

  void CloseTab(int index) {
    content::WebContentsDestroyedWatcher destroyed_watcher(
        browser()->tab_strip_model()->GetWebContentsAt(index));
    browser()->tab_strip_model()->CloseWebContentsAt(
        index, TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
    destroyed_watcher.Wait();
  }

  void CloseGroup(const tab_groups::TabGroupId& group) {
    TabStripModel* tab_strip_model = browser()->tab_strip_model();
    int first_tab_in_group =
        tab_strip_model->group_model()->GetTabGroup(group)->ListTabs().start();
    content::WebContentsDestroyedWatcher destroyed_watcher(
        tab_strip_model->GetWebContentsAt(first_tab_in_group));
    browser()->tab_strip_model()->CloseAllTabsInGroup(group);
    destroyed_watcher.Wait();
  }

  // Uses the undo-close-tab accelerator to undo the most recent close
  // operation.
  content::WebContents* RestoreMostRecentlyClosed(
      BrowserWindowInterface* browser) {
    ui_test_utils::AllBrowserTabAddedWaiter tab_added_waiter;
    {
      TabRestoreServiceLoadWaiter waiter(
          TabRestoreServiceFactory::GetForProfile(browser->GetProfile()));
      chrome::RestoreTab(browser);
      waiter.Wait();
    }
    content::WebContents* new_tab = tab_added_waiter.Wait();
    content::WaitForLoadStop(new_tab);
    return new_tab;
  }

  // Uses the undo-close-tab accelerator to undo a close-tab or close-window
  // operation. The newly restored tab is expected to appear in
  // `target_browser`, at the `expected_tabstrip_index`, and to be active. If
  // `target_browser` is null, the restored tab is expected to be created in a
  // new browser.
  std::optional<tab_groups::TabGroupId> RestoreTab(
      BrowserWindowInterface* target_browser,
      int expected_tabstrip_index) {
    const size_t initial_browser_count =
        GlobalBrowserCollection::GetInstance()->GetSize();
    CHECK_GT(initial_browser_count, 0);

    const bool expect_new_window = !target_browser;
    BrowserWindowInterface* browser =
        expect_new_window ? GetLastActiveBrowserWindowInterfaceWithAnyProfile()
                          : target_browser;
    const int initial_tab_count = browser->GetTabStripModel()->count();
    CHECK_GT(initial_tab_count, 0);

    // Restore the tab.
    ui_test_utils::BrowserCreatedObserver browser_created_observer;
    content::WebContents* new_tab = RestoreMostRecentlyClosed(browser);

    if (expect_new_window) {
      browser = browser_created_observer.Wait();
      EXPECT_EQ(initial_browser_count + 1,
                GlobalBrowserCollection::GetInstance()->GetSize());
    } else {
      EXPECT_EQ(initial_tab_count + 1, browser->GetTabStripModel()->count());
    }

    EXPECT_EQ(
        GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(new_tab),
        browser);

    // Get a handle to the restored tab.
    CHECK_GT(browser->GetTabStripModel()->count(), expected_tabstrip_index);

    // Ensure that the tab and window are active.
    EXPECT_EQ(expected_tabstrip_index,
              browser->GetTabStripModel()->active_index());
    std::optional<tab_groups::TabGroupId> restored_group_id =
        browser->GetTabStripModel()->GetTabGroupForTab(
            browser->GetTabStripModel()->GetIndexOfWebContents(new_tab));

    return restored_group_id;
  }

  // Uses the undo-close-tab accelerator to undo a close-group operation. The
  // first tab in the group `expected_group` is expected to appear in
  // `target_browser`, at the `expected_tabstrip_index`.
  tab_groups::TabGroupId RestoreGroup(tab_groups::TabGroupId expected_group,
                                      BrowserWindowInterface* target_browser,
                                      int expected_tabstrip_index) {
    CHECK(target_browser);

    // Get the baseline conditions to compare against post-restore.
    TabStripModel* tab_strip_model = target_browser->GetTabStripModel();
    TabGroupModel* group_model = tab_strip_model->group_model();
    int tab_count = tab_strip_model->count();
    int group_count = group_model->ListTabGroups().size();
    CHECK_GT(tab_count, 0);

    // Restore the group. Returns the last tab in the group that is restored.
    content::WebContents* content = RestoreMostRecentlyClosed(target_browser);
    CHECK(content);

    std::optional<tab_groups::TabGroupId> restored_group_id =
        tab_strip_model->GetTabGroupForTab(
            tab_strip_model->GetIndexOfWebContents(content));
    CHECK(restored_group_id.has_value())
        << "Expected restored tab to be part of a group but wasn't";

    EXPECT_EQ(++group_count,
              static_cast<int>(group_model->ListTabGroups().size()));

    gfx::Range tabs_in_group =
        group_model->GetTabGroup(restored_group_id.value())->ListTabs();

    // Expect the entire group to be restored to the right place.
    EXPECT_EQ(tab_count + static_cast<int>(tabs_in_group.length()),
              tab_strip_model->count());
    EXPECT_EQ(static_cast<int>(tabs_in_group.start()), expected_tabstrip_index);

    return restored_group_id.value();
  }

  void GoBack(BrowserWindowInterface* browser) {
    content::LoadStopObserver observer(
        browser->GetTabStripModel()->GetActiveWebContents());
    chrome::GoBack(browser, ui::mojom::WindowOpenDisposition::kCurrentTab);
    observer.Wait();
  }

  void GoForward(BrowserWindowInterface* browser) {
    content::LoadStopObserver observer(
        browser->GetTabStripModel()->GetActiveWebContents());
    chrome::GoForward(browser, ui::mojom::WindowOpenDisposition::kCurrentTab);
    observer.Wait();
  }

  void EnsureTabFinishedRestoring(content::WebContents* tab) {
    content::NavigationController* controller = &tab->GetController();
    if (!controller->NeedsReload() && !controller->GetPendingEntry() &&
        !tab->IsLoading())
      return;

    content::LoadStopObserver observer(tab);
    observer.Wait();
  }

  void EnableSessionService(
      SessionStartupPref::Type type = SessionStartupPref::Type::DEFAULT) {
    SessionStartupPref pref(type);
    Profile* profile = browser()->GetProfile();
    SessionStartupPref::SetStartupPref(profile, pref);
  }

  void VerifySplitViewInGroup(TabStripModel* tab_strip_model,
                              tab_groups::TabGroupId group,
                              int expected_total_tabs,
                              int expected_grouped_tabs,
                              int expected_split_tabs) {
    EXPECT_EQ(expected_total_tabs, tab_strip_model->count());

    int grouped_tab_count = 0;
    int split_tab_count = 0;
    std::optional<split_tabs::SplitTabId> split_id;

    for (int i = 0; i < tab_strip_model->count(); ++i) {
      if (tab_strip_model->GetTabGroupForTab(i) == group) {
        grouped_tab_count++;
      }
      auto tab_split = tab_strip_model->GetTabAtIndex(i)->GetSplit();
      if (tab_split.has_value()) {
        split_tab_count++;
        EXPECT_EQ(group, tab_strip_model->GetTabGroupForTab(i));
        if (!split_id.has_value()) {
          split_id = tab_split.value();
        } else {
          EXPECT_EQ(split_id.value(), tab_split.value());
        }
      }
    }

    EXPECT_EQ(expected_grouped_tabs, grouped_tab_count);
    EXPECT_EQ(expected_split_tabs, split_tab_count);
    ASSERT_TRUE(split_id.has_value());

    auto splits = tab_strip_model->ListSplits();
    EXPECT_EQ(1u, splits.size());

    split_tabs::SplitTabId expected_split_id = *splits.begin();
    EXPECT_EQ(expected_split_id, split_id.value());

    auto* split_data = tab_strip_model->GetSplitData(expected_split_id);
    ASSERT_TRUE(split_data);
    EXPECT_EQ(static_cast<size_t>(expected_split_tabs),
              split_data->ListTabs().size());
  }

  GURL url1_;
  GURL url2_;

  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;

 private:
  gfx::AnimationTestApi::RenderModeResetter animation_mode_reset_;
};

// Close the end tab in the current window, then restore it. The tab should be
// in its original position, and active.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, Basic) {
  int starting_tab_count = browser()->tab_strip_model()->count();
  int tab_count = AddFileSchemeTabs(browser(), 1);

  int closed_tab_index = tab_count - 1;
  CloseTab(closed_tab_index);
  EXPECT_EQ(starting_tab_count, browser()->tab_strip_model()->count());

  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), closed_tab_index));

  // And make sure everything looks right.
  EXPECT_EQ(starting_tab_count + 1, browser()->tab_strip_model()->count());
  EXPECT_EQ(closed_tab_index, browser()->tab_strip_model()->active_index());
  EXPECT_EQ(url1_,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());
  // Make sure that the navigation type reported is "back_forward" on the
  // duplicated tab.
  EXPECT_EQ(
      "back_forward",
      content::EvalJs(browser()->tab_strip_model()->GetActiveWebContents(),
                      "performance.getEntriesByType('navigation')[0].type"));
}

// Close a tab not at the end of the current window, then restore it. The tab
// should be in its original position, and active.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, MiddleTab) {
  int starting_tab_count = browser()->tab_strip_model()->count();
  AddFileSchemeTabs(browser(), 3);

  // Close one in the middle
  int closed_tab_index = starting_tab_count + 1;
  CloseTab(closed_tab_index);
  EXPECT_EQ(starting_tab_count + 2, browser()->tab_strip_model()->count());

  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), closed_tab_index));

  // And make sure everything looks right.
  EXPECT_EQ(starting_tab_count + 3, browser()->tab_strip_model()->count());
  EXPECT_EQ(closed_tab_index, browser()->tab_strip_model()->active_index());
  EXPECT_EQ(url1_,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());
}

// Close a tab, switch windows, then restore the tab. The tab should be in its
// original window and position, and active.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreToDifferentWindow) {
  int starting_tab_count = browser()->tab_strip_model()->count();
  AddFileSchemeTabs(browser(), 3);

  // Close one in the middle
  int closed_tab_index = starting_tab_count + 1;
  CloseTab(closed_tab_index);
  EXPECT_EQ(starting_tab_count + 2, browser()->tab_strip_model()->count());

  // Create a new browser.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Restore tab into original browser.
  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), closed_tab_index));

  // And make sure everything looks right.
  EXPECT_EQ(starting_tab_count + 3, browser()->tab_strip_model()->count());
  EXPECT_EQ(closed_tab_index, browser()->tab_strip_model()->active_index());
  EXPECT_EQ(url1_,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());
}

// Close a tab, open a new window, close the first window, then restore the
// tab. It should be in a new window.
// If this becomes flaky, use http://crbug.com/40280288
IN_PROC_BROWSER_TEST_F(TabRestoreTest, DISABLED_BasicRestoreFromClosedWindow) {
  // Navigate to url1 then url2.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1_));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url2_));

  // Create a new browser.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the final tab in the first browser.
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  CloseTab(0);
  observer.Wait();

  // Tab should be in a new window.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_NO_FATAL_FAILURE(RestoreTab(/*target_browser=*/nullptr, 0));
  BrowserWindowInterface* const browser = browser_created_observer.Wait();

  content::WebContents* web_contents =
      browser->GetTabStripModel()->GetActiveWebContents();
  // And make sure the URLs match.
  EXPECT_EQ(url2_, web_contents->GetURL());
  GoBack(browser);
  EXPECT_EQ(url1_, web_contents->GetURL());
}

#if BUILDFLAG(IS_WIN)
// Flakily times out: http://crbug.com/40960786
#define MAYBE_DontLoadRestoredTab DISABLED_DontLoadRestoredTab
#else
#define MAYBE_DontLoadRestoredTab DontLoadRestoredTab
#endif

// Restore a tab then make sure it doesn't restore again.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, MAYBE_DontLoadRestoredTab) {
  // Add two tabs
  int starting_tab_count = browser()->tab_strip_model()->count();
  AddFileSchemeTabs(browser(), 2);
  ASSERT_EQ(browser()->tab_strip_model()->count(), starting_tab_count + 2);

  // Close one of them.
  CloseTab(0);
  ASSERT_EQ(browser()->tab_strip_model()->count(), starting_tab_count + 1);

  // Restore it.
  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), 0));
  ASSERT_EQ(browser()->tab_strip_model()->count(), starting_tab_count + 2);

  // Make sure that there's nothing else to restore.
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  EXPECT_TRUE(service->entries().empty());
}

// Open a window with multiple tabs, close a tab, then close the window.
// Restore both and make sure the tab goes back into the window.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreWindowAndTab) {
  int starting_tab_count = browser()->tab_strip_model()->count();
  AddFileSchemeTabs(browser(), 3);

  // Close one in the middle
  int closed_tab_index = starting_tab_count + 1;
  CloseTab(closed_tab_index);
  EXPECT_EQ(starting_tab_count + 2, browser()->tab_strip_model()->count());

  // Create a new browser.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the first browser.
  const int active_tab_index = browser()->tab_strip_model()->active_index();
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Restore the first window. The expected_tabstrip_index (second argument)
  // indicates the expected active tab.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_NO_FATAL_FAILURE(
      RestoreTab(/*target_browser=*/nullptr, active_tab_index));
  BrowserWindowInterface* const browser = browser_created_observer.Wait();
  EXPECT_EQ(starting_tab_count + 2, browser->GetTabStripModel()->count());

  // Restore the closed tab.
  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser, closed_tab_index));
  EXPECT_EQ(starting_tab_count + 3, browser->GetTabStripModel()->count());
  EXPECT_EQ(url1_,
            browser->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// Open a window with two tabs, close both (closing the window), then restore
// both. Make sure both restored tabs are in the same window.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreIntoSameWindow) {
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url1_, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  // Navigate the rightmost one to url2_ for easier identification.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url2_, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Create a new browser.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close all but one tab in the first browser, left to right.
  while (browser()->tab_strip_model()->count() > 1)
    CloseTab(0);

  // Close the last tab, closing the browser.
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  CloseTab(0);
  observer.Wait();
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Restore the last-closed tab into a new window.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_NO_FATAL_FAILURE(RestoreTab(/*target_browser=*/nullptr, 0));
  BrowserWindowInterface* const browser = browser_created_observer.Wait();
  EXPECT_EQ(1, browser->GetTabStripModel()->count());
  EXPECT_EQ(url2_,
            browser->GetTabStripModel()->GetActiveWebContents()->GetURL());

  // Restore the next-to-last-closed tab into the same window.
  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser, 0));
  EXPECT_EQ(2, browser->GetTabStripModel()->count());
  EXPECT_EQ(url1_,
            browser->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// Open a window with two tabs, close the window, then restore the window.
// Ensure that the restored window has the expected bounds.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreWindowBounds) {
  // Create a browser window with two tabs.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url1_, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url2_, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Create a second browser window.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Deliberately change the bounds of the first window to something different.
  gfx::Rect bounds = browser()->GetWindow()->GetBounds();
  bounds.set_width(700);
  bounds.set_height(480);
  bounds.Offset(20, 20);
  browser()->GetWindow()->SetBounds(bounds);
  gfx::Rect bounds2 = browser()->GetWindow()->GetBounds();
  ASSERT_EQ(bounds, bounds2);

  // Close the first window.
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Check that the TabRestoreService has the contents of the closed window and
  // the correct bounds.
  BrowserWindowInterface* const browser =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser->GetProfile());
  const sessions::TabRestoreService::Entries& entries = service->entries();
  EXPECT_EQ(1u, entries.size());
  sessions::tab_restore::Entry* entry = entries.front().get();
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entry->type);
  sessions::tab_restore::Window* entry_win =
      static_cast<sessions::tab_restore::Window*>(entry);
  EXPECT_EQ(bounds, entry_win->bounds);
  auto& tabs = entry_win->tabs;
  EXPECT_EQ(2u, tabs.size());

  // Restore the window. Ensure that a second window is created, that is has 2
  // tabs, and that it has the expected bounds.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  service->RestoreMostRecentEntry(BrowserLiveTabContext::From(browser));
  BrowserWindowInterface* const new_browser = browser_created_observer.Wait();
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(2, new_browser->GetTabStripModel()->count());
  // We expect the overridden bounds to the browser window to have been
  // specified at window creation. The actual bounds of the window itself may
  // change as the browser refuses to create windows that are offscreen, so will
  // adjust bounds slightly in some cases.
  EXPECT_EQ(bounds, BrowserInitState::From(new_browser)->override_bounds());
}

// Close a group not at the end of the current window, then restore it. The
// group should be at the end of the tabstrip.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreGroup) {
  // Manually add tabs since TabGroupsSave filters out file urls since those
  // links can expose user data and or trigger automatic downloads.
  AddHTTPSSchemeTabs(browser(), 3);

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});
  CloseGroup(group);

  tab_groups::TabGroupId restored_group_id = RestoreGroup(group, browser(), 2);
  const TabGroupModel* group_model =
      browser()->tab_strip_model()->group_model();
  EXPECT_EQ(group_model->GetTabGroup(restored_group_id)->ListTabs(),
            gfx::Range(2, 4));
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       PRE_RestoringAllTabsInWindowRemovesEntryFromService) {
  AddFileSchemeTabs(browser(), 1);
  EXPECT_EQ(2, browser()->tab_strip_model()->count());
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       RestoringAllTabsInWindowRemovesEntryFromService) {
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  EXPECT_EQ(1u, service->entries().size());

  sessions::tab_restore::Entry* entry = service->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::WINDOW, entry->type);

  auto* window = static_cast<sessions::tab_restore::Window*>(entry);
  ASSERT_EQ(2u, window->tabs.size());

  SessionID tab_1_id = window->tabs[0]->id;
  SessionID tab_2_id = window->tabs[1]->id;

  // Restoring the first tab from the window should keep the window entry.
  service->RestoreEntryById(BrowserLiveTabContext::From(browser()), tab_1_id,
                            ui::mojom::WindowOpenDisposition::kNewWindow);
  EXPECT_EQ(1u, service->entries().size());

  // Restoring the last tab from the window should remove the window entry.
  service->RestoreEntryById(BrowserLiveTabContext::From(browser()), tab_2_id,
                            ui::mojom::WindowOpenDisposition::kNewWindow);
  EXPECT_EQ(0u, service->entries().size());
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       RestoringAllTabsInGroupRemovesEntryFromService) {
  AddFileSchemeTabs(browser(), 3);

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});
  CloseGroup(group);

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  EXPECT_EQ(1u, service->entries().size());

  sessions::tab_restore::Entry* entry = service->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::GROUP, entry->type);

  auto* tab_group = static_cast<sessions::tab_restore::Group*>(entry);
  ASSERT_EQ(2u, tab_group->tabs.size());

  SessionID tab_1_id = tab_group->tabs[0]->id;
  SessionID tab_2_id = tab_group->tabs[1]->id;

  // Restoring the first tab from the group should keep the group entry.
  service->RestoreEntryById(BrowserLiveTabContext::From(browser()), tab_1_id,
                            ui::mojom::WindowOpenDisposition::kCurrentTab);
  EXPECT_EQ(1u, service->entries().size());

  // Restoring the last tab from the group should remove the group entry.
  service->RestoreEntryById(BrowserLiveTabContext::From(browser()), tab_2_id,
                            ui::mojom::WindowOpenDisposition::kCurrentTab);
  EXPECT_EQ(0u, service->entries().size());
}

// Verifies that restoring a grouped tab in a browser that does not support tab
// groups, does restore the tab but does not recreate the group.
IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       RestoreGroupInBrowserThatDoesNotSupportGroups) {
  // Create a browser that does not support groups and try to restore a
  // grouped tab. This should restore the tab and not recreate the group.
  BrowserWindowCreateParams app_browser_params =
      BrowserWindowCreateParams::CreateForApp(
          "App Name", /*trusted_source=*/true, gfx::Rect(),
          browser()->GetProfile(), /*user_gesture=*/false);
  BrowserWindowInterface* app_browser =
      CreateBrowserWindow(std::move(app_browser_params));
  EXPECT_FALSE(app_browser->GetTabStripModel()->group_model());

  // Create a tab entry with a group and add it to TabRestoreService directly.
  auto service = std::make_unique<sessions::TabRestoreServiceImpl>(
      std::make_unique<ChromeTabRestoreServiceClient>(
          app_browser->GetProfile()),
      app_browser->GetProfile()->GetPrefs(), nullptr, os_crypt_async_.get());

  tab_groups::TabGroupId group_id = tab_groups::TabGroupId::GenerateNew();
  std::unique_ptr<sessions::tab_restore::Tab> tab =
      std::make_unique<sessions::tab_restore::Tab>();
  tab->current_navigation_index = 0;
  tab->group = group_id;
  tab->navigations.push_back(
      sessions::ContentTestHelper::CreateNavigation("https://1.com", "1"));
  tab->group_visual_data = tab_groups::TabGroupVisualData(
      u"Group Title", tab_groups::TabGroupColorId::kBlue);

  service->mutable_entries()->push_front(std::move(tab));

  EXPECT_EQ(1u, service->entries().size());
  EXPECT_EQ(0, app_browser->tab_strip_model()->count());

  service->RestoreMostRecentEntry(BrowserLiveTabContext::From(app_browser));

  EXPECT_EQ(0u, service->entries().size());
  EXPECT_EQ(1, app_browser->tab_strip_model()->count());
}

// Close a grouped tab, then the entire group. Restore both. The group should be
// opened at the end of the tabstrip.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreGroupedTabThenGroup) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  // Manually add tabs since TabGroupsSave filters out file urls since those
  // links can expose user data and or trigger automatic downloads.
  AddHTTPSSchemeTabs(browser(), 3);

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2, 3});

  CloseTab(2);
  CloseGroup(group);
  tab_groups::TabGroupId restored_group_id = RestoreGroup(group, browser(), 1);

  // Restored at its original index in the group, even though the group was
  // closed and reopened.
  const int expected_tabstrip_index = 2;
  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), expected_tabstrip_index));

  EXPECT_EQ(browser()
                ->tab_strip_model()
                ->group_model()
                ->GetTabGroup(restored_group_id)
                ->ListTabs(),
            gfx::Range(1, 4));
}

// Close a group that contains all tabs in a window, resulting in the window
// closing. Then restore the group. The window should be recreated with the
// group intact.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreGroupInNewWindow) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  // Navigate the first tab to something other than about:blank since that
  // cannot be saved in tab groups properly.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("https://www.1.com")));

  // Add all tabs in the starting browser to a group.
  browser()->tab_strip_model()->AddToNewGroup({0});

  // Create a new browser.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the original group, which closes the original window. We spawn a new
  // tab if the group is the only element in the browser and is closing. This
  // prevents the browser from actually closing, so we close it manually
  // instead.
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Restore the original group, which should create a new window.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  std::optional<tab_groups::TabGroupId> restored_group_id =
      RestoreTab(/*target_browser=*/nullptr, 0);
  BrowserWindowInterface* const browser = browser_created_observer.Wait();
  ASSERT_TRUE(restored_group_id.has_value());

  EXPECT_EQ(1, browser->GetTabStripModel()->count());

  const TabGroupModel* group_model = browser->GetTabStripModel()->group_model();
  EXPECT_EQ(group_model->GetTabGroup(restored_group_id.value())->ListTabs(),
            gfx::Range(0, 1));
}

// |context| will be NULL in cases where one isn't already available (eg,
// when invoked on Mac OS X with no windows open). In this case, a
// new browser into which groups are restored should be created.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoringGroupWhileBrowserIsClosed) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  AddFileSchemeTabs(browser(), 1);
  ASSERT_EQ(2, browser()->tab_strip_model()->count());
  const auto group_id = browser()->tab_strip_model()->AddToNewGroup({0, 1});
  CloseGroup(group_id);

  const sessions::TabRestoreService::Entries& entries = service->entries();
  ASSERT_GE(entries.size(), 1u);
  ASSERT_EQ(sessions::tab_restore::Type::GROUP, entries.front()->type);

  // Restore without having any context (simulates the case when no browser is
  // currently open)
  ui_test_utils::BrowserCreatedObserver restored_browser_observer;
  service->RestoreEntryById(nullptr, entries.front()->id,
                            ui::mojom::WindowOpenDisposition::kUnknown);
  BrowserWindowInterface* const restored_window =
      restored_browser_observer.Wait();

  // A new window should have opened.
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Verify it contains the group.
  TabStripModel* restored_model = restored_window->GetTabStripModel();
  EXPECT_EQ(2, restored_model->count());
  for (int i = 0; i < restored_model->count(); i++) {
    EXPECT_TRUE(restored_model->GetTabGroupForTab(i).has_value());
  }
}

// Close a group that contains a tab with an unload handler. Reject the
// unload handler, resulting in the tab not closing while the group does. Then
// restore the group. The group should restore intact and duplicate the
// still-open tab.
// TODO(crbug.com/40750891): Run unload handlers before the group is closed.

// TODO(crbug.com/394745724): Fails on Mac
#if BUILDFLAG(IS_MAC)
#define MAYBE_RestoreGroupWithUnloadHandlerRejected \
  DISABLED_RestoreGroupWithUnloadHandlerRejected
#else
#define MAYBE_RestoreGroupWithUnloadHandlerRejected \
  RestoreGroupWithUnloadHandlerRejected
#endif
IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       MAYBE_RestoreGroupWithUnloadHandlerRejected) {
  class OnceGroupDeletionWaiter : public TabStripModelObserver {
   public:
    explicit OnceGroupDeletionWaiter(TabStripModel* tab_strip_model)
        : tab_strip_model_(tab_strip_model) {
      tab_strip_model_->AddObserver(this);
    }

    ~OnceGroupDeletionWaiter() override {
      tab_strip_model_->RemoveObserver(this);
    }

    void Wait() {
      if (!called_) {
        run_loop_.Run();
      }
    }
    void OnTabGroupChanged(const TabGroupChange& change) override {
      if (change.type == TabGroupChange::Type::kClosed) {
        called_ = true;
        run_loop_.Quit();
      }
    }

   private:
    bool called_ = false;
    base::RunLoop run_loop_;
    raw_ptr<TabStripModel> tab_strip_model_;
  };

  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  const char kUnloadHTML[] =
      "<html><body>"
      "<script>window.onbeforeunload=function(e){return 'foo';}</script>"
      "</body></html>";
  GURL unload_url = GURL(std::string("data:text/html,") + kUnloadHTML);

  // Set up the tabstrip with:
  // 0: An ungrouped tab (already present).
  // 1: A grouped tab.
  // 2: A grouped tab with an unload handler.

  AddHTTPSSchemeTabs(browser(), 1);

  // Add the unload handler tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), unload_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});

  TabGroupModel* group_model = browser()->tab_strip_model()->group_model();
  ASSERT_EQ(group_model->GetTabGroup(group)->ListTabs(), gfx::Range(1, 3));
  ASSERT_EQ(browser()->tab_strip_model()->count(), 3);

  // Attempt to close the group. Group close is not going to be possible due
  // to the tab that has the unload handler, and will therefore leave that tab
  // in the tabstrip. The group will then be ungrouped. The tab that had the
  // unload handler will no longer have a group.
  content::PrepContentsForBeforeUnloadTest(
      browser()->tab_strip_model()->GetWebContentsAt(2));
  ASSERT_EQ(browser()->tab_strip_model()->group_model()->ListTabGroups().size(),
            1u);

  OnceGroupDeletionWaiter group_deletion_waiter(browser()->tab_strip_model());
  CloseGroup(group);

  javascript_dialogs::AppModalDialogController* dialog =
      ui_test_utils::WaitForAppModalDialog();
  dialog->view()->CancelAppModalDialog();

  // Group deletion should be called on the group.
  group_deletion_waiter.Wait();

  // The group should have ungrouped.
  EXPECT_FALSE(
      browser()->tab_strip_model()->group_model()->ContainsTabGroup(group));
  EXPECT_EQ(browser()->tab_strip_model()->count(), 2);
  EXPECT_EQ(browser()->tab_strip_model()->group_model()->ListTabGroups().size(),
            0u);

  // Restore the group, which will restore all tabs, including one that is now
  // a duplicate of the unclosed tab.
  tab_groups::TabGroupId restored_group_id = RestoreGroup(group, browser(), 2);
  EXPECT_EQ(browser()->tab_strip_model()->group_model()->ListTabGroups().size(),
            1u);

  EXPECT_EQ(group_model->GetTabGroup(restored_group_id)->ListTabs(),
            gfx::Range(2, 4));
  EXPECT_EQ(browser()->tab_strip_model()->count(), 4);

  // Close the tab with the unload handler, otherwise it will prevent test
  // cleanup.
  browser()->tab_strip_model()->CloseAllTabs();
  dialog = ui_test_utils::WaitForAppModalDialog();
  dialog->view()->AcceptAppModalDialog();
}

// Simulates rejecting the unload handle on a single grouped tab when:
// - The group is closing - in this case we should ungroup the tabs
// - The group is not closing - in this case we should do nothinig
// This is a regression test. See crbug.com/370559961 for more info.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, KeepTabWhenUnloadHandlerRejected) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  // We must manually add non file:// tabs since we filter out urls which could
  // expose user data on other devices when we add them to the saved group. We
  // also protect from triggering automatic downloads this way.
  AddHTTPSSchemeTabs(browser(), 2);

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});

  TabGroupModel* group_model = browser()->tab_strip_model()->group_model();
  TabGroup* tab_group = group_model->GetTabGroup(group);
  ASSERT_EQ(browser()->tab_strip_model()->count(), 3);
  ASSERT_EQ(tab_group->ListTabs(), gfx::Range(1, 3));
  ASSERT_EQ(group_model->ListTabGroups().size(), 1u);

  content::WebContents* contents_with_unload_handler =
      browser()->tab_strip_model()->GetWebContentsAt(2);

  TabRestoreService* trs =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  {
    // Simulates:
    // - Closing a grouped tab in a group that is not in the process of closing.
    // - Rejecting the unload dialog by calling
    // UnloadController::BeforeUnloadFired.
    tab_group->SetGroupIsClosing(false);

    UnloadController::From(browser())->BeforeUnloadFired(
        contents_with_unload_handler, /*proceed=*/false);

    // The group should be left in tact.
    EXPECT_TRUE(group_model->ContainsTabGroup(group));
    EXPECT_EQ(group_model->ListTabGroups().size(), 1u);
    EXPECT_EQ(browser()->tab_strip_model()->count(), 3);

    // Verify there are no entries in TabRestore.
    EXPECT_TRUE(trs->entries().empty());
  }

  {
    // Simulates:
    // - Closing a grouped tab in a group that is in the process of closing.
    // - Rejecting the unload dialog by calling
    // UnloadController::BeforeUnloadFired.
    tab_group->SetGroupIsClosing(true);

    UnloadController::From(browser())->BeforeUnloadFired(
        contents_with_unload_handler, /*proceed=*/false);

    // The group should be removed but tabs left in tact.
    EXPECT_FALSE(group_model->ContainsTabGroup(group));
    EXPECT_EQ(group_model->ListTabGroups().size(), 0u);
    EXPECT_EQ(browser()->tab_strip_model()->count(), 3);

    // Verify there are no entries in TabRestore.
    EXPECT_TRUE(trs->entries().empty());
  }
}

// Close a group that contains a tab with an unload handler. Accept the
// unload handler, resulting in the tab (and group) closing anyway. Then restore
// the group. The group should restore intact with no duplicates.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreGroupWithUnloadHandlerAccepted) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  const char kUnloadHTML[] =
      "<html><body>"
      "<script>window.onbeforeunload=function(e){return 'foo';}</script>"
      "</body></html>";
  GURL unload_url = GURL(std::string("data:text/html,") + kUnloadHTML);

  // Set up the tabstrip with:
  // 0: An ungrouped tab (already present).
  // 1: A grouped tab.
  // 2: A grouped tab with an unload handler.
  AddFileSchemeTabs(browser(), 1);
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), unload_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});

  const TabGroupModel* group_model =
      browser()->tab_strip_model()->group_model();
  ASSERT_EQ(group_model->GetTabGroup(group)->ListTabs(), gfx::Range(1, 3));
  ASSERT_EQ(browser()->tab_strip_model()->count(), 3);

  // Close the group, then accept the unload handler and wait for the tab to
  // close.
  content::WebContents* tab_with_unload_handler =
      browser()->tab_strip_model()->GetWebContentsAt(2);
  content::PrepContentsForBeforeUnloadTest(tab_with_unload_handler);
  content::WebContentsDestroyedWatcher destroyed_watcher(
      tab_with_unload_handler);
  CloseGroup(group);
  javascript_dialogs::AppModalDialogController* dialog =
      ui_test_utils::WaitForAppModalDialog();
  dialog->view()->AcceptAppModalDialog();
  destroyed_watcher.Wait();

  // Restore the group, which should restore the original group intact.
  tab_groups::TabGroupId restored_group_id = RestoreGroup(group, browser(), 1);

  // The 2 additional tabs come from the tabs that do not have a standard
  // https://www domain. For TabGroupsSave we do not store these to prevent
  // cross device attacks / information leaks which could disadvantage the user.
  EXPECT_EQ(group_model->GetTabGroup(restored_group_id)->ListTabs(),
            gfx::Range(1, 3));
}

// Open a window with two tabs, close both (closing the window), then restore
// one by ID. Guards against regression of crbug.com/41260567.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreTabFromClosedWindowByID) {
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url1_, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url2_, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Create a new browser.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  BrowserWindowInterface* const new_browser = browser_created_observer.Wait();
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the window.
  Profile* const profile = browser()->GetProfile();
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Check that the TabRestoreService has the contents of the closed window.
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(profile);
  const sessions::TabRestoreService::Entries& entries = service->entries();
  EXPECT_EQ(1u, entries.size());
  sessions::tab_restore::Entry* entry = entries.front().get();
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entry->type);
  sessions::tab_restore::Window* entry_win =
      static_cast<sessions::tab_restore::Window*>(entry);
  auto& tabs = entry_win->tabs;
  EXPECT_EQ(3u, tabs.size());
  EXPECT_EQ(url::kAboutBlankURL, tabs[0]->navigations.front().virtual_url());
  EXPECT_EQ(url1_, tabs[1]->navigations.front().virtual_url());
  EXPECT_EQ(url2_, tabs[2]->navigations.front().virtual_url());
  EXPECT_EQ(2, entry_win->selected_tab_index);

  // Find the Tab to restore.
  SessionID tab_id_to_restore = SessionID::InvalidValue();
  bool found_tab_to_restore = false;
  for (const auto& tab_ptr : tabs) {
    auto& tab = *tab_ptr;
    if (tab.navigations[tab.current_navigation_index].virtual_url() == url1_) {
      tab_id_to_restore = tab.id;
      found_tab_to_restore = true;
      break;
    }
  }
  ASSERT_TRUE(found_tab_to_restore);

  // Restore the tab into the new window.
  EXPECT_EQ(1, new_browser->GetTabStripModel()->count());
  ui_test_utils::TabAddedWaiter tab_added_waiter(new_browser);
  service->RestoreEntryById(
      BrowserLiveTabContext::From(new_browser), tab_id_to_restore,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  auto* new_tab = tab_added_waiter.Wait();
  content::WaitForLoadStop(new_tab);

  // Check that the tab was correctly restored.
  EXPECT_EQ(2, new_browser->GetTabStripModel()->count());
  EXPECT_EQ(url1_,
            new_browser->GetTabStripModel()->GetActiveWebContents()->GetURL());

  // Check that the window entry was adjusted.
  EXPECT_EQ(2u, tabs.size());
  EXPECT_EQ(url::kAboutBlankURL, tabs[0]->navigations.front().virtual_url());
  EXPECT_EQ(url2_, tabs[1]->navigations.front().virtual_url());
  EXPECT_EQ(1, entry_win->selected_tab_index);
}

// Tests that a duplicate history entry is not created when we restore a page
// to an existing SiteInstance.  (Bug 1230446)
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreWithExistingSiteInstance) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL http_url1(embedded_test_server()->GetURL("/title1.html"));
  GURL http_url2(embedded_test_server()->GetURL("/title2.html"));
  int tab_count = browser()->tab_strip_model()->count();

  // Add a tab
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), http_url1, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  EXPECT_EQ(++tab_count, browser()->tab_strip_model()->count());

  // Navigate to another same-site URL.
  content::WebContents* tab =
      browser()->tab_strip_model()->GetWebContentsAt(tab_count - 1);
  content::LoadStopObserver observer(tab);
  BrowserWebContentsDelegate::From(browser())->OpenURLFromTab(
      tab,
      content::OpenURLParams::CreateBrowserInitiated(
          http_url2, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_TYPED),
      /*navigation_handle_callback=*/{});
  observer.Wait();

  // Close the tab.
  CloseTab(1);

  // Create a new tab to the original site.  Assuming process-per-site is
  // enabled, this will ensure that the SiteInstance used by the restored tab
  // will already exist when the restore happens.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), http_url2, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Restore the closed tab.
  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), tab_count - 1));

  // And make sure the URLs match.
  EXPECT_EQ(http_url2,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());
  GoBack(browser());
  EXPECT_EQ(http_url1,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());
}

// See crbug.com/40321364
#if BUILDFLAG(IS_WIN)
#define MAYBE_RestoreCrossSiteWithExistingSiteInstance \
  DISABLED_RestoreCrossSiteWithExistingSiteInstance
#else
#define MAYBE_RestoreCrossSiteWithExistingSiteInstance \
  RestoreCrossSiteWithExistingSiteInstance
#endif

// Tests that the SiteInstances used for entries in a restored tab's history
// are given appropriate max page IDs, even if the renderer for the entry
// already exists.  (Bug 1204135)
IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       MAYBE_RestoreCrossSiteWithExistingSiteInstance) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL http_url1(embedded_test_server()->GetURL("/title1.html"));
  GURL http_url2(embedded_test_server()->GetURL("/title2.html"));

  int tab_count = browser()->tab_strip_model()->count();

  // Add a tab
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), http_url1, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  EXPECT_EQ(++tab_count, browser()->tab_strip_model()->count());

  // Navigate to more URLs, then a cross-site URL.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), http_url2));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), http_url1));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1_));

  // Close the tab.
  CloseTab(1);

  // Create a new tab to the original site.  Assuming process-per-site is
  // enabled, this will ensure that the SiteInstance will already exist when
  // the user clicks Back in the restored tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), http_url2, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Restore the closed tab.
  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), tab_count - 1));

  // And make sure the URLs match.
  EXPECT_EQ(url1_,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());
  GoBack(browser());
  EXPECT_EQ(http_url1,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());

  // Navigating to a new URL should clear the forward list, because the max
  // page ID of the renderer should have been updated when we restored the tab.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), http_url2));
  EXPECT_FALSE(chrome::CanGoForward(browser()));
  EXPECT_EQ(http_url2,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreWindow) {
  // Create a new window.
  size_t window_count = GlobalBrowserCollection::GetInstance()->GetSize();
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(++window_count, GlobalBrowserCollection::GetInstance()->GetSize());

  // Create two more tabs, one with url1, the other url2.
  int initial_tab_count = browser()->tab_strip_model()->count();
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url1_, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url2_, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Close the window.
  const int active_tab_index = browser()->tab_strip_model()->active_index();
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(window_count - 1,
            GlobalBrowserCollection::GetInstance()->GetSize());

  // Restore the window.
  ui_test_utils::AllBrowserTabAddedWaiter tab_added_waiter;
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::RestoreTab(GetLastActiveBrowserWindowInterfaceWithAnyProfile());
  BrowserWindowInterface* const browser = browser_created_observer.Wait();
  EXPECT_EQ(window_count, GlobalBrowserCollection::GetInstance()->GetSize());

  EXPECT_EQ(initial_tab_count + 2, browser->GetTabStripModel()->count());
  EXPECT_TRUE(content::WaitForLoadStop(tab_added_waiter.Wait()));

  EXPECT_EQ(active_tab_index, browser->GetTabStripModel()->active_index());
  content::WebContents* restored_tab =
      browser->GetTabStripModel()->GetWebContentsAt(initial_tab_count + 1);
  EnsureTabFinishedRestoring(restored_tab);
  EXPECT_EQ(url2_, restored_tab->GetURL());

  restored_tab =
      browser->GetTabStripModel()->GetWebContentsAt(initial_tab_count);
  EnsureTabFinishedRestoring(restored_tab);
  EXPECT_EQ(url1_, restored_tab->GetURL());
}

// Verifies that active tab index is the same as before closing.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreWindow_ActiveTabIndex) {
  AddFileSchemeTabs(browser(), 4);

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({3});
  tab_groups::TabGroupVisualData group_data(u"Bar",
                                            tab_groups::TabGroupColorId::kBlue);
  browser()->GetTabStripModel()->ChangeTabGroupVisuals(group, group_data);

  // Create a second browser.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  constexpr int kActiveTabIndex = 2;
  browser()->tab_strip_model()->ActivateTabAt(kActiveTabIndex);

  // Close the first browser.
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Restore the first browser. Verify the active tab index.
  ASSERT_NO_FATAL_FAILURE(
      RestoreTab(/*target_browser=*/nullptr, kActiveTabIndex));
}

// https://crbug.com/40568506: Timeout flakiness on Mac10.13 Tests (dbg) and
// PASS/FAIL flakiness on Linux Chromium OS ASan LSan Tests (1) bot.
#if defined(ADDRESS_SANITIZER) || defined(MEMORY_SANITIZER) || \
    (!defined(NDEBUG) && !BUILDFLAG(IS_WIN))
#define MAYBE_RestoreTabWithSpecialURL DISABLED_RestoreTabWithSpecialURL
#else
#define MAYBE_RestoreTabWithSpecialURL RestoreTabWithSpecialURL
#endif

// Restore tab with special URL chrome://credits/ and make sure the page loads
// properly after restore. See http://crbug.com/41073817.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, MAYBE_RestoreTabWithSpecialURL) {
  // Navigate new tab to a special URL.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(chrome::kChromeUICreditsURL),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Close the tab.
  CloseTab(1);

  // Restore the closed tab.
  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), 1));
  content::WebContents* tab = browser()->tab_strip_model()->GetWebContentsAt(1);
  EnsureTabFinishedRestoring(tab);

  // See if content is as expected.
  EXPECT_GT(
      ui_test_utils::FindInPage(tab, u"webkit", true, false, nullptr, nullptr),
      0);
}

// https://crbug.com/41287668: Flakiness on linux_chromium_asan_rel_ng bot.
// https://crbug.com/40568506: Timeout flakiness on Mac10.13 Tests (dbg) bots.
// Also fails on Linux Tests (dbg).
#if defined(ADDRESS_SANITIZER) || defined(MEMORY_SANITIZER) || \
    (!defined(NDEBUG) && !BUILDFLAG(IS_WIN))
#define MAYBE_RestoreTabWithSpecialURLOnBack DISABLED_RestoreTabWithSpecialURLOnBack
#else
#define MAYBE_RestoreTabWithSpecialURLOnBack RestoreTabWithSpecialURLOnBack
#endif

// Restore tab with special URL in its navigation history, go back to that
// entry and see that it loads properly. See http://crbug.com/41073817
IN_PROC_BROWSER_TEST_F(TabRestoreTest, MAYBE_RestoreTabWithSpecialURLOnBack) {
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL http_url(embedded_test_server()->GetURL("/title1.html"));

  // Navigate new tab to a special URL.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(chrome::kChromeUICreditsURL),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Then navigate to a normal URL.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), http_url));

  // Close the tab.
  CloseTab(1);

  // Restore the closed tab.
  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), 1));
  content::WebContents* tab = browser()->tab_strip_model()->GetWebContentsAt(1);
  EnsureTabFinishedRestoring(tab);
  ASSERT_EQ(http_url, tab->GetURL());

  // Go back, and see if content is as expected.
  GoBack(browser());
  EXPECT_GT(
      ui_test_utils::FindInPage(tab, u"webkit", true, false, nullptr, nullptr),
      0);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, PRE_RestoreOnStartup) {
  // This results in a new tab at the end with url1.
  AddFileSchemeTabs(browser(), 1);

  while (browser()->tab_strip_model()->count())
    CloseTab(0);
}

// Verifies restoring a tab works on startup.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreOnStartup) {
  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), 1));
  EXPECT_EQ(url1_,
            browser()->tab_strip_model()->GetWebContentsAt(1)->GetURL());
}

// Regression test to ensure the tab_restore::Window object populates the
// tab_groups mapping appropriately when loading the last session after a
// browser restart. See crbug.com/338555375.
IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       PRE_WindowMappingHasGroupDataAfterRestart) {
  // Enable session service in default mode.
  EnableSessionService();

  // Navigate to url1 in the current tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url1_, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Add a second tab so the window entry will be logged instead of a single tab
  // when the browser closes.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url2_, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Add the tab to a group.
  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({0});
  browser()->tab_strip_model()->ChangeTabGroupVisuals(
      group, tab_groups::TabGroupVisualData(u"Group title",
                                            tab_groups::TabGroupColorId::kGreen,
                                            /*is_collapsed=*/false));
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, WindowMappingHasGroupDataAfterRestart) {
  // Enable session service in default mode.
  EnableSessionService();

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  CHECK(tab_restore_service);

  ASSERT_EQ(1u, tab_restore_service->entries().size());
  sessions::tab_restore::Entry* entry =
      tab_restore_service->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::WINDOW, entry->type);

  auto* window = static_cast<sessions::tab_restore::Window*>(entry);
  ASSERT_EQ(2u, window->tabs.size());
  ASSERT_EQ(1u, window->tab_groups.size());

  const sessions::tab_restore::Group* first_group =
      window->tab_groups.begin()->second.get();
  tab_groups::TabGroupVisualData expected_visual_data(
      u"Group title", tab_groups::TabGroupColorId::kGreen,
      /*is_collapsed=*/false);
  EXPECT_EQ(expected_visual_data, first_group->visual_data);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       PRE_WindowMappingHasCollapsedGroupDataAfterRestart) {
  // Enable session service in default mode.
  EnableSessionService();

  // Navigate to url1 in the current tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url1_, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Add a second tab so the window entry will be logged instead of a single tab
  // when the browser closes.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url2_, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Add the tab to a group.
  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({0});
  browser()->tab_strip_model()->ChangeTabGroupVisuals(
      group, tab_groups::TabGroupVisualData(u"Group title",
                                            tab_groups::TabGroupColorId::kGreen,
                                            /*is_collapsed=*/true));
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       WindowMappingHasCollapsedGroupDataAfterRestart) {
  // Enable session service in default mode.
  EnableSessionService();

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  CHECK(tab_restore_service);

  ASSERT_EQ(1u, tab_restore_service->entries().size());
  sessions::tab_restore::Entry* entry =
      tab_restore_service->entries().front().get();
  ASSERT_EQ(sessions::tab_restore::WINDOW, entry->type);

  auto* window = static_cast<sessions::tab_restore::Window*>(entry);
  ASSERT_EQ(2u, window->tabs.size());
  ASSERT_EQ(1u, window->tab_groups.size());

  const sessions::tab_restore::Group* first_group =
      window->tab_groups.begin()->second.get();
  tab_groups::TabGroupVisualData expected_visual_data(
      u"Group title", tab_groups::TabGroupColorId::kGreen,
      /*is_collapsed=*/true);
  EXPECT_EQ(expected_visual_data, first_group->visual_data);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       PRE_RecentlyClosedGroupTimestampPersistsAfterRestart) {
  // Enable session service in default mode.
  EnableSessionService();

  // Navigate to url1 in the current tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url1_, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Add a second tab so the window entry will be logged instead of a single tab
  // when the browser closes.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url2_, ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Add the tab to a group.
  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({0});

  // Close the group.
  CloseGroup(group);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       RecentlyClosedGroupTimestampPersistsAfterRestart) {
  // Enable session service in default mode.
  EnableSessionService();

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  CHECK(tab_restore_service);

  // There should be two entries: a window and a tab group.
  ASSERT_EQ(2u, tab_restore_service->entries().size());
  const auto& entries = tab_restore_service->entries();
  sessions::tab_restore::Entry* window_entry =
      std::next(entries.begin(), 0)->get();
  ASSERT_EQ(sessions::tab_restore::WINDOW, window_entry->type);
  sessions::tab_restore::Entry* group_entry =
      std::next(entries.begin(), 1)->get();
  ASSERT_EQ(sessions::tab_restore::GROUP, group_entry->type);

  // Verify the window contains exactly 1 tab and no tab group.
  auto* window = static_cast<sessions::tab_restore::Window*>(window_entry);
  ASSERT_EQ(1u, window->tabs.size());
  ASSERT_EQ(0u, window->tab_groups.size());

  // Verify group entry is valid and timestamp is persisted.
  ASSERT_FALSE(group_entry->timestamp.is_null());
  ASSERT_GT(group_entry->timestamp.ToDeltaSinceWindowsEpoch().InMicroseconds(),
            0);
}

// Check that TabRestoreService and SessionService do not try to restore the
// same thing.
IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       RestoreFirstBrowserWhenSessionServiceEnabled) {
  // Do not exit from test or delete the Profile* when last browser is closed.
  ScopedKeepAlive keep_alive(KeepAliveOrigin::SESSION_RESTORE,
                             KeepAliveRestartOption::DISABLED);
  ScopedProfileKeepAlive profile_keep_alive(
      browser()->GetProfile(), ProfileKeepAliveOrigin::kSessionRestore);

  // Enable session service.
  SessionStartupPref pref(SessionStartupPref::LAST);
  Profile* profile = browser()->GetProfile();
  SessionStartupPref::SetStartupPref(profile, pref);

  // Add tabs and close browser.
  AddFileSchemeTabs(browser(), 3);
  // 1st tab is about:blank added by InProcessBrowserTest.
  EXPECT_EQ(4, browser()->tab_strip_model()->count());
  CloseBrowserSynchronously(browser());

  SessionRestoreTestHelper helper;
  // Restore browser (this is what Cmd-Shift-T does on Mac).
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::OpenWindowWithRestoredTabs(profile);
  if (SessionRestore::IsRestoring(profile))
    helper.Wait();
  BrowserWindowInterface* const browser = browser_created_observer.Wait();
  EXPECT_EQ(4, browser->GetTabStripModel()->count());
}

// Test is flaky on Win and Mac. crbug.com/40786215, crbug.com/330838232.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_TabsFromRestoredWindowsAreLoadedGradually \
  DISABLED_TabsFromRestoredWindowsAreLoadedGradually
#else
#define MAYBE_TabsFromRestoredWindowsAreLoadedGradually \
  TabsFromRestoredWindowsAreLoadedGradually
#endif
IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       MAYBE_TabsFromRestoredWindowsAreLoadedGradually) {
  auto browser_created_observer =
      std::make_optional<ui_test_utils::BrowserCreatedObserver>();
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url2_, ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  BrowserWindowInterface* browser2 = browser_created_observer->Wait();

  // Add tabs and close browser.
  const int tabs_count = 4;
  AddFileSchemeTabs(browser2,
                    tabs_count - browser2->GetTabStripModel()->count());
  EXPECT_EQ(tabs_count, browser2->GetTabStripModel()->count());
  const int active_tab_index = browser2->GetTabStripModel()->active_index();
  CloseBrowserSynchronously(browser2);

  // Limit the number of restored tabs that are loaded.
  ASSERT_TRUE(performance_manager::policies::CanScheduleLoadForRestoredTabs());
  performance_manager::policies::SetMaxLoadedBackgroundTabCountForTesting(2);
  performance_manager::policies::SetMaxSimultaneousBackgroundTabLoadsForTesting(
      1);

  // Restore recently closed window.
  browser_created_observer.emplace();
  chrome::OpenWindowWithRestoredTabs(browser()->GetProfile());
  browser2 = browser_created_observer->Wait();
  ASSERT_EQ(2U, GlobalBrowserCollection::GetInstance()->GetSize());

  EXPECT_EQ(tabs_count, browser2->GetTabStripModel()->count());
  EXPECT_EQ(active_tab_index, browser2->GetTabStripModel()->active_index());

  // These two tabs should be loaded by session restore.
  EnsureTabFinishedRestoring(browser2->GetTabStripModel()->GetWebContentsAt(0));
  EnsureTabFinishedRestoring(
      browser2->GetTabStripModel()->GetWebContentsAt(active_tab_index));

  // The following isn't necessary but just to be sure there is no any async
  // task that could have an impact on the expectations below.
  content::RunAllPendingInMessageLoop();

  // These tabs shouldn't want to be loaded.
  for (int tab_idx = 1; tab_idx < tabs_count; ++tab_idx) {
    if (tab_idx == active_tab_index) {
      continue;  // Active tab should be loaded.
    }
    auto* contents = browser2->GetTabStripModel()->GetWebContentsAt(tab_idx);
    EXPECT_FALSE(contents->IsLoading());
    EXPECT_TRUE(contents->GetController().NeedsReload());
  }
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, PRE_GetRestoreWindowType) {
  // The TabRestoreService should get initialized (Loaded)
  // automatically upon launch.
  // Wait for robustness because InProcessBrowserTest::PreRunTestOnMainThread
  // does not flush the task scheduler.
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  TabRestoreServiceLoadWaiter waiter(service);
  waiter.Wait();

  // When we start, we should get nothing.
  EXPECT_TRUE(service->entries().empty());

  // Add a tab and close it
  AddFileSchemeTabs(browser(), 1);
  ASSERT_EQ(2, browser()->tab_strip_model()->count());
  EXPECT_EQ(1, browser()->tab_strip_model()->active_index());
  content::WebContents* tab_to_close =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::WebContentsDestroyedWatcher destroyed_watcher(tab_to_close);
  browser()->tab_strip_model()->CloseSelectedTabs();
  destroyed_watcher.Wait();

  // We now should see a Tab as the restore type because we manually closed one.
  ASSERT_EQ(1u, service->entries().size());
  EXPECT_EQ(sessions::tab_restore::Type::TAB, service->entries().front()->type);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, GetRestoreWindowType) {
  // The TabRestoreService should get initialized (Loaded)
  // automatically upon launch.
  // Wait for robustness because InProcessBrowserTest::PreRunTestOnMainThread
  // does not flush the task scheduler.
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);
  TabRestoreServiceLoadWaiter waiter(service);
  waiter.Wait();

  // After a restart, we should see a Window since the browser was closed.
  ASSERT_GE(service->entries().size(), 1u);
  EXPECT_EQ(sessions::tab_restore::Type::WINDOW,
            service->entries().front()->type);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreWindowWithName) {
  AddFileSchemeTabs(browser(), 1);
  WindowMetadataController::From(browser())->SetWindowUserTitle("foobar");

  // Create a second browser.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the first browser.
  const int active_tab_index = browser()->tab_strip_model()->active_index();
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Restore the first browser.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_NO_FATAL_FAILURE(
      RestoreTab(/*target_browser=*/nullptr, active_tab_index));
  BrowserWindowInterface* const browser = browser_created_observer.Wait();
  EXPECT_EQ("foobar", WindowMetadataController::From(browser)->user_title());
}

// Closing the last tab in a group then restoring will place the group back with
// its metadata.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreSingleGroupedTab) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  const int tab_count = AddFileSchemeTabs(browser(), 1);
  ASSERT_LE(2, tab_count);

  const int grouped_tab_index = tab_count - 1;
  tab_groups::TabGroupId group_id =
      browser()->tab_strip_model()->AddToNewGroup({grouped_tab_index});
  const tab_groups::TabGroupVisualData visual_data(
      u"Foo", tab_groups::TabGroupColorId::kCyan);

  TabGroup* group =
      browser()->tab_strip_model()->group_model()->GetTabGroup(group_id);

  browser()->tab_strip_model()->ChangeTabGroupVisuals(group_id, visual_data);
  CloseTab(grouped_tab_index);

  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), grouped_tab_index));
  ASSERT_EQ(tab_count, browser()->tab_strip_model()->count());

  group = browser()->tab_strip_model()->group_model()->GetTabGroup(group_id);

  EXPECT_EQ(group_id, browser()
                          ->tab_strip_model()
                          ->GetTabGroupForTab(grouped_tab_index)
                          .value());
  const tab_groups::TabGroupVisualData* data = group->visual_data();
  EXPECT_EQ(data->title(), visual_data.title());
  EXPECT_EQ(data->color(), visual_data.color());
}

// Closing the last tab in a collapsed group then restoring will place the group
// back collapsed with its metadata.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreCollapsedGroupTab) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  const int tab_count = AddFileSchemeTabs(browser(), 1);
  ASSERT_LE(2, tab_count);

  const int grouped_tab_index = tab_count - 1;
  tab_groups::TabGroupId group_id =
      browser()->tab_strip_model()->AddToNewGroup({grouped_tab_index});
  const tab_groups::TabGroupVisualData visual_data(
      u"Foo", tab_groups::TabGroupColorId::kCyan, true);

  TabGroup* group =
      browser()->tab_strip_model()->group_model()->GetTabGroup(group_id);
  ASSERT_TRUE(group);
  browser()->tab_strip_model()->ChangeTabGroupVisuals(group_id, visual_data);

  CloseTab(grouped_tab_index);

  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), grouped_tab_index));
  ASSERT_EQ(tab_count, browser()->tab_strip_model()->count());

  EXPECT_EQ(group_id, browser()
                          ->tab_strip_model()
                          ->GetTabGroupForTab(grouped_tab_index)
                          .value());
  const tab_groups::TabGroupVisualData* data = browser()
                                                   ->tab_strip_model()
                                                   ->group_model()
                                                   ->GetTabGroup(group_id)
                                                   ->visual_data();
  ASSERT_TRUE(data);
  EXPECT_EQ(data->title(), visual_data.title());
  EXPECT_EQ(data->color(), visual_data.color());
  EXPECT_TRUE(data->is_collapsed());
}

// Closing a tab in a collapsed group then restoring the tab will not expand the
// group upon restore.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreTabIntoCollapsedGroup) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  const int tab_count = AddFileSchemeTabs(browser(), 2);
  ASSERT_LE(3, tab_count);

  const int closed_tab_index = 1;

  tab_groups::TabGroupId group_id =
      browser()->tab_strip_model()->AddToNewGroup({0, 1});
  const tab_groups::TabGroupVisualData visual_data(
      u"Foo", tab_groups::TabGroupColorId::kCyan, true);
  browser()->GetTabStripModel()->ChangeTabGroupVisuals(group_id, visual_data);

  CloseTab(closed_tab_index);

  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), closed_tab_index));
  ASSERT_EQ(tab_count, browser()->tab_strip_model()->count());

  EXPECT_EQ(group_id, browser()
                          ->tab_strip_model()
                          ->GetTabGroupForTab(closed_tab_index)
                          .value());
  const tab_groups::TabGroupVisualData* data = browser()
                                                   ->tab_strip_model()
                                                   ->group_model()
                                                   ->GetTabGroup(group_id)
                                                   ->visual_data();
  EXPECT_EQ(data->title(), visual_data.title());
  EXPECT_EQ(data->color(), visual_data.color());

  EXPECT_FALSE(data->is_collapsed());
}

// Closing a tab in a group then updating the metadata before restoring will
// place the group back and update the metadata.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreTabIntoGroup) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  const int tab_count = AddFileSchemeTabs(browser(), 2);
  ASSERT_LE(3, tab_count);

  const int closed_tab_index = 1;

  tab_groups::TabGroupId group_id =
      browser()->tab_strip_model()->AddToNewGroup({0, 1});
  const tab_groups::TabGroupVisualData visual_data_1(
      u"Foo1", tab_groups::TabGroupColorId::kCyan);
  const tab_groups::TabGroupVisualData visual_data_2(
      u"Foo2", tab_groups::TabGroupColorId::kCyan);
  TabGroup* group =
      browser()->tab_strip_model()->group_model()->GetTabGroup(group_id);

  browser()->GetTabStripModel()->ChangeTabGroupVisuals(group->id(),
                                                       visual_data_1);
  CloseTab(closed_tab_index);
  browser()->GetTabStripModel()->ChangeTabGroupVisuals(group->id(),
                                                       visual_data_2);

  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), closed_tab_index));
  ASSERT_EQ(tab_count, browser()->tab_strip_model()->count());

  EXPECT_EQ(group_id, browser()
                          ->tab_strip_model()
                          ->GetTabGroupForTab(closed_tab_index)
                          .value());
  const tab_groups::TabGroupVisualData* data = group->visual_data();
  const tab_groups::TabGroupVisualData actual_visual_data = visual_data_2;

  EXPECT_EQ(data->title(), actual_visual_data.title());
  EXPECT_EQ(data->color(), actual_visual_data.color());
}

// Closing a tab in a group then moving the group to a new window before
// restoring will place the tab in the group in the new window.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreTabIntoGroupInNewWindow) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  const int tab_count = AddFileSchemeTabs(browser(), 3);
  ASSERT_LE(4, tab_count);

  const int closed_tab_index = 1;

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({0, 1});

  CloseTab(closed_tab_index);
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::MoveGroupToNewWindow(browser(), group);
  BrowserWindowInterface* const new_browser = browser_created_observer.Wait();

  // Expect the tab to be restored to the new window, inside the group.
  ASSERT_NO_FATAL_FAILURE(RestoreTab(new_browser, closed_tab_index));
  ASSERT_EQ(2u, new_browser->GetTabStripModel()
                    ->group_model()
                    ->GetTabGroup(group)
                    ->ListTabs()
                    .length());
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreWindowWithGroupedTabs) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  auto browser_created_observer =
      std::make_optional<ui_test_utils::BrowserCreatedObserver>();
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  BrowserWindowInterface* const new_browser = browser_created_observer->Wait();
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Manually add tabs since TabGroupsSave filters out file urls since those
  // links can expose user data and or trigger automatic downloads.
  AddHTTPSSchemeTabs(browser(), 3);
  constexpr int tab_count = 4;

  tab_groups::TabGroupId group1 = browser()->tab_strip_model()->AddToNewGroup(
      {tab_count - 3, tab_count - 2});
  tab_groups::TabGroupVisualData group1_data(u"Foo",
                                             tab_groups::TabGroupColorId::kRed);
  browser()->GetTabStripModel()->ChangeTabGroupVisuals(group1, group1_data);

  tab_groups::TabGroupId group2 =
      browser()->tab_strip_model()->AddToNewGroup({tab_count - 1});
  tab_groups::TabGroupVisualData group2_data(
      u"Bar", tab_groups::TabGroupColorId::kBlue, true);
  browser()->GetTabStripModel()->ChangeTabGroupVisuals(group2, group2_data);

  CloseBrowserSynchronously(browser());
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  browser_created_observer.emplace();
  chrome::RestoreTab(new_browser);
  BrowserWindowInterface* const restored_browser =
      browser_created_observer->Wait();
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  TabGroupModel* restored_group_model =
      restored_browser->GetTabStripModel()->group_model();
  ASSERT_EQ(tab_count, restored_browser->GetTabStripModel()->count());
  auto restored_group1 =
      restored_browser->GetTabStripModel()->GetTabGroupForTab(tab_count - 3);
  ASSERT_TRUE(restored_group1);
  EXPECT_EQ(
      restored_browser->GetTabStripModel()->GetTabGroupForTab(tab_count - 3),
      restored_browser->GetTabStripModel()->GetTabGroupForTab(tab_count - 2));
  auto restored_group2 =
      restored_browser->GetTabStripModel()->GetTabGroupForTab(tab_count - 1);
  ASSERT_TRUE(restored_group2);
  EXPECT_NE(restored_group2, restored_group1);

  EXPECT_EQ(
      group1_data,
      *restored_group_model->GetTabGroup(*restored_group1)->visual_data());
  EXPECT_EQ(
      group2_data,
      *restored_group_model->GetTabGroup(*restored_group2)->visual_data());
}

// Ensure a tab is not restored between tabs of another group.
// Regression test for https://crbug.com/40141707.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, DoesNotRestoreIntoOtherGroup) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  TabStripModel* const tabstrip = browser()->tab_strip_model();

  tabstrip->AddToNewGroup({0});
  const tab_groups::TabGroupId group1 = tabstrip->GetTabGroupForTab(0).value();

  AddFileSchemeTabs(browser(), 1);
  tabstrip->AddToNewGroup({1});
  const tab_groups::TabGroupId group2 = tabstrip->GetTabGroupForTab(1).value();

  CloseTab(1);

  ASSERT_EQ(1, tabstrip->count());
  EXPECT_EQ(group1, tabstrip->GetTabGroupForTab(0));

  AddFileSchemeTabs(browser(), 1);
  tabstrip->AddToExistingGroup({1}, group1);

  // The restored tab of |group2| should be placed to the right of |group1|.
  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), 2));
  EXPECT_EQ(group1, tabstrip->GetTabGroupForTab(0));
  EXPECT_EQ(group1, tabstrip->GetTabGroupForTab(1));
  EXPECT_EQ(group2, tabstrip->GetTabGroupForTab(2));
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, DoesNotRestoreReaderModePages) {
  int starting_tab_count = browser()->tab_strip_model()->count();
  int tab_count = AddFileSchemeTabs(browser(), 1);
  int interesting_tab = tab_count - 1;
  ASSERT_EQ(url1_,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());

  // Navigate the tab to a reader mode page.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome-distiller://any")));
  EXPECT_EQ(GURL("chrome-distiller://any"),
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());

  // Close it. Restoring restores the tab which came before.
  CloseTab(interesting_tab);
  EXPECT_EQ(starting_tab_count, browser()->tab_strip_model()->count());

  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), interesting_tab));

  // And make sure everything looks right.
  EXPECT_EQ(starting_tab_count + 1, browser()->tab_strip_model()->count());
  EXPECT_EQ(interesting_tab, browser()->tab_strip_model()->active_index());
  EXPECT_EQ(url1_,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       DoesNotRestoreReaderModePageBehindInHistory) {
  int starting_tab_count = browser()->tab_strip_model()->count();
  int tab_count = AddFileSchemeTabs(browser(), 1);
  int interesting_tab = tab_count - 1;
  ASSERT_EQ(url1_,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());

  // Navigate to some random page.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL("https://www.example1.com")));

  // Navigate the tab to a reader mode page.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome-distiller://any")));

  // Navigate to another random page.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL("https://www.example2.com")));

  // Close it. Restoring restores example2 site.
  CloseTab(interesting_tab);
  EXPECT_EQ(starting_tab_count, browser()->tab_strip_model()->count());

  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), interesting_tab));

  // And make sure everything looks right.
  EXPECT_EQ(starting_tab_count + 1, browser()->tab_strip_model()->count());
  EXPECT_EQ(interesting_tab, browser()->tab_strip_model()->active_index());
  EXPECT_EQ(GURL("https://www.example2.com"),
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());

  // Going back should bring us to example1, Reader Mode has been omitted.
  ASSERT_TRUE(chrome::CanGoBack(browser()));
  GoBack(browser());
  EXPECT_EQ(GURL("https://www.example1.com"),
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());

  GoBack(browser());
  EXPECT_EQ(url1_,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       DoesNotRestoreReaderModePageAheadInHistory) {
  int starting_tab_count = browser()->tab_strip_model()->count();
  int tab_count = AddFileSchemeTabs(browser(), 1);
  int interesting_tab = tab_count - 1;
  ASSERT_EQ(url1_,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());

  // Navigate to some random page.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL("https://www.example1.com")));

  // Navigate the tab to a reader mode page.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome-distiller://any")));

  // Navigate to another random page.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL("https://www.example2.com")));

  // Go back to the example1.
  GoBack(browser());
  GoBack(browser());
  EXPECT_EQ(GURL("https://www.example1.com"),
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());

  // Close it. Restoring restores example1 site.
  CloseTab(interesting_tab);
  EXPECT_EQ(starting_tab_count, browser()->tab_strip_model()->count());

  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), interesting_tab));

  // And make sure everything looks right.
  EXPECT_EQ(starting_tab_count + 1, browser()->tab_strip_model()->count());
  EXPECT_EQ(interesting_tab, browser()->tab_strip_model()->active_index());
  EXPECT_EQ(GURL("https://www.example1.com"),
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());

  // Going forward should bring us to example2, Reader Mode has been omitted.
  ASSERT_TRUE(chrome::CanGoForward(browser()));
  GoForward(browser());
  EXPECT_EQ(GURL("https://www.example2.com"),
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());

  GoBack(browser());
  GoBack(browser());
  EXPECT_EQ(url1_,
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());
}

// Check that TabRestore.Tab.TimeBetweenClosedAndRestored histogram is recorded
// on tab restore.
IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       TimeBetweenTabClosedAndRestoredRecorded) {
  base::HistogramTester histogram_tester;
  const char kTimeBetweenTabClosedAndRestored[] =
      "TabRestore.Tab.TimeBetweenClosedAndRestored";

  int starting_tab_count = browser()->tab_strip_model()->count();
  AddFileSchemeTabs(browser(), 3);

  // Close the tab in the middle.
  int closed_tab_index = starting_tab_count + 1;
  CloseTab(closed_tab_index);

  EXPECT_EQ(
      histogram_tester.GetAllSamples(kTimeBetweenTabClosedAndRestored).size(),
      0U);

  // Restore the tab. This should record the kTimeBetweenTabClosedAndRestored
  // histogram.
  RestoreTab(browser(), closed_tab_index);
  EXPECT_EQ(
      histogram_tester.GetAllSamples(kTimeBetweenTabClosedAndRestored).size(),
      1U);
}

// Check that TabRestore.Window.TimeBetweenClosedAndRestored histogram is
// recorded on window restore.
IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       TimeBetweenWindowClosedAndRestoredRecorded) {
  base::HistogramTester histogram_tester;
  const char kTimeBetweenWindowClosedAndRestored[] =
      "TabRestore.Window.TimeBetweenClosedAndRestored";

  // Create a new window.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);

  // Create two more tabs, one with url1, the other url2.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url1_, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url2_, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Close the window.
  CloseBrowserSynchronously(browser());

  EXPECT_EQ(histogram_tester.GetAllSamples(kTimeBetweenWindowClosedAndRestored)
                .size(),
            0U);

  // Restore the window. This should record kTimeBetweenWindowClosedAndRestored
  // histogram.
  ui_test_utils::AllBrowserTabAddedWaiter tab_added_waiter;
  chrome::RestoreTab(GetLastActiveBrowserWindowInterfaceWithAnyProfile());
  EXPECT_TRUE(content::WaitForLoadStop(tab_added_waiter.Wait()));

  EXPECT_EQ(histogram_tester.GetAllSamples(kTimeBetweenWindowClosedAndRestored)
                .size(),
            1U);
}

// // Check that TabRestore.Group.TimeBetweenClosedAndRestored histogram is
// recorded on group restore.
IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       TimeBetweenGroupClosedAndRestoredRecorded) {
  base::HistogramTester histogram_tester;
  const char kTimeBetweenGroupClosedAndRestored[] =
      "TabRestore.Group.TimeBetweenClosedAndRestored";

  AddFileSchemeTabs(browser(), 3);
  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});
  CloseGroup(group);

  // Restore closed group. This should record kTimeBetweenGroupClosedAndRestored
  // histogram.
  ASSERT_NO_FATAL_FAILURE(RestoreGroup(group, browser(), 2));

  EXPECT_EQ(
      histogram_tester.GetAllSamples(kTimeBetweenGroupClosedAndRestored).size(),
      1U);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, PRE_PRE_RestoreAfterMultipleRestarts) {
  // Enable session service in default mode.
  EnableSessionService();

  // Navigate to url1 in the current tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url1_, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, PRE_RestoreAfterMultipleRestarts) {
  // Enable session service in default mode.
  EnableSessionService();

  // Navigate to url2 in the current tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url2_, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
}

// Verifies restoring tabs from previous sessions.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreAfterMultipleRestarts) {
  // Enable session service in default mode.
  EnableSessionService();

  // Restore url2 from one session ago.
  auto browser_created_observer =
      std::make_optional<ui_test_utils::BrowserCreatedObserver>();
  ASSERT_NO_FATAL_FAILURE(RestoreTab(/*target_browser=*/nullptr, 0));
  BrowserWindowInterface* const browser_2 = browser_created_observer->Wait();
  EXPECT_EQ(url2_,
            browser_2->GetTabStripModel()->GetWebContentsAt(0)->GetURL());

  // Restore url1 from two sessions ago.
  browser_created_observer.emplace();
  ASSERT_NO_FATAL_FAILURE(RestoreTab(/*target_browser=*/nullptr, 0));
  BrowserWindowInterface* const browser_3 = browser_created_observer->Wait();
  EXPECT_EQ(url1_,
            browser_3->GetTabStripModel()->GetWebContentsAt(0)->GetURL());
}

// Test that it is possible to navigate back to a restored about:blank history
// entry with a non-null initiator origin.  This test cases covers
// https://crbug.com/40144702 - a scenario where (before
// https://crrev.com/c/2551302) the restore type was different from LAST_SESSION
// (e.g. the test below used CURRENT_SESSION).
//
// See also MultiOriginSessionRestoreTest.BackToAboutBlank1
IN_PROC_BROWSER_TEST_F(TabRestoreTest, BackToAboutBlank) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL initial_url = embedded_test_server()->GetURL("foo.com", "/title1.html");
  url::Origin initial_origin = url::Origin::Create(initial_url);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), initial_url));

  content::WebContents* old_popup = nullptr;
  content::WebContents* tab1 =
      browser()->tab_strip_model()->GetActiveWebContents();
  {
    // Open a new popup.
    EXPECT_EQ(0, browser()->tab_strip_model()->active_index());
    content::WebContentsAddedObserver popup_observer;
    ASSERT_TRUE(ExecJs(tab1, "var w = window.open('/title2.html');"));
    old_popup = popup_observer.GetWebContents();
    EXPECT_EQ(1, browser()->tab_strip_model()->active_index());
    EXPECT_EQ(initial_origin,
              old_popup->GetPrimaryMainFrame()->GetLastCommittedOrigin());
    EXPECT_TRUE(WaitForLoadStop(old_popup));
  }

  {
    // Navigate the popup to about:blank, inheriting the opener origin. Note
    // that we didn't immediately open the popup to about:blank to avoid making
    // it use the initial NavigationEntry, which can't be navigated back to.
    content::TestNavigationObserver nav_observer(old_popup);
    ASSERT_TRUE(ExecJs(tab1, "w.location.href = 'about:blank';"));
    nav_observer.Wait();
    EXPECT_EQ(GURL(url::kAboutBlankURL),
              old_popup->GetPrimaryMainFrame()->GetLastCommittedURL());
    EXPECT_EQ(initial_origin,
              old_popup->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  }

  // Navigate the popup to another site.
  GURL other_url = embedded_test_server()->GetURL("bar.com", "/title1.html");
  url::Origin other_origin = url::Origin::Create(other_url);
  {
    content::TestNavigationObserver nav_observer(old_popup);
    ASSERT_TRUE(content::ExecJs(
        old_popup, content::JsReplace("location = $1", other_url)));
    nav_observer.Wait();
  }
  EXPECT_EQ(other_url, old_popup->GetPrimaryMainFrame()->GetLastCommittedURL());
  EXPECT_EQ(other_origin,
            old_popup->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  ASSERT_TRUE(old_popup->GetController().CanGoBack());

  // Close the popup.
  int closed_tab_index = browser()->tab_strip_model()->active_index();
  EXPECT_EQ(1, closed_tab_index);
  CloseTab(closed_tab_index);
  EXPECT_EQ(1, browser()->tab_strip_model()->count());

  // Reopen the popup.
  content::WebContents* new_popup = nullptr;
  {
    content::WebContentsAddedObserver restored_tab_observer;
    RestoreTab(browser(), closed_tab_index);
    EXPECT_EQ(2, browser()->tab_strip_model()->count());
    new_popup = restored_tab_observer.GetWebContents();
  }
  EXPECT_EQ(other_url, new_popup->GetPrimaryMainFrame()->GetLastCommittedURL());
  EXPECT_EQ(other_origin,
            new_popup->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  ASSERT_TRUE(new_popup->GetController().CanGoBack());
  int reopened_tab_index = browser()->tab_strip_model()->active_index();
  EXPECT_EQ(1, reopened_tab_index);

  // Navigate the popup back to about:blank.
  GoBack(browser());
  EXPECT_EQ(GURL(url::kAboutBlankURL),
            new_popup->GetPrimaryMainFrame()->GetLastCommittedURL());
  EXPECT_EQ(initial_origin,
            new_popup->GetPrimaryMainFrame()->GetLastCommittedOrigin());
}

// Ensures group IDs are regenerated for restored windows so that we don't split
// the same group between multiple windows. See https://crbug.com/40055647. This
// test is temporary until a more comprehensive fix is implemented.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoredWindowHasNewGroupIds) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  // We must manually add non file:// tabs since we filter out urls which could
  // expose user data on other devices when we add them to the saved group. We
  // also protect from triggering automatic downloads this way.
  AddHTTPSSchemeTabs(browser(), 2);

  ASSERT_EQ(3, browser()->tab_strip_model()->count());

  // Create a new browser from which to restore the first.
  auto browser_created_observer =
      std::make_optional<ui_test_utils::BrowserCreatedObserver>();
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  BrowserWindowInterface* const second_browser =
      browser_created_observer->Wait();
  ASSERT_NE(browser(), second_browser);

  auto original_group = browser()->tab_strip_model()->AddToNewGroup({1, 2});
  CloseBrowserSynchronously(browser());
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // We should have a restore entry for the window.
  const sessions::TabRestoreService::Entries& entries = service->entries();
  ASSERT_GE(entries.size(), 1u);
  ASSERT_EQ(entries.front()->type, sessions::tab_restore::Type::WINDOW);

  // Restore the window.
  browser_created_observer.emplace();
  std::optional<std::vector<sessions::LiveTab*>> restored_window_tabs =
      service->RestoreEntryById(
          BrowserLiveTabContext::From(second_browser), entries.front()->id,
          ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  BrowserWindowInterface* const third_browser =
      browser_created_observer->Wait();
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // We will opt to open the saved group instead of individually restoring all
  // of the tabs in the group one at a time. Because of this, RestoreEntryById
  // will only return one tab as being restored.
  ASSERT_TRUE(restored_window_tabs.has_value());
  ASSERT_EQ(1u, restored_window_tabs->size());

  ASSERT_NE(second_browser, third_browser);
  ASSERT_EQ(3, third_browser->GetTabStripModel()->count());

  // The group ID should be new.
  EXPECT_NE(original_group,
            third_browser->GetTabStripModel()->GetTabGroupForTab(1));
}

// Ensures window.tab_groups is kept in sync with the groups referenced
// in window.tabs
IN_PROC_BROWSER_TEST_F(TabRestoreTest, WindowTabGroupsMatchesWindowTabs) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  AddFileSchemeTabs(browser(), 3);
  ASSERT_EQ(4, browser()->tab_strip_model()->count());

  // Create a new browser from which to restore the first.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  BrowserWindowInterface* const second_browser =
      browser_created_observer.Wait();
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_NE(browser(), second_browser);

  const auto single_entry_group =
      browser()->tab_strip_model()->AddToNewGroup({3});
  const auto double_entry_group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});
  CloseBrowserSynchronously(browser());
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // We should have a restore entry for the window.
  const sessions::TabRestoreService::Entries& entries = service->entries();
  ASSERT_GE(entries.size(), 1u);
  ASSERT_EQ(entries.front()->type, sessions::tab_restore::Type::WINDOW);

  const auto* const window_entry =
      static_cast<sessions::tab_restore::Window*>(entries.front().get());

  ASSERT_TRUE(window_entry->tab_groups.contains(single_entry_group));
  ASSERT_TRUE(window_entry->tab_groups.contains(double_entry_group));

  // Restore the first and only tab in the single entry group.
  service->RestoreEntryById(
      BrowserLiveTabContext::From(second_browser), window_entry->tabs[3]->id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  // The window should no longer track the single entry group.
  ASSERT_FALSE(window_entry->tab_groups.contains(single_entry_group));

  // Restore one of the tabs in the double entry group.
  service->RestoreEntryById(
      BrowserLiveTabContext::From(second_browser), window_entry->tabs[2]->id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  // The window should still track the double entry group.
  ASSERT_NE(window_entry->tab_groups.find(double_entry_group),
            window_entry->tab_groups.end());
  ASSERT_TRUE(window_entry->tab_groups.contains(double_entry_group));

  // Restore the remaining tab in the double entry group.
  service->RestoreEntryById(
      BrowserLiveTabContext::From(second_browser), window_entry->tabs[1]->id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  // The window should no longer track the double entry group.
  ASSERT_FALSE(window_entry->tab_groups.contains(double_entry_group));
}

// Ensures that we can restore an entire tab group from a window all at once.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreEntireGroupInWindow) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  AddFileSchemeTabs(browser(), 3);
  ASSERT_EQ(4, browser()->tab_strip_model()->count());

  // Create a new browser from which to restore the first.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  BrowserWindowInterface* const second_browser =
      browser_created_observer.Wait();
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_NE(browser(), second_browser);

  const auto single_entry_group_id =
      browser()->tab_strip_model()->AddToNewGroup({3});
  const auto double_entry_group_id =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});
  CloseBrowserSynchronously(browser());
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // We should have a restore entry for the window.
  const sessions::TabRestoreService::Entries& entries = service->entries();
  ASSERT_GE(entries.size(), 1u);
  ASSERT_EQ(entries.front()->type, sessions::tab_restore::Type::WINDOW);

  const auto* const window_entry =
      static_cast<sessions::tab_restore::Window*>(entries.front().get());
  ASSERT_TRUE(window_entry->tab_groups.contains(single_entry_group_id));
  ASSERT_TRUE(window_entry->tab_groups.contains(double_entry_group_id));

  // Restore the double entry group.
  const auto& double_entry_group =
      *window_entry->tab_groups.at(double_entry_group_id).get();
  service->RestoreEntryById(
      BrowserLiveTabContext::From(second_browser), double_entry_group.id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);

  // The window should no longer track the double entry group.
  ASSERT_FALSE(window_entry->tab_groups.contains(double_entry_group_id));

  // Restore one of the tabs in the double entry group.
  const auto& single_entry_group =
      *window_entry->tab_groups.at(single_entry_group_id).get();
  service->RestoreEntryById(
      BrowserLiveTabContext::From(second_browser), single_entry_group.id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);

  // The window should no longer track the single entry group.
  ASSERT_FALSE(window_entry->tab_groups.contains(single_entry_group_id));

  // There should only be one tab left in the window.
  EXPECT_EQ(1u, window_entry->tabs.size());
}

// Ensure that restore of a tab group from a closed window doesn't crash the
// browser if another tab group from that windows is already open in a separate
// window (see crbug.com/503013373).
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreTabGroupFromClosedWindow) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  tab_groups::TabGroupSyncService* sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());

  // Window A
  AddHTTPSSchemeTabs(browser(), 3);
  ASSERT_EQ(4, browser()->tab_strip_model()->count());

  // Create 2 tab groups (1 and 2) in window A
  const tab_groups::TabGroupId group_1 =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});
  const tab_groups::TabGroupId group_2 =
      browser()->tab_strip_model()->AddToNewGroup({3});

  ASSERT_TRUE(sync_service->GetGroup(group_1));
  base::Uuid saved_guid_1 = sync_service->GetGroup(group_1)->saved_guid();

  // Window B
  BrowserWindowInterface* browser_b = CreateBrowser(browser()->GetProfile());
  // Window C
  BrowserWindowInterface* browser_c = CreateBrowser(browser()->GetProfile());

  ASSERT_EQ(3u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close window A
  CloseBrowserSynchronously(browser());
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Check that the TabRestoreService has the contents of the closed window.
  const sessions::TabRestoreService::Entries& entries = service->entries();
  ASSERT_GE(entries.size(), 1u);
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entries.front()->type);

  auto* window_entry =
      static_cast<sessions::tab_restore::Window*>(entries.front().get());
  ASSERT_TRUE(window_entry->tab_groups.contains(group_1));
  ASSERT_TRUE(window_entry->tab_groups.contains(group_2));

  // Get the SessionID for group 2.
  SessionID group_2_sid = window_entry->tab_groups.at(group_2)->id;

  // 3. In window B open group 1 normally (not restored)
  tab_groups::SavedTabGroupUtils::OpenSavedTabGroup(
      browser_b, saved_guid_1, tab_groups::OpeningSource::kOpenedFromRevisitUi);

  // 4. In window C restore group 2
  service->RestoreEntryById(
      BrowserLiveTabContext::From(browser_c), group_2_sid,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);

  // Checks:
  // 1. group 1 is open in window B
  auto groups_b = browser_b->tab_strip_model()->group_model()->ListTabGroups();
  ASSERT_EQ(1u, groups_b.size());
  EXPECT_EQ(2u, browser_b->tab_strip_model()
                    ->group_model()
                    ->GetTabGroup(groups_b[0])
                    ->ListTabs()
                    .length());

  // 2. group 2 is open in window C
  auto groups_c = browser_c->tab_strip_model()->group_model()->ListTabGroups();
  ASSERT_EQ(1u, groups_c.size());
  EXPECT_EQ(1u, browser_c->tab_strip_model()
                    ->group_model()
                    ->GetTabGroup(groups_c[0])
                    ->ListTabs()
                    .length());
}

// Close a split view, then restore it. The tabs should come back as a split
// view.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreSplit) {
  AddHTTPSSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  // Create a split with tabs 1 and 2.
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Close the split view.
  tab_strip_model->CloseSelectedTabs();

  // Restore.
  RestoreMostRecentlyClosed(browser());

  // Verify that the tabs are back and in a split.
  EXPECT_EQ(3, tab_strip_model->count());
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(1)->GetSplit().has_value());
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(2)->GetSplit().has_value());
  EXPECT_EQ(tab_strip_model->GetTabAtIndex(1)->GetSplit().value(),
            tab_strip_model->GetTabAtIndex(2)->GetSplit().value());
}

// Close a pinned split view, then restore it. The tabs should come back as a
// pinned split view.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestorePinnedSplit) {
  AddHTTPSSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  // Pin tabs 1 and 2.
  tab_strip_model->SetTabPinned(1, true);
  tab_strip_model->SetTabPinned(2, true);

  // Now at indexes 0 and 1, create the split view with the pinned tabs.
  tab_strip_model->ActivateTabAt(0);
  tab_strip_model->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Close the pinned split view.
  tab_strip_model->CloseSelectedTabs();

  // Restore.
  RestoreMostRecentlyClosed(browser());

  // Verify that the tabs are back, in a split, and pinned.
  EXPECT_EQ(3, tab_strip_model->count());
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(0)->IsPinned());
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(1)->IsPinned());
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(0)->GetSplit().has_value());
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(1)->GetSplit().has_value());
  EXPECT_EQ(tab_strip_model->GetTabAtIndex(0)->GetSplit().value(),
            tab_strip_model->GetTabAtIndex(1)->GetSplit().value());
}

// Close a group containing a split view, then restore it. The tabs should come
// back in a group and in a split view.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreGroupWithSplit) {
  AddHTTPSSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  // Create a group with tabs 1 and 2.
  tab_groups::TabGroupId group = tab_strip_model->AddToNewGroup({1, 2});

  // Create a split with tabs 1 and 2.
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Close the group.
  CloseGroup(group);

  // Restore the group.
  tab_groups::TabGroupId restored_group_id = RestoreGroup(group, browser(), 1);

  // Verify that the tabs are back, in a group, and in a split.
  EXPECT_EQ(3, tab_strip_model->count());
  EXPECT_EQ(restored_group_id, tab_strip_model->GetTabGroupForTab(1));
  EXPECT_EQ(restored_group_id, tab_strip_model->GetTabGroupForTab(2));
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(1)->GetSplit().has_value());
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(2)->GetSplit().has_value());
  EXPECT_EQ(tab_strip_model->GetTabAtIndex(1)->GetSplit().value(),
            tab_strip_model->GetTabAtIndex(2)->GetSplit().value());
}

// Close a split view inside an open group, then restore it. The tabs should
// come back in the group and in a split view.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreSplitInOpenGroup) {
  AddHTTPSSchemeTabs(browser(), 3);
  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  // Create a group with tabs 1, 2, and 3.
  tab_groups::TabGroupId group = tab_strip_model->AddToNewGroup({1, 2, 3});

  // Create a split with tabs 1 and 2.
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Close the split view.
  tab_strip_model->CloseSelectedTabs();

  // The group should still be open with tab 3 (now at index 1).
  EXPECT_EQ(2, tab_strip_model->count());
  EXPECT_EQ(group, tab_strip_model->GetTabGroupForTab(1));

  // Restore.
  RestoreMostRecentlyClosed(browser());

  // Verify that the tabs are back, in the group, and in a split.
  VerifySplitViewInGroup(tab_strip_model, group, /*expected_total_tabs=*/4,
                         /*expected_grouped_tabs=*/3,
                         /*expected_split_tabs=*/2);

  // The split returns ahead of the tab that stayed in the group.
  EXPECT_EQ(GURL("https://www.0.com/"),
            tab_strip_model->GetWebContentsAt(1)->GetLastCommittedURL());
  EXPECT_EQ(GURL("https://www.1.com/"),
            tab_strip_model->GetWebContentsAt(2)->GetLastCommittedURL());
  EXPECT_EQ(GURL("https://www.2.com/"),
            tab_strip_model->GetWebContentsAt(3)->GetLastCommittedURL());
}

// Close a window containing a split view, then restore it.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreWindowWithSplit) {
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  // Create a second browser window so that closing the first window doesn't
  // shut down the test process.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  BrowserWindowInterface* const second_browser =
      browser_created_observer.Wait();
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_NE(browser(), second_browser);

  // Set up the first window with 3 tabs.
  AddHTTPSSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  // Pair tabs at index 1 and 2 into a split view.
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Close the first window.
  CloseBrowserSynchronously(browser());
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // We should have a restore entry for the closed window.
  const sessions::TabRestoreService::Entries& entries = service->entries();
  ASSERT_GE(entries.size(), 1u);
  ASSERT_EQ(entries.front()->type, sessions::tab_restore::Type::WINDOW);

  // Restore the window using the second browser's context.
  ui_test_utils::BrowserCreatedObserver restored_browser_observer;
  service->RestoreEntryById(
      BrowserLiveTabContext::From(second_browser), entries.front()->id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  BrowserWindowInterface* const restored_window =
      restored_browser_observer.Wait();
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Verify the restored window contains 3 tabs, and the split is reconstructed.
  TabStripModel* restored_model = restored_window->GetTabStripModel();
  EXPECT_EQ(3, restored_model->count());
  EXPECT_TRUE(restored_model->GetTabAtIndex(1)->GetSplit().has_value());
  EXPECT_TRUE(restored_model->GetTabAtIndex(2)->GetSplit().has_value());
  EXPECT_EQ(restored_model->GetTabAtIndex(1)->GetSplit().value(),
            restored_model->GetTabAtIndex(2)->GetSplit().value());
}

// Close a window containing a group with a split view, then restore it.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreWindowWithGroupAndSplit) {
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  // Create a second browser window so that closing the first window doesn't
  // shut down the test process.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  BrowserWindowInterface* const second_browser =
      browser_created_observer.Wait();
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_NE(browser(), second_browser);

  // Set up the first window with 3 tabs.
  AddHTTPSSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  // Create a group with tabs 1 and 2.
  tab_strip_model->AddToNewGroup({1, 2});

  // Pair tabs at index 1 and 2 into a split view.
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Close the first window.
  CloseBrowserSynchronously(browser());
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // We should have a restore entry for the closed window.
  const sessions::TabRestoreService::Entries& entries = service->entries();
  ASSERT_GE(entries.size(), 1u);
  ASSERT_EQ(entries.front()->type, sessions::tab_restore::Type::WINDOW);

  // Restore the window using the second browser's context.
  ui_test_utils::BrowserCreatedObserver restored_browser_observer;
  service->RestoreEntryById(
      BrowserLiveTabContext::From(second_browser), entries.front()->id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  BrowserWindowInterface* const restored_window =
      restored_browser_observer.Wait();
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Verify the restored window contains 3 tabs, in a group, and the split is
  // reconstructed.
  TabStripModel* restored_model = restored_window->GetTabStripModel();
  EXPECT_EQ(3, restored_model->count());
  EXPECT_TRUE(restored_model->GetTabGroupForTab(1).has_value());
  EXPECT_TRUE(restored_model->GetTabGroupForTab(2).has_value());
  EXPECT_EQ(restored_model->GetTabGroupForTab(1).value(),
            restored_model->GetTabGroupForTab(2).value());
  EXPECT_TRUE(restored_model->GetTabAtIndex(1)->GetSplit().has_value());
  EXPECT_TRUE(restored_model->GetTabAtIndex(2)->GetSplit().has_value());
  EXPECT_EQ(restored_model->GetTabAtIndex(1)->GetSplit().value(),
            restored_model->GetTabAtIndex(2)->GetSplit().value());
}

// Close a split view and verify it persists after a restart.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, PRE_RestoreSplitAfterRestart) {
  // Enable session service in default mode to ensure state is saved.
  EnableSessionService();

  AddHTTPSSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  // Create a split with tabs 1 and 2.
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Close the split view.
  tab_strip_model->CloseSelectedTabs();
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreSplitAfterRestart) {
  // Enable session service in default mode.
  EnableSessionService();

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  CHECK(tab_restore_service);

  // Restore the window first.
  RestoreMostRecentlyClosed(browser());
  // Restore the split view next.
  RestoreMostRecentlyClosed(browser());

  // Verify that the tabs are back and in a split.
  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  EXPECT_EQ(3, tab_strip_model->count());
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(1)->GetSplit().has_value());
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(2)->GetSplit().has_value());
  EXPECT_EQ(tab_strip_model->GetTabAtIndex(1)->GetSplit().value(),
            tab_strip_model->GetTabAtIndex(2)->GetSplit().value());
}

// Close a split view containing one unpersistable tab (new tab) and verify its
// restoration after a restart.
IN_PROC_BROWSER_TEST_F(TabRestoreTest, PRE_RestoreSplitWithUnpersistableTab) {
  // Enable session service in default mode to ensure state is saved.
  EnableSessionService();

  AddHTTPSSchemeTabs(browser(), 1);

  // Add an unpersistable blank tab at index 2.
  chrome::AddTabAt(browser(), GURL(), -1, true);

  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  ASSERT_EQ(3, tab_strip_model->count());

  // Create a split with Tab 1 (persistable) and Tab 2 (unpersistable).
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Close the split view.
  tab_strip_model->CloseSelectedTabs();
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreSplitWithUnpersistableTab) {
  // Enable session service in default mode.
  EnableSessionService();

  // Restore the window first.
  RestoreMostRecentlyClosed(browser());
  // Restore the split view/tab next.
  RestoreMostRecentlyClosed(browser());

  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  // The unpersistable tab is not restored, so we should have exactly 2 tabs.
  EXPECT_EQ(2, tab_strip_model->count());
  // The restored tab should no longer be a part of the split.
  EXPECT_FALSE(tab_strip_model->GetTabAtIndex(1)->GetSplit().has_value());
}

// Close a split view inside an open group, then verify it persists after a
// restart.
IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       PRE_RestoreSplitInOpenGroupAfterRestart) {
  EnableSessionService();

  AddHTTPSSchemeTabs(browser(), 3);
  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  // Create a group with tabs 1, 2, and 3.
  tab_groups::TabGroupId group = tab_strip_model->AddToNewGroup({1, 2, 3});

  // Create a split with tabs 1 and 2.
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Close the split view (tabs 1 and 2).
  tab_strip_model->CloseSelectedTabs();

  // The group should still be open with tab 3 (now at index 1).
  EXPECT_EQ(2, tab_strip_model->count());
  EXPECT_EQ(group, tab_strip_model->GetTabGroupForTab(1));
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreSplitInOpenGroupAfterRestart) {
  EnableSessionService();

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  CHECK(tab_restore_service);

  // Restore the window first.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  RestoreMostRecentlyClosed(browser());
  BrowserWindowInterface* restored_browser = browser_created_observer.Wait();
  ASSERT_TRUE(restored_browser);

  // The window should now have 2 tabs, and the group should contain the
  // remaining tab.
  TabStripModel* tab_strip_model = restored_browser->GetTabStripModel();
  EXPECT_EQ(2, tab_strip_model->count());
  std::optional<tab_groups::TabGroupId> group =
      tab_strip_model->GetTabGroupForTab(1);
  ASSERT_TRUE(group.has_value());

  // Restore the split view next in the active/restored browser.
  RestoreMostRecentlyClosed(restored_browser);

  // Verify that the tabs are back, in the same group, and in a split.
  VerifySplitViewInGroup(tab_strip_model, group.value(),
                         /*expected_total_tabs=*/4,
                         /*expected_grouped_tabs=*/3,
                         /*expected_split_tabs=*/2);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, PRE_RestoreGroupWithSplitAfterRestart) {
  EnableSessionService();

  AddHTTPSSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  // Create a group with tabs 1 and 2.
  tab_groups::TabGroupId group = tab_strip_model->AddToNewGroup({1, 2});

  // Create a split with tabs 1 and 2.
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Close the saved tab group.
  CloseGroup(group);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreGroupWithSplitAfterRestart) {
  EnableSessionService();

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  CHECK(tab_restore_service);

  // Restore the window first.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  RestoreMostRecentlyClosed(browser());
  BrowserWindowInterface* restored_browser = browser_created_observer.Wait();
  ASSERT_TRUE(restored_browser);

  // The window should now have 1 NTP tab.
  TabStripModel* tab_strip_model = restored_browser->GetTabStripModel();
  EXPECT_EQ(1, tab_strip_model->count());

  // Restore the closed group next in the active/restored browser.
  RestoreMostRecentlyClosed(restored_browser);

  // Find the restored group ID.
  std::optional<tab_groups::TabGroupId> group;
  for (int i = 0; i < tab_strip_model->count(); ++i) {
    std::optional<tab_groups::TabGroupId> g =
        tab_strip_model->GetTabGroupForTab(i);
    if (g.has_value()) {
      group = g;
      break;
    }
  }
  ASSERT_TRUE(group.has_value());

  // Verify that the tabs are back, in the restored saved tab group, and in a
  // split.
  VerifySplitViewInGroup(tab_strip_model, group.value(),
                         /*expected_total_tabs=*/3,
                         /*expected_grouped_tabs=*/2,
                         /*expected_split_tabs=*/2);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, PRE_RestoreWindowWithSplitAfterRestart) {
  EnableSessionService();

  AddHTTPSSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  // Create a split with tabs 1 and 2.
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest, RestoreWindowWithSplitAfterRestart) {
  EnableSessionService();

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  CHECK(tab_restore_service);

  // Restore the closed window.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  RestoreMostRecentlyClosed(browser());
  BrowserWindowInterface* restored_browser = browser_created_observer.Wait();
  ASSERT_TRUE(restored_browser);

  // The restored window should have the split view intact.
  TabStripModel* tab_strip_model = restored_browser->GetTabStripModel();
  EXPECT_EQ(3, tab_strip_model->count());

  auto splits = tab_strip_model->ListSplits();
  EXPECT_EQ(1u, splits.size());

  split_tabs::SplitTabId split_id = *splits.begin();
  auto* split_data = tab_strip_model->GetSplitData(split_id);
  ASSERT_TRUE(split_data);
  EXPECT_EQ(2u, split_data->ListTabs().size());

  EXPECT_EQ(split_id, tab_strip_model->GetTabAtIndex(1)->GetSplit().value());
  EXPECT_EQ(split_id, tab_strip_model->GetTabAtIndex(2)->GetSplit().value());
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       PRE_RestoreWindowWithGroupedSplitAfterRestart) {
  EnableSessionService();

  AddHTTPSSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->tab_strip_model();

  // Create a group with tabs 1 and 2.
  tab_strip_model->AddToNewGroup({1, 2});

  // Create a split with tabs 1 and 2.
  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
}

IN_PROC_BROWSER_TEST_F(TabRestoreTest,
                       RestoreWindowWithGroupedSplitAfterRestart) {
  EnableSessionService();

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  CHECK(tab_restore_service);

  // Restore the closed window.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  RestoreMostRecentlyClosed(browser());
  BrowserWindowInterface* restored_browser = browser_created_observer.Wait();
  ASSERT_TRUE(restored_browser);

  // Verify that the tabs are back, in the group, and in a split.
  TabStripModel* tab_strip_model = restored_browser->GetTabStripModel();

  std::optional<tab_groups::TabGroupId> group;
  for (int i = 0; i < tab_strip_model->count(); ++i) {
    std::optional<tab_groups::TabGroupId> g =
        tab_strip_model->GetTabGroupForTab(i);
    if (g.has_value()) {
      group = g;
      break;
    }
  }
  ASSERT_TRUE(group.has_value());

  VerifySplitViewInGroup(tab_strip_model, group.value(),
                         /*expected_total_tabs=*/3,
                         /*expected_grouped_tabs=*/2,
                         /*expected_split_tabs=*/2);
}

class SoftNavigationTabRestoreTest : public TabRestoreTest {};

// TODO(crbug.com/40285531): Test is found flaky on linux, win and mac,most
// probably due to mouseclicks not working consistently.
IN_PROC_BROWSER_TEST_F(SoftNavigationTabRestoreTest,
                       DISABLED_SoftNavigationToRestoredTab) {
  // Set up a test web server.
  embedded_test_server()->ServeFilesFromSourceDirectory("content/test/data");
  content::SetupCrossSiteRedirector(embedded_test_server());
  ASSERT_TRUE(embedded_test_server()->Start());

  // Navigate to the first page.
  int starting_tab_count = browser()->tab_strip_model()->count();
  GURL soft_nav_url = embedded_test_server()->GetURL(
      "/session_history/soft-navigation-and-back.html");
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), soft_nav_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  int tab_count = browser()->tab_strip_model()->count();

  content::WaitForLoadStop(
      browser()->tab_strip_model()->GetActiveWebContents());

  // Observe soft navigations.
  ASSERT_TRUE(ExecJs(browser()->tab_strip_model()->GetActiveWebContents(), R"(
    window.soft_nav_promise = new Promise(r => {
      new PerformanceObserver(r).observe({
        type: 'soft-navigation',
      })
    });
  )",
                     content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));

  // Perform a soft navigation and wait until it's reported.
  content::SimulateMouseClickAt(
      browser()->tab_strip_model()->GetActiveWebContents(), 0,
      blink::WebMouseEvent::Button::kLeft, gfx::Point(100, 100));
  ASSERT_TRUE(ExecJs(browser()->tab_strip_model()->GetActiveWebContents(), R"(
    window.soft_nav_promise;
  )"));

  // Close the tab.
  int closed_tab_index = tab_count - 1;
  CloseTab(closed_tab_index);
  EXPECT_EQ(starting_tab_count, browser()->tab_strip_model()->count());

  // Restore the tab.
  ASSERT_NO_FATAL_FAILURE(RestoreTab(browser(), closed_tab_index));

  // Soft-navigate back.
  content::SimulateMouseClickAt(
      browser()->tab_strip_model()->GetActiveWebContents(), 0,
      blink::WebMouseEvent::Button::kLeft, gfx::Point(100, 100));

  // TODO(crbug.com/40283341) - We're not actually getting a report on
  // the second navigation, as they are not committed. We need to actually wait
  // for the second soft navigation and see that it fires, once the bug is
  // fixed.

  // And make sure everything looks right.
  EXPECT_EQ(starting_tab_count + 1, browser()->tab_strip_model()->count());
  EXPECT_EQ(closed_tab_index, browser()->tab_strip_model()->active_index());
  // TODO(crbug.com/40283341) - validate the the URL is back to the
  // original one, once the bug is fixed.
}

class TabRestoreSavedGroupsTest : public TabRestoreTest {
 public:
  // Adds |how_many| tabs to the given browser, all navigated to the youtube.com
  // so when they are closed they are logged in TabRestore. Returns the final
  // number of tabs.
  void AddTabs(BrowserWindowInterface* browser, int how_many) {
    for (int i = 0; i < how_many; ++i) {
      AddTab(browser, GURL("https://www.youtube.com"));
    }
  }

  // Adds tab navigated to |url| in the given |browser|.
  void AddTab(BrowserWindowInterface* browser, const GURL& url) {
    ui_test_utils::NavigateToURLWithDisposition(
        browser, url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  }

  split_tabs::SplitTabId SplitFirstTwoTabsInGroup(
      TabStripModel* model,
      const tab_groups::TabGroupId& group_id) {
    const gfx::Range tabs =
        model->group_model()->GetTabGroup(group_id)->ListTabs();
    CHECK_GE(tabs.length(), 2u);
    const int lead_idx = static_cast<int>(tabs.start());
    const int trail_idx = lead_idx + 1;
    model->ActivateTabAt(lead_idx);
    model->AddToNewSplit({trail_idx}, split_tabs::SplitTabVisualData(),
                         split_tabs::SplitTabCreatedSource::kToolbarButton);
    std::optional<split_tabs::SplitTabId> split_id =
        model->GetTabAtIndex(lead_idx)->GetSplit();
    CHECK(split_id.has_value());
    EXPECT_EQ(split_id, model->GetTabAtIndex(trail_idx)->GetSplit());
    return *split_id;
  }

  base::Uuid CreateAndCloseSplitSavedGroup(int num_group_tabs) {
    AddHTTPSSchemeTabs(browser(), num_group_tabs);
    TabStripModel* model = browser()->GetTabStripModel();
    CHECK_EQ(1 + num_group_tabs, model->count());

    std::vector<int> indices;
    for (int i = 1; i <= num_group_tabs; ++i) {
      indices.push_back(i);
    }
    const tab_groups::TabGroupId group_id = model->AddToNewGroup(indices);
    tab_groups::TabGroupSyncService* sync_service =
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(
            browser()->GetProfile());
    CHECK(sync_service);
    const std::optional<tab_groups::SavedTabGroup> saved_group =
        sync_service->GetGroup(group_id);
    CHECK(saved_group.has_value());
    const base::Uuid saved_guid = saved_group->saved_guid();

    SplitFirstTwoTabsInGroup(model, group_id);
    CloseGroup(group_id);
    CHECK_EQ(1, model->count());
    CHECK(!sync_service->GetGroup(saved_guid)->local_group_id().has_value());
    return saved_guid;
  }
};

// Close a group, then restore it. The group should continue to be saved.
IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest, RestoreGroup) {
  AddTabs(browser(), 2);
  tab_groups::TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(service);

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});
  ASSERT_TRUE(service->GetGroup(group));
  base::Uuid saved_group_id = service->GetGroup(group)->saved_guid();

  // Close the group.
  CloseGroup(group);

  // Restore the group.
  chrome::RestoreTab(browser());

  // Check that there is only 1 saved group after restoring.
  ASSERT_TRUE(service->GetGroup(saved_group_id));
  EXPECT_EQ(1u, service->GetAllGroups().size());

  const std::optional<tab_groups::SavedTabGroup> saved_group =
      service->GetGroup(saved_group_id);

  // Verify the saved group reopend properly. The local group id should be
  // different since it is respun when restoring to avoid conflicts.
  EXPECT_TRUE(saved_group->local_group_id().has_value());
  EXPECT_EQ(saved_group_id, saved_group->saved_guid());
  EXPECT_EQ(2u, saved_group->saved_tabs().size());

  // Check the number of tabs in the tabstrip are the same.
  EXPECT_EQ(browser()
                ->tab_strip_model()
                ->group_model()
                ->GetTabGroup(saved_group->local_group_id().value())
                ->ListTabs(),
            gfx::Range(1, 3));
}

// Verify that a restored group which is already open does not open a new group
// but focuses a tab in the group.
// TODO(crbug.com/353618704): Re-enable this test
#if defined(ADDRESS_SANITIZER) || defined(MEMORY_SANITIZER)
#define MAYBE_RestoreSavedGroupFocusedIfOpenAlready \
  DISABLED_RestoreSavedGroupFocusedIfOpenAlready
#else
#define MAYBE_RestoreSavedGroupFocusedIfOpenAlready \
  RestoreSavedGroupFocusedIfOpenAlready
#endif
IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest,
                       MAYBE_RestoreSavedGroupFocusedIfOpenAlready) {
  tab_groups::TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(service);

  AddTabs(browser(), 2);
  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});
  TabGroup* const tab_group =
      browser()->tab_strip_model()->group_model()->GetTabGroup(group);
  CHECK(tab_group);

  ASSERT_TRUE(service->GetGroup(group));
  base::Uuid saved_group_id = service->GetGroup(group)->saved_guid();

  // Close the group.
  browser()->tab_strip_model()->CloseAllTabsInGroup(group);

  // Reopen the group.
  service->OpenTabGroup(
      saved_group_id,
      std::make_unique<tab_groups::TabGroupActionContextDesktop>(
          browser(), tab_groups::OpeningSource::kOpenedFromTabRestore));

  // Focus a tab not in the group.
  browser()->tab_strip_model()->ActivateTabAt(0);
  EXPECT_EQ(0, browser()->tab_strip_model()->active_index());

  // Restore it.
  chrome::RestoreTab(browser());

  // Check first tab in group focused.
  EXPECT_EQ(1, browser()->tab_strip_model()->active_index());
  std::optional<tab_groups::TabGroupId> restored_group_id =
      browser()->tab_strip_model()->GetActiveTab()->GetGroup();
  ASSERT_TRUE(restored_group_id.has_value());
  EXPECT_TRUE(service->GetGroup(restored_group_id.value()));
}

// Verify that when restored tabs in unsaved groups make the group saved.
IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest, RestoreTabInUnsavedGroup) {
  tab_groups::TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(service);

  // Open 2 unique tabs. Duplicate URLs are not reopened when restoring.
  AddTab(browser(), GURL("https://www.1.com"));
  AddTab(browser(), GURL("https://www.2.com"));

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});

  // Close the first tab in the group.
  CloseTab(1);

  // Restore it.
  chrome::RestoreTab(browser());

  // Check that there is still only 1 saved group after restoring.
  ASSERT_EQ(1u, service->GetAllGroups().size());

  // Verify the tab that was just restored and the tab that was open in the
  // group are saved.
  tab_groups::SavedTabGroup saved_group = service->GetAllGroups()[0];
  EXPECT_EQ(group, saved_group.local_group_id().value());
  ASSERT_EQ(2u, saved_group.saved_tabs().size());

  // Check the number of tabs in the tabstrip are the same.
  EXPECT_EQ(browser()
                ->tab_strip_model()
                ->group_model()
                ->GetTabGroup(group)
                ->ListTabs(),
            gfx::Range(1, 3));

  // Closing all tabs individually should unsave the group but do it manually in
  // case that behavior changes in the future.
  service->RemoveGroup(group);

  // Close both tabs individually and restore them. Verify both tabs added to
  // the group.
  CloseTab(1);
  CloseTab(1);

  // Restore the first tab.
  chrome::RestoreTab(browser());

  // Check that there is only 1 saved group after restoring. And it only has the
  // one tab we have restored.
  saved_group = service->GetAllGroups()[0];
  ASSERT_EQ(1u, service->GetAllGroups().size());
  EXPECT_EQ(1u, saved_group.saved_tabs().size());

  // Restore the second tab.
  chrome::RestoreTab(browser());

  // Check that there is still only 1 saved group after restoring. It should
  // have 2 tabs now.
  saved_group = service->GetAllGroups()[0];
  ASSERT_EQ(1u, service->GetAllGroups().size());
  EXPECT_EQ(2u, saved_group.saved_tabs().size());
}

// Verify restoring a tab part of a currently open saved group, adds the tab to
// the saved group.
IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest, RestoreTabInSavedGroup) {
  tab_groups::TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(service);

  AddTab(browser(), GURL("https://www.1.com"));
  AddTab(browser(), GURL("https://www.2.com"));

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});

  ASSERT_TRUE(service->GetGroup(group));
  base::Uuid saved_group_id = service->GetGroup(group)->saved_guid();
  EXPECT_EQ(1u, service->GetAllGroups().size());

  // Close the first tab in the group.
  CloseTab(1);

  tab_groups::SavedTabGroup saved_group = *service->GetGroup(saved_group_id);

  EXPECT_TRUE(saved_group.local_group_id().has_value());
  EXPECT_EQ(saved_group_id, saved_group.saved_guid());
  EXPECT_EQ(1u, saved_group.saved_tabs().size());

  // Restore the tab.
  chrome::RestoreTab(browser());

  saved_group = *service->GetGroup(saved_group_id);

  // Verify the saved group reopend properly. The local group id should be
  // different since it is respun when restoring to avoid conflicts.
  EXPECT_TRUE(saved_group.local_group_id().has_value());
  EXPECT_EQ(saved_group_id, saved_group.saved_guid());
  EXPECT_EQ(2u, saved_group.saved_tabs().size());

  // Check the number of tabs in the tabstrip are the same.
  EXPECT_EQ(browser()
                ->tab_strip_model()
                ->group_model()
                ->GetTabGroup(saved_group.local_group_id().value())
                ->ListTabs(),
            gfx::Range(1, 3));
}

// A tab closed from the middle of an open saved group returns to its original
// index, not the end of the group.
IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest,
                       RestoreTabInSavedGroupAtOriginalIndex) {
  tab_groups::TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(service);

  const GURL url1("https://www.1.com/");
  const GURL url2("https://www.2.com/");
  const GURL url3("https://www.3.com/");
  AddTab(browser(), url1);
  AddTab(browser(), url2);
  AddTab(browser(), url3);

  TabStripModel* const tab_strip_model = browser()->tab_strip_model();
  const tab_groups::TabGroupId group =
      tab_strip_model->AddToNewGroup({1, 2, 3});
  ASSERT_TRUE(service->GetGroup(group));

  // Close the first tab in the group.
  CloseTab(1);
  ASSERT_EQ(gfx::Range(1, 3),
            tab_strip_model->group_model()->GetTabGroup(group)->ListTabs());

  // Restored at its original index in the group, and active.
  EXPECT_EQ(group, RestoreTab(browser(), /*expected_tabstrip_index=*/1));

  EXPECT_EQ(gfx::Range(1, 4),
            tab_strip_model->group_model()->GetTabGroup(group)->ListTabs());

  // The tabs in the group should be back in their original order.
  EXPECT_EQ(url1, tab_strip_model->GetWebContentsAt(1)->GetLastCommittedURL());
  EXPECT_EQ(url2, tab_strip_model->GetWebContentsAt(2)->GetLastCommittedURL());
  EXPECT_EQ(url3, tab_strip_model->GetWebContentsAt(3)->GetLastCommittedURL());

  // The saved group should reflect the same ordering.
  const std::optional<tab_groups::SavedTabGroup> saved_group =
      service->GetGroup(group);
  ASSERT_TRUE(saved_group);
  ASSERT_EQ(3u, saved_group->saved_tabs().size());
  EXPECT_EQ(url1, saved_group->saved_tabs()[0].url());
  EXPECT_EQ(url2, saved_group->saved_tabs()[1].url());
  EXPECT_EQ(url3, saved_group->saved_tabs()[2].url());
}

// A tab whose group moved to another window while it was closed returns to its
// index within that group, not its old index in the old window.
IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest,
                       RestoreTabAfterGroupMovedToAnotherWindow) {
  const GURL url1("https://www.1.com/");
  const GURL url2("https://www.2.com/");
  const GURL url3("https://www.3.com/");
  AddTab(browser(), url1);
  AddTab(browser(), url2);
  AddTab(browser(), url3);

  const tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2, 3});

  // Index 2 of the window, but index 1 of the group.
  CloseTab(2);

  // Move the group to a second window, where it lands at a different index.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("https://www.4.com/"),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  BrowserWindowInterface* const second_browser =
      browser_created_observer.Wait();
  ASSERT_NE(browser(), second_browser);
  chrome::MoveGroupToExistingWindow(browser(), second_browser, group);

  TabStripModel* const second_tab_strip_model =
      second_browser->GetTabStripModel();
  ASSERT_TRUE(second_tab_strip_model->group_model()->ContainsTabGroup(group));
  const gfx::Range group_indices_before =
      second_tab_strip_model->group_model()->GetTabGroup(group)->ListTabs();
  ASSERT_EQ(2u, group_indices_before.length());

  content::WebContents* const restored_contents =
      RestoreMostRecentlyClosed(second_browser);
  ASSERT_TRUE(restored_contents);

  // The tab is back in the middle of the group in its new window.
  const int restored_index =
      second_tab_strip_model->GetIndexOfWebContents(restored_contents);
  ASSERT_EQ(static_cast<int>(group_indices_before.start()) + 1, restored_index);
  EXPECT_EQ(group, second_tab_strip_model->GetTabGroupForTab(restored_index));
  EXPECT_EQ(url1, second_tab_strip_model->GetWebContentsAt(restored_index - 1)
                      ->GetLastCommittedURL());
  EXPECT_EQ(url2, second_tab_strip_model->GetWebContentsAt(restored_index)
                      ->GetLastCommittedURL());
  EXPECT_EQ(url3, second_tab_strip_model->GetWebContentsAt(restored_index + 1)
                      ->GetLastCommittedURL());
}

// Verify closing all tabs in a group individually, then restoring all of the
// tabs puts them in the same group.
IN_PROC_BROWSER_TEST_F(
    TabRestoreSavedGroupsTest,
    ClosingAllTabsInGroupThenRestoringTabsPutsThemInSameGroup) {
  tab_groups::TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(service);

  AddTab(browser(), GURL("https://www.1.com"));
  AddTab(browser(), GURL("https://www.2.com"));
  AddTab(browser(), GURL("https://www.3.com"));

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2, 3});

  ASSERT_TRUE(service->GetGroup(group));
  base::Uuid saved_group_id = service->GetGroup(group)->saved_guid();
  EXPECT_EQ(1u, service->GetAllGroups().size());

  // Close all tabs in the group one by one.
  CloseTab(3);
  CloseTab(2);
  CloseTab(1);

  EXPECT_TRUE(service->GetAllGroups().empty());
  EXPECT_TRUE(
      browser()->tab_strip_model()->group_model()->ListTabGroups().empty());

  // Restore the tab.
  chrome::RestoreTab(browser());
  EXPECT_EQ(1u, service->GetAllGroups().size());
  EXPECT_EQ(
      1u, browser()->tab_strip_model()->group_model()->ListTabGroups().size());

  tab_groups::TabGroupId restored_id =
      browser()->tab_strip_model()->group_model()->ListTabGroups().back();
  ASSERT_TRUE(service->GetGroup(restored_id));

  chrome::RestoreTab(browser());
  EXPECT_EQ(1u, service->GetAllGroups().size());
  EXPECT_EQ(
      1u, browser()->tab_strip_model()->group_model()->ListTabGroups().size());

  chrome::RestoreTab(browser());
  EXPECT_EQ(1u, service->GetAllGroups().size());
  EXPECT_EQ(
      1u, browser()->tab_strip_model()->group_model()->ListTabGroups().size());

  tab_groups::SavedTabGroup saved_group = *service->GetGroup(restored_id);

  // Verify the saved group reopend properly. The local group id should be
  // different since it is respun when restoring to avoid conflicts.
  EXPECT_NE(saved_group_id, saved_group.saved_guid());
  EXPECT_EQ(3u, saved_group.saved_tabs().size());

  // Check the number of tabs in the tabstrip are the same.
  EXPECT_EQ(browser()
                ->tab_strip_model()
                ->group_model()
                ->GetTabGroup(saved_group.local_group_id().value())
                ->ListTabs(),
            gfx::Range(1, 4));
}

// Verify restoring a tab part of a recently restored saved group, adds the tab
// to the saved group.
IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest,
                       RestoreTabAfterGroupRestored) {
  tab_groups::TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(service);

  AddTab(browser(), GURL("https://www.1.com"));
  AddTab(browser(), GURL("https://www.2.com"));

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});

  ASSERT_TRUE(service->GetGroup(group));
  base::Uuid saved_group_id = service->GetGroup(group)->saved_guid();
  EXPECT_EQ(1u, service->GetAllGroups().size());

  // Close the first tab in the group.
  CloseTab(1);

  // Close the group.
  CloseGroup(group);

  tab_groups::SavedTabGroup saved_group = *service->GetGroup(saved_group_id);

  EXPECT_FALSE(saved_group.local_group_id().has_value());
  EXPECT_EQ(saved_group_id, saved_group.saved_guid());
  EXPECT_EQ(1u, saved_group.saved_tabs().size());

  // Restore the group.
  chrome::RestoreTab(browser());
  saved_group = *service->GetGroup(saved_group_id);

  // Verify the saved group reopened properly. The local group id should be
  // different since it is respun when restoring to avoid conflicts.
  EXPECT_TRUE(saved_group.local_group_id().has_value());
  EXPECT_EQ(saved_group_id, saved_group.saved_guid());
  EXPECT_EQ(1u, saved_group.saved_tabs().size());

  // Restore the tab.
  chrome::RestoreTab(browser());
  saved_group = *service->GetGroup(saved_group_id);

  ASSERT_EQ(
      1u, browser()->tab_strip_model()->group_model()->ListTabGroups().size());
  // Verify that the second tab was added to the group.
  EXPECT_EQ(2u, saved_group.saved_tabs().size());

  // Check the number of tabs in the tabstrip are the same.
  EXPECT_EQ(browser()
                ->tab_strip_model()
                ->group_model()
                ->GetTabGroup(saved_group.local_group_id().value())
                ->ListTabs(),
            gfx::Range(1, 3));
}

// Verify restoring a tab part of a closed group, opens the entire group and
// adds the tab to it with its navigation stack.
// TODO(crbug.com/446752962): Re-enable this test
#if BUILDFLAG(IS_MAC)
#define MAYBE_RestoreTabWhenGroupIsClosed \
  DISABLED_RestoreTabWhenGroupIsClosed
#else
#define MAYBE_RestoreTabWhenGroupIsClosed RestoreTabWhenGroupIsClosed
#endif
IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest,
                       MAYBE_RestoreTabWhenGroupIsClosed) {
  tab_groups::TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(service);

  AddTab(browser(), GURL("https://www.1.com"));
  AddTab(browser(), GURL("https://www.2.com"));

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});

  ASSERT_TRUE(service->GetGroup(group));
  base::Uuid saved_group_id = service->GetGroup(group)->saved_guid();
  EXPECT_EQ(1u, service->GetAllGroups().size());

  // Navigate the second tab in the group a few times.
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetWebContentsAt(2);
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("https://www.3.com"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("https://www.4.com"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  EXPECT_EQ(3, web_contents->GetController().GetEntryCount());

  // Close the second tab in the group.
  CloseTab(2);

  // Close the group.
  browser()->tab_strip_model()->CloseAllTabsInGroup(group);

  EXPECT_EQ(1u, service->GetAllGroups().size());

  tab_groups::SavedTabGroup saved_group = *service->GetGroup(saved_group_id);

  EXPECT_FALSE(saved_group.local_group_id().has_value());
  EXPECT_EQ(saved_group_id, saved_group.saved_guid());
  EXPECT_EQ(1u, saved_group.saved_tabs().size());

  // There should be one tab left in the browser.
  EXPECT_EQ(1, browser()->tab_strip_model()->count());

  // Restore the tab we navigated on which should be the last entry.
  sessions::TabRestoreService* trs_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_EQ(2u, trs_service->entries().size());
  trs_service->RestoreEntryById(
      BrowserLiveTabContext::From(browser()), trs_service->entries().back()->id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  EXPECT_EQ(3, browser()->tab_strip_model()->count());

  saved_group = *service->GetGroup(saved_group_id);

  // Verify the saved tab was added to the correct group.
  EXPECT_TRUE(saved_group.local_group_id().has_value());
  EXPECT_EQ(saved_group_id, saved_group.saved_guid());
  EXPECT_EQ(2u, saved_group.saved_tabs().size());

  // Check the number of tabs in the tabstrip are the same.
  // State: |New Tab| Group[|Restored Tab 1| |Restored Tab 2|]
  EXPECT_EQ(browser()
                ->tab_strip_model()
                ->group_model()
                ->GetTabGroup(saved_group.local_group_id().value())
                ->ListTabs(),
            gfx::Range(1, 3));

  content::WebContents* restored_contents =
      browser()->tab_strip_model()->GetWebContentsAt(2);
  EXPECT_EQ(3, restored_contents->GetController().GetEntryCount());
}

// Verify restoring a window with a saved group (that is closed) opens the saved
// group in the window instead of creating a new group.
IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest,
                       RestoreWindowWithClosedSavedGroup) {
  tab_groups::TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(service);

  AddTab(browser(), GURL("https://www.1.com"));
  AddTab(browser(), GURL("https://www.2.com"));

  // Add tabs to a group.
  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});

  ASSERT_TRUE(service->GetGroup(group));
  base::Uuid saved_group_id = service->GetGroup(group)->saved_guid();
  EXPECT_EQ(1u, service->GetAllGroups().size());

  // Create a new browser.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the first browser.
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Use the newly opened browser to restore the closed window.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::RestoreTab(GetLastActiveBrowserWindowInterfaceWithAnyProfile());
  BrowserWindowInterface* const browser = browser_created_observer.Wait();
  const std::vector<tab_groups::TabGroupId>& group_ids =
      browser->GetTabStripModel()->group_model()->ListTabGroups();

  // Check that the restored window has 3 tabs, 1 group that is still saved
  // with the same saved group id.
  EXPECT_EQ(3, browser->GetTabStripModel()->count());
  EXPECT_EQ(1u, service->GetAllGroups().size());
  EXPECT_EQ(1u, group_ids.size());
  EXPECT_TRUE(service->GetGroup(group_ids[0]));
  EXPECT_TRUE(service->GetGroup(saved_group_id));

  tab_groups::SavedTabGroup saved_group = *service->GetGroup(saved_group_id);

  EXPECT_TRUE(saved_group.local_group_id().has_value());
  EXPECT_EQ(saved_group_id, saved_group.saved_guid());
  EXPECT_EQ(2u, saved_group.saved_tabs().size());
}

// Verify that restoring a window with a saved group that is already open does
// not restore that group twice.
// TODO(crbug.com/353618704): Re-enable this test
#if defined(ADDRESS_SANITIZER) || defined(MEMORY_SANITIZER)
#define MAYBE_RestoreWindowWithOpenedSavedGroup \
  DISABLED_RestoreWindowWithOpenedSavedGroup
#else
#define MAYBE_RestoreWindowWithOpenedSavedGroup \
  RestoreWindowWithOpenedSavedGroup
#endif
IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest,
                       MAYBE_RestoreWindowWithOpenedSavedGroup) {
  tab_groups::TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(service);

  AddTab(browser(), GURL("https://www.1.com"));
  AddTab(browser(), GURL("https://www.2.com"));
  AddTab(browser(), GURL("https://www.3.com"));

  // Add tabs to a group.
  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});

  // Set the visual data here.
  tab_groups::TabGroupVisualData original_visual_data(
      u"Title", tab_groups::TabGroupColorId::kYellow);
  browser()->tab_strip_model()->ChangeTabGroupVisuals(
      group, original_visual_data, true);

  ASSERT_TRUE(service->GetGroup(group));
  base::Uuid saved_group_id = service->GetGroup(group)->saved_guid();
  EXPECT_EQ(1u, service->GetAllGroups().size());

  // Create a new browser.
  auto browser_created_observer =
      std::make_optional<ui_test_utils::BrowserCreatedObserver>();
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  BrowserWindowInterface* const second_browser =
      browser_created_observer->Wait();
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the first browser.
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Open the saved group in the second browser.
  service->OpenTabGroup(
      saved_group_id,
      std::make_unique<tab_groups::TabGroupActionContextDesktop>(
          second_browser, tab_groups::OpeningSource::kOpenedFromTabRestore));

  // Use the second browser to restore the closed window.
  browser_created_observer.emplace();
  chrome::RestoreTab(second_browser);
  BrowserWindowInterface* const first_browser =
      browser_created_observer->Wait();

  const std::vector<tab_groups::TabGroupId>& first_browser_group_ids =
      first_browser->GetTabStripModel()->group_model()->ListTabGroups();
  const std::vector<tab_groups::TabGroupId>& second_browser_group_ids =
      second_browser->GetTabStripModel()->group_model()->ListTabGroups();

  // Verify there is only 1 saved group, the first browser has 4 tabs (how it
  // was originally), and the second browser has 1 tab (new tab page).
  EXPECT_EQ(1u, service->GetAllGroups().size());
  EXPECT_EQ(4, first_browser->GetTabStripModel()->count());
  EXPECT_EQ(1, second_browser->GetTabStripModel()->count());

  EXPECT_TRUE(second_browser_group_ids.empty());
  EXPECT_EQ(1u, first_browser_group_ids.size());
  EXPECT_TRUE(service->GetGroup(first_browser_group_ids[0]));
  EXPECT_TRUE(service->GetGroup(saved_group_id));

  tab_groups::SavedTabGroup saved_group = *service->GetGroup(saved_group_id);

  EXPECT_TRUE(saved_group.local_group_id().has_value());
  EXPECT_EQ(saved_group_id, saved_group.saved_guid());
  EXPECT_EQ(2u, saved_group.saved_tabs().size());
  EXPECT_EQ(original_visual_data,
            *first_browser->GetTabStripModel()
                 ->group_model()
                 ->GetTabGroup(saved_group.local_group_id().value())
                 ->visual_data());
}

IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest,
                       PRE_SavedGroupNotDuplicatedAfterRestart) {
  // Enable session service in default mode.
  EnableSessionService();

  // Navigate to url1 in the current tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url1_, ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Add the tab to a group.
  browser()->tab_strip_model()->AddToNewGroup({0});
}

IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest,
                       SavedGroupNotDuplicatedAfterRestart) {
  // Enable session service in default mode.
  EnableSessionService();

  tab_groups::TabGroupSyncService* service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(service);

  // Verify there is only 1 saved group in the model and it is not open.
  ASSERT_EQ(1u, service->GetAllGroups().size());
  tab_groups::SavedTabGroup saved_group = service->GetAllGroups()[0];
  EXPECT_EQ(std::nullopt, saved_group.local_group_id());

  const base::Uuid& saved_id = saved_group.saved_guid();

  // Restore the group.
  // We use this over RestoreGroup() since we don't have reference to the
  // previous group id defined in the PRE step to this test.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::RestoreTab(browser());
  BrowserWindowInterface* const restored_browser =
      browser_created_observer.Wait();

  // Verify the browser has a single tab group.
  TabGroupModel* group_model =
      restored_browser->GetTabStripModel()->group_model();
  EXPECT_EQ(1u, group_model->ListTabGroups().size());

  // Verify there is still only 1 saved group and that it is open now.
  EXPECT_EQ(1u, service->GetAllGroups().size());
  saved_group = *service->GetGroup(saved_id);
  EXPECT_TRUE(saved_group.local_group_id().has_value());
  EXPECT_EQ(1u, group_model->ListTabGroups().size());

  // Verify the local group id exists in the TabGroupModel of the new browser.
  EXPECT_TRUE(
      group_model->ContainsTabGroup(saved_group.local_group_id().value()));
}

IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest,
                       RestoreWindowWithAlreadyOpenSplitSavedGroup) {
  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(tab_restore_service);
  tab_groups::TabGroupSyncService* sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(sync_service);

  BrowserWindowInterface* const second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_NE(browser(), second_browser);

  AddHTTPSSchemeTabs(second_browser, 2);
  TabStripModel* second_model = second_browser->GetTabStripModel();
  ASSERT_EQ(3, second_model->count());

  const tab_groups::TabGroupId closed_window_group_id =
      second_model->AddToNewGroup({1, 2});
  const std::optional<tab_groups::SavedTabGroup> saved_group =
      sync_service->GetGroup(closed_window_group_id);
  ASSERT_TRUE(saved_group.has_value());
  const base::Uuid saved_guid = saved_group->saved_guid();

  SplitFirstTwoTabsInGroup(second_model, closed_window_group_id);

  CloseBrowserSynchronously(second_browser);
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_FALSE(
      sync_service->GetGroup(saved_guid)->local_group_id().has_value());

  const sessions::TabRestoreService::Entries& entries =
      tab_restore_service->entries();
  ASSERT_FALSE(entries.empty());
  ASSERT_EQ(sessions::tab_restore::Type::WINDOW, entries.front()->type);

  // Reopen the Saved Tab Group in the remaining window and put its tabs into a
  // live Split View before restoring the closed window.
  std::optional<tab_groups::LocalTabGroupID> reopened_group_id =
      tab_groups::SavedTabGroupUtils::OpenSavedTabGroup(
          browser(), saved_guid,
          tab_groups::OpeningSource::kOpenedFromRevisitUi);
  ASSERT_TRUE(reopened_group_id.has_value());

  TabStripModel* first_model = browser()->GetTabStripModel();
  const split_tabs::SplitTabId live_split_id =
      SplitFirstTwoTabsInGroup(first_model, *reopened_group_id);

  ui_test_utils::BrowserCreatedObserver restored_browser_observer;
  tab_restore_service->RestoreEntryById(
      BrowserLiveTabContext::From(browser()), entries.front()->id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  BrowserWindowInterface* const restored_window =
      restored_browser_observer.Wait();
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  TabStripModel* restored_model = restored_window->GetTabStripModel();
  EXPECT_EQ(3, restored_model->count());
  EXPECT_EQ(1, first_model->count());
  const std::vector<tab_groups::TabGroupId> restored_groups =
      restored_model->group_model()->ListTabGroups();
  ASSERT_EQ(1u, restored_groups.size());
  const gfx::Range restored_group_tabs = restored_model->group_model()
                                             ->GetTabGroup(restored_groups[0])
                                             ->ListTabs();
  ASSERT_EQ(2u, restored_group_tabs.length());
  const int lead_idx = static_cast<int>(restored_group_tabs.start());
  const int trail_idx = lead_idx + 1;
  EXPECT_EQ(live_split_id, restored_model->GetTabAtIndex(lead_idx)->GetSplit());
  EXPECT_EQ(live_split_id,
            restored_model->GetTabAtIndex(trail_idx)->GetSplit());
}

IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest,
                       RestoreGroupWithAlreadyOpenSplitSavedGroup) {
  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(tab_restore_service);

  const base::Uuid saved_guid = CreateAndCloseSplitSavedGroup(3);

  const sessions::TabRestoreService::Entries& entries =
      tab_restore_service->entries();
  ASSERT_FALSE(entries.empty());
  ASSERT_EQ(sessions::tab_restore::Type::GROUP, entries.front()->type);

  // Reopen the 3-tab Saved Tab Group, recreate the live Split View, and
  // restore the closed GROUP entry.
  std::optional<tab_groups::LocalTabGroupID> reopened_group_id =
      tab_groups::SavedTabGroupUtils::OpenSavedTabGroup(
          browser(), saved_guid,
          tab_groups::OpeningSource::kOpenedFromRevisitUi);
  ASSERT_TRUE(reopened_group_id.has_value());

  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(4, model->count());
  const split_tabs::SplitTabId live_split_id =
      SplitFirstTwoTabsInGroup(model, *reopened_group_id);

  tab_restore_service->RestoreEntryById(
      BrowserLiveTabContext::From(browser()), entries.front()->id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);

  EXPECT_EQ(4, model->count());
  const gfx::Range group_tabs =
      model->group_model()->GetTabGroup(*reopened_group_id)->ListTabs();
  ASSERT_EQ(3u, group_tabs.length());
  const int lead_idx = static_cast<int>(group_tabs.start());
  EXPECT_EQ(live_split_id, model->GetTabAtIndex(lead_idx)->GetSplit());
  EXPECT_EQ(live_split_id, model->GetTabAtIndex(lead_idx + 1)->GetSplit());
}

IN_PROC_BROWSER_TEST_F(TabRestoreSavedGroupsTest,
                       RestoreGroupWithShrunkAlreadyOpenSplitSavedGroup) {
  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(tab_restore_service);

  const base::Uuid saved_guid = CreateAndCloseSplitSavedGroup(3);

  const sessions::TabRestoreService::Entries& entries =
      tab_restore_service->entries();
  ASSERT_FALSE(entries.empty());
  ASSERT_EQ(sessions::tab_restore::Type::GROUP, entries.front()->type);

  // Reopen the 3-tab Saved Tab Group, close one tab inside the live group so
  // `local_group_live_tabs.size() < group.tabs.size()`, place the remaining 2
  // live tabs into a Split View, and restore the closed 3-tab GROUP entry.
  std::optional<tab_groups::LocalTabGroupID> reopened_shrunk_group_id =
      tab_groups::SavedTabGroupUtils::OpenSavedTabGroup(
          browser(), saved_guid,
          tab_groups::OpeningSource::kOpenedFromRevisitUi);
  ASSERT_TRUE(reopened_shrunk_group_id.has_value());

  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(4, model->count());
  gfx::Range shrunk_tabs =
      model->group_model()->GetTabGroup(*reopened_shrunk_group_id)->ListTabs();
  ASSERT_EQ(3u, shrunk_tabs.length());
  {
    const int third_tab_index = static_cast<int>(shrunk_tabs.end() - 1);
    content::WebContentsDestroyedWatcher destroyed_watcher(
        model->GetWebContentsAt(third_tab_index));
    model->CloseWebContentsAt(third_tab_index,
                              TabCloseTypes::CLOSE_USER_GESTURE);
    destroyed_watcher.Wait();
  }
  ASSERT_EQ(3, model->count());

  const split_tabs::SplitTabId live_split_id =
      SplitFirstTwoTabsInGroup(model, *reopened_shrunk_group_id);

  tab_restore_service->RestoreEntryById(
      BrowserLiveTabContext::From(browser()), entries.front()->id,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab);

  EXPECT_EQ(3, model->count());
  shrunk_tabs =
      model->group_model()->GetTabGroup(*reopened_shrunk_group_id)->ListTabs();
  ASSERT_EQ(2u, shrunk_tabs.length());
  const int lead_idx = static_cast<int>(shrunk_tabs.start());
  EXPECT_EQ(live_split_id, model->GetTabAtIndex(lead_idx)->GetSplit());
  EXPECT_EQ(live_split_id, model->GetTabAtIndex(lead_idx + 1)->GetSplit());
}

class TabRestoreVerticalTabsTest : public TabRestoreTest {
 public:
  TabRestoreVerticalTabsTest() = default;
  TabRestoreVerticalTabsTest(const TabRestoreVerticalTabsTest&) = delete;
  TabRestoreVerticalTabsTest& operator=(const TabRestoreVerticalTabsTest&) =
      delete;

  void SetUpOnMainThread() override {
    TabRestoreTest::SetUpOnMainThread();
    tabs::VerticalTabStripStateController::From(browser())
        ->SetVerticalTabsEnabled(true);
  }

 protected:
  const bool kIsCollapsed = true;
  const int kUncollapsedWidth = 200;
};

IN_PROC_BROWSER_TEST_F(TabRestoreVerticalTabsTest,
                       RestoreVerticalTabStripState) {
  // Enable session service in default mode.
  AddFileSchemeTabs(browser(), 1);

  auto* state_controller =
      tabs::VerticalTabStripStateController::From(browser());
  state_controller->RequestCollapse(kIsCollapsed);
  state_controller->SetUncollapsedWidth(kUncollapsedWidth);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return state_controller->IsCollapsed() == kIsCollapsed; }));

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the first browser.
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Restore the closed window.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::RestoreTab(GetLastActiveBrowserWindowInterfaceWithAnyProfile());
  BrowserWindowInterface* const restored_browser_window =
      browser_created_observer.Wait();
  // Verify the state.
  auto* new_state_controller =
      tabs::VerticalTabStripStateController::From(restored_browser_window);
  EXPECT_EQ(new_state_controller->IsCollapsed(), kIsCollapsed);
  EXPECT_EQ(new_state_controller->GetUncollapsedWidth(), kUncollapsedWidth);
}

class TabRestoreFocusModeTest : public TabRestoreTest {
 public:
  TabRestoreFocusModeTest() {
    scoped_feature_list.InitAndEnableFeature(features::kTabGroupsFocusing);
    dependency_manager_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &TabRestoreFocusModeTest::RegisterFakeServices,
                base::Unretained(this)));
  }

  TabRestoreFocusModeTest(const TabRestoreFocusModeTest&) = delete;
  TabRestoreFocusModeTest& operator=(const TabRestoreFocusModeTest&) = delete;

 protected:
  void RegisterFakeServices(content::BrowserContext* context) {
    collaboration::messaging::MessagingBackendServiceFactory::GetInstance()
        ->SetTestingFactory(
            context, base::BindRepeating([](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
              return std::make_unique<
                  collaboration::messaging::EmptyMessagingBackendService>();
            }));
  }

  tab_groups::TabGroupId CreateFocusedEphemeralGroup(
      TabStripModel* tab_strip_model,
      const std::vector<int>& indices) {
    const tab_groups::TabGroupId group =
        tab_strip_model->EnterFocusMode(indices);
    EXPECT_TRUE(tab_strip_model->IsEphemeralTabGroup(group));
    return group;
  }

  base::Uuid PromoteAndGetSavedGuid(
      TabStripModel* tab_strip_model,
      const tab_groups::TabGroupId& group,
      const tab_groups::TabGroupVisualData& visuals) {
    tab_strip_model->ChangeTabGroupVisuals(group, visuals);
    tab_strip_model->PromoteEphemeralTabGroup(group);
    tab_groups::TabGroupSyncService* sync_service =
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(
            browser()->GetProfile());
    EXPECT_TRUE(sync_service && sync_service->GetGroup(group).has_value());
    return sync_service->GetGroup(group)->saved_guid();
  }

  void ExpectPromoted(const sessions::tab_restore::Tab& tab,
                      const tab_groups::TabGroupId& group,
                      const base::Uuid& saved_guid,
                      const tab_groups::TabGroupVisualData& visuals) {
    EXPECT_EQ(std::nullopt, tab.ephemeral_group);
    EXPECT_EQ(group, tab.group);
    ASSERT_TRUE(tab.group_visual_data.has_value());
    EXPECT_EQ(visuals, *tab.group_visual_data);
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return tab.saved_group_id.has_value(); }));
    EXPECT_EQ(saved_guid, tab.saved_group_id);
  }

  base::test::ScopedFeatureList scoped_feature_list;
  base::CallbackListSubscription dependency_manager_subscription_;
};

IN_PROC_BROWSER_TEST_F(TabRestoreFocusModeTest, RestoreFocusedTabGroup) {
  AddFileSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(tab_strip_model->SupportsTabGroups());

  const tab_groups::TabGroupId group = tab_strip_model->AddToNewGroup({0, 1});
  tab_strip_model->EnterFocusMode(group);
  EXPECT_EQ(group, tab_strip_model->GetFocusedGroup());

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the first browser.
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Restore the closed window.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::RestoreTab(GetLastActiveBrowserWindowInterfaceWithAnyProfile());
  BrowserWindowInterface* const restored_browser_window =
      browser_created_observer.Wait();

  // Verify that the restored window is in focus mode for the group.
  TabStripModel* restored_tab_strip_model =
      restored_browser_window->GetTabStripModel();
  EXPECT_TRUE(restored_tab_strip_model->GetFocusedGroup().has_value());
  EXPECT_EQ(restored_tab_strip_model->GetTabGroupForTab(0),
            restored_tab_strip_model->GetFocusedGroup());
}

IN_PROC_BROWSER_TEST_F(TabRestoreFocusModeTest,
                       DoNotRestoreEphemeralFocusedTabGroupOnWindowClose) {
  AddFileSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(tab_strip_model->SupportsTabGroups());

  const tab_groups::TabGroupId group =
      tab_strip_model->EnterFocusMode({0, 1, 2});
  EXPECT_EQ(group, tab_strip_model->GetFocusedGroup());
  EXPECT_TRUE(tab_strip_model->IsEphemeralTabGroup(group));

  // Close one tab in the ephemeral group before closing the window.
  CloseTab(2);
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_FALSE(service->entries().empty());
  ASSERT_EQ(sessions::tab_restore::Type::TAB, service->entries().front()->type);
  const auto* closed_tab = static_cast<const sessions::tab_restore::Tab*>(
      service->entries().front().get());
  EXPECT_EQ(group, closed_tab->ephemeral_group);

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), chrome::ChromeUINewTabURLAsGURL(),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the first browser while the ephemeral group is focused.
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(std::nullopt, closed_tab->ephemeral_group);

  // Restore the closed window.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::RestoreTab(GetLastActiveBrowserWindowInterfaceWithAnyProfile());
  BrowserWindowInterface* const restored_browser_window =
      browser_created_observer.Wait();

  // Verify that the restored window is NOT in focus mode and has no tab groups.
  TabStripModel* restored_tab_strip_model =
      restored_browser_window->GetTabStripModel();
  EXPECT_FALSE(restored_tab_strip_model->GetFocusedGroup().has_value());
  EXPECT_TRUE(restored_tab_strip_model->group_model()->ListTabGroups().empty());
  for (int i = 0; i < restored_tab_strip_model->count(); ++i) {
    EXPECT_FALSE(restored_tab_strip_model->GetTabGroupForTab(i).has_value());
  }
}

IN_PROC_BROWSER_TEST_F(TabRestoreFocusModeTest,
                       RestoreTabFromEphemeralTabGroup) {
  AddFileSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(tab_strip_model->SupportsTabGroups());
  ASSERT_EQ(3, tab_strip_model->count());

  const tab_groups::TabGroupId group =
      tab_strip_model->EnterFocusMode({0, 1, 2});
  ASSERT_TRUE(tab_strip_model->IsEphemeralTabGroup(group));

  // Close one tab in the ephemeral group.
  CloseTab(2);
  ASSERT_EQ(2, tab_strip_model->count());

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_FALSE(service->entries().empty());
  ASSERT_EQ(sessions::tab_restore::Type::TAB, service->entries().front()->type);
  const auto* closed_tab = static_cast<const sessions::tab_restore::Tab*>(
      service->entries().front().get());
  EXPECT_EQ(std::nullopt, closed_tab->group);
  EXPECT_EQ(std::nullopt, closed_tab->group_visual_data);
  EXPECT_EQ(std::nullopt, closed_tab->saved_group_id);
  EXPECT_EQ(group, closed_tab->ephemeral_group);

  // Restoring while the ephemeral group is still open should restore the tab
  // back into the ephemeral group without saving the group to sync.
  chrome::RestoreTab(browser());
  ASSERT_EQ(3, tab_strip_model->count());
  EXPECT_EQ(group, tab_strip_model->GetTabGroupForTab(2));
  EXPECT_TRUE(tab_strip_model->IsEphemeralTabGroup(group));

  tab_groups::TabGroupSyncService* sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  if (sync_service) {
    EXPECT_FALSE(sync_service->GetGroup(group).has_value());
  }

  // Close the tab again, then exit focus mode (which removes the ephemeral
  // group and clears `ephemeral_group` via GroupClosed).
  CloseTab(2);
  ASSERT_EQ(2, tab_strip_model->count());
  ASSERT_EQ(sessions::tab_restore::Type::TAB, service->entries().front()->type);
  const auto* closed_tab_before_exit =
      static_cast<const sessions::tab_restore::Tab*>(
          service->entries().front().get());
  EXPECT_EQ(group, closed_tab_before_exit->ephemeral_group);

  tab_strip_model->ExitFocusMode();
  EXPECT_FALSE(tab_strip_model->GetFocusedGroup().has_value());
  EXPECT_TRUE(tab_strip_model->group_model()->ListTabGroups().empty());
  EXPECT_EQ(std::nullopt, closed_tab_before_exit->ephemeral_group);

  // Restoring after the ephemeral group is closed should restore as a normal
  // ungrouped tab and not recreate the group.
  chrome::RestoreTab(browser());
  ASSERT_EQ(3, tab_strip_model->count());
  EXPECT_FALSE(tab_strip_model->GetTabGroupForTab(2).has_value());
  EXPECT_TRUE(tab_strip_model->group_model()->ListTabGroups().empty());

  // Enter focus mode on {1, 2}, close both tabs one by one so closing the last
  // tab removes the ephemeral group and clears `ephemeral_group` on both.
  const tab_groups::TabGroupId second_group =
      tab_strip_model->EnterFocusMode({1, 2});
  CloseTab(2);
  const auto* first_closed = static_cast<const sessions::tab_restore::Tab*>(
      service->entries().front().get());
  EXPECT_EQ(second_group, first_closed->ephemeral_group);
  CloseTab(1);
  EXPECT_TRUE(tab_strip_model->group_model()->ListTabGroups().empty());
  EXPECT_EQ(std::nullopt, first_closed->ephemeral_group);
  const auto* second_closed = static_cast<const sessions::tab_restore::Tab*>(
      service->entries().front().get());
  EXPECT_EQ(std::nullopt, second_closed->ephemeral_group);
}

IN_PROC_BROWSER_TEST_F(TabRestoreFocusModeTest,
                       RestoreTabAfterEphemeralGroupPromoted) {
  AddHTTPSSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(tab_strip_model->SupportsTabGroups());
  ASSERT_EQ(3, tab_strip_model->count());
  const tab_groups::TabGroupId group =
      CreateFocusedEphemeralGroup(tab_strip_model, {1, 2});

  CloseTab(2);
  ASSERT_EQ(2, tab_strip_model->count());

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_FALSE(service->entries().empty());
  ASSERT_EQ(sessions::tab_restore::Type::TAB, service->entries().front()->type);
  const auto* closed_tab = static_cast<const sessions::tab_restore::Tab*>(
      service->entries().front().get());
  const SessionID closed_tab_id = closed_tab->id;
  EXPECT_EQ(std::nullopt, closed_tab->group);
  EXPECT_EQ(group, closed_tab->ephemeral_group);

  const tab_groups::TabGroupVisualData promoted_visuals(
      u"Promoted Group", tab_groups::TabGroupColorId::kBlue);
  const base::Uuid saved_guid =
      PromoteAndGetSavedGuid(tab_strip_model, group, promoted_visuals);
  ExpectPromoted(*closed_tab, group, saved_guid, promoted_visuals);

  CloseGroup(group);
  ASSERT_EQ(1, tab_strip_model->count());
  ASSERT_TRUE(tab_strip_model->group_model()->ListTabGroups().empty());

  service->RestoreEntryById(BrowserLiveTabContext::From(browser()),
                            closed_tab_id,
                            ui::mojom::WindowOpenDisposition::kUnknown);
  ASSERT_EQ(3, tab_strip_model->count());
  ASSERT_EQ(1u, tab_strip_model->group_model()->ListTabGroups().size());

  tab_groups::TabGroupSyncService* sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  const std::optional<tab_groups::SavedTabGroup> restored_saved_group =
      sync_service->GetGroup(saved_guid);
  ASSERT_TRUE(restored_saved_group.has_value());
  ASSERT_TRUE(restored_saved_group->local_group_id().has_value());
  const tab_groups::TabGroupId restored_group =
      *restored_saved_group->local_group_id();
  EXPECT_FALSE(tab_strip_model->IsEphemeralTabGroup(restored_group));
  EXPECT_EQ(2u, tab_strip_model->group_model()
                    ->GetTabGroup(restored_group)
                    ->ListTabs()
                    .length());
  EXPECT_EQ(promoted_visuals, *tab_strip_model->group_model()
                                   ->GetTabGroup(restored_group)
                                   ->visual_data());
}

IN_PROC_BROWSER_TEST_F(TabRestoreFocusModeTest,
                       RestoreSplitAfterEphemeralGroupPromoted) {
  AddHTTPSSchemeTabs(browser(), 3);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(tab_strip_model->SupportsTabGroups());
  ASSERT_EQ(4, tab_strip_model->count());
  const tab_groups::TabGroupId group =
      CreateFocusedEphemeralGroup(tab_strip_model, {1, 2, 3});

  tab_strip_model->ActivateTabAt(1);
  tab_strip_model->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  tab_strip_model->CloseSelectedTabs();
  ASSERT_EQ(2, tab_strip_model->count());

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_FALSE(service->entries().empty());
  ASSERT_EQ(sessions::tab_restore::Type::SPLIT,
            service->entries().front()->type);
  const auto* closed_split = static_cast<const sessions::tab_restore::Split*>(
      service->entries().front().get());
  const SessionID closed_split_id = closed_split->id;
  ASSERT_EQ(2u, closed_split->tabs.size());
  for (const auto& tab : closed_split->tabs) {
    EXPECT_EQ(std::nullopt, tab->group);
    EXPECT_EQ(group, tab->ephemeral_group);
  }

  const tab_groups::TabGroupVisualData promoted_visuals(
      u"Promoted Split Group", tab_groups::TabGroupColorId::kGreen);
  const base::Uuid saved_guid =
      PromoteAndGetSavedGuid(tab_strip_model, group, promoted_visuals);
  for (const auto& tab : closed_split->tabs) {
    ExpectPromoted(*tab, group, saved_guid, promoted_visuals);
  }

  CloseGroup(group);
  ASSERT_EQ(1, tab_strip_model->count());
  ASSERT_TRUE(tab_strip_model->group_model()->ListTabGroups().empty());

  service->RestoreEntryById(BrowserLiveTabContext::From(browser()),
                            closed_split_id,
                            ui::mojom::WindowOpenDisposition::kUnknown);
  tab_groups::TabGroupSyncService* sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  const std::optional<tab_groups::SavedTabGroup> restored_saved_group =
      sync_service->GetGroup(saved_guid);
  ASSERT_TRUE(restored_saved_group.has_value());
  ASSERT_TRUE(restored_saved_group->local_group_id().has_value());
  VerifySplitViewInGroup(tab_strip_model,
                         *restored_saved_group->local_group_id(),
                         /*expected_total_tabs=*/4,
                         /*expected_grouped_tabs=*/3,
                         /*expected_split_tabs=*/2);
}

IN_PROC_BROWSER_TEST_F(TabRestoreFocusModeTest,
                       PRE_RestorePromotedTabAfterRestart) {
  EnableSessionService();
  AddHTTPSSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(tab_strip_model->SupportsTabGroups());
  ASSERT_EQ(3, tab_strip_model->count());
  const tab_groups::TabGroupId group =
      CreateFocusedEphemeralGroup(tab_strip_model, {1, 2});

  CloseTab(2);
  ASSERT_EQ(2, tab_strip_model->count());
  PromoteAndGetSavedGuid(
      tab_strip_model, group,
      tab_groups::TabGroupVisualData(u"Promoted Group",
                                     tab_groups::TabGroupColorId::kBlue));
}

IN_PROC_BROWSER_TEST_F(TabRestoreFocusModeTest,
                       RestorePromotedTabAfterRestart) {
  EnableSessionService();

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  RestoreMostRecentlyClosed(browser());
  BrowserWindowInterface* restored_browser = browser_created_observer.Wait();
  ASSERT_TRUE(restored_browser);

  TabStripModel* tab_strip_model = restored_browser->GetTabStripModel();
  ASSERT_EQ(2, tab_strip_model->count());
  std::optional<tab_groups::TabGroupId> group =
      tab_strip_model->GetTabGroupForTab(1);
  ASSERT_TRUE(group.has_value());

  RestoreMostRecentlyClosed(restored_browser);
  ASSERT_EQ(3, tab_strip_model->count());
  EXPECT_EQ(group, tab_strip_model->GetTabGroupForTab(2));
  EXPECT_EQ(
      2u,
      tab_strip_model->group_model()->GetTabGroup(*group)->ListTabs().length());
}

IN_PROC_BROWSER_TEST_F(TabRestoreFocusModeTest,
                       PromoteEphemeralGroupWithSyncServiceUninitialized) {
  AddHTTPSSchemeTabs(browser(), 2);
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_TRUE(tab_strip_model->SupportsTabGroups());
  ASSERT_EQ(3, tab_strip_model->count());

  tab_groups::TabGroupSyncService* sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser()->GetProfile());
  ASSERT_TRUE(sync_service);
  sync_service->SetIsInitializedForTesting(false);

  const tab_groups::TabGroupId group =
      CreateFocusedEphemeralGroup(tab_strip_model, {1, 2});

  CloseTab(2);
  ASSERT_EQ(2, tab_strip_model->count());

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_FALSE(service->entries().empty());
  ASSERT_EQ(sessions::tab_restore::Type::TAB, service->entries().front()->type);
  const auto* closed_tab = static_cast<const sessions::tab_restore::Tab*>(
      service->entries().front().get());
  EXPECT_EQ(std::nullopt, closed_tab->group);
  EXPECT_EQ(group, closed_tab->ephemeral_group);

  const tab_groups::TabGroupVisualData promoted_visuals(
      u"Uninitialized Sync Group", tab_groups::TabGroupColorId::kCyan);
  tab_strip_model->ChangeTabGroupVisuals(group, promoted_visuals);
  tab_strip_model->PromoteEphemeralTabGroup(group);

  EXPECT_EQ(std::nullopt, closed_tab->ephemeral_group);
  EXPECT_EQ(group, closed_tab->group);
  EXPECT_FALSE(closed_tab->saved_group_id.has_value());
  ASSERT_TRUE(closed_tab->group_visual_data.has_value());
  EXPECT_EQ(promoted_visuals, *closed_tab->group_visual_data);

  sync_service->SetIsInitializedForTesting(true);
  ASSERT_TRUE(sync_service->GetGroup(group).has_value());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return closed_tab->saved_group_id.has_value(); }));
  EXPECT_EQ(sync_service->GetGroup(group)->saved_guid(),
            closed_tab->saved_group_id);
}

}  // namespace sessions
