// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_commands.h"

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/functional/bind.h"
#include "base/path_service.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/current_thread.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/commerce/commerce_ui_tab_helper.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tab_search_bubble_host.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/commerce/core/pref_names.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_paths.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_features.h"
#include "url/gurl.h"

namespace chrome {

class BrowserCommandsTest : public InProcessBrowserTest {
 public:
  BrowserCommandsTest() : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {}

  net::test_server::EmbeddedTestServer https_server_;

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    base::FilePath path;
    base::PathService::Get(content::DIR_TEST_DATA, &path);
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.ServeFilesFromDirectory(path);
    https_server_.AddDefaultHandlers(GetChromeTestDataDir());
    ASSERT_TRUE(https_server_.Start());
  }

  static constexpr char kUrl[] = "chrome://version/";

  void AddTabs(BrowserWindowInterface* browser, int num_tabs) {
    for (int i = 0; i < num_tabs; ++i) {
      chrome::NewTab(browser, NewTabTypes::kNoUserAction);
    }
  }

  void AddTabs(int num_tabs) { AddTabs(browser(), num_tabs); }

  void CheckBrowserContainsTabGroupWithSize(
      const BrowserWindowInterface* browser,
      tab_groups::TabGroupId group_id,
      size_t size) {
    EXPECT_TRUE(
        browser->GetTabStripModel()->group_model()->ContainsTabGroup(group_id));
    EXPECT_EQ(size, browser->GetTabStripModel()
                        ->group_model()
                        ->GetTabGroup(group_id)
                        ->ListTabs()
                        .length());
  }

  class ReloadObserver : public content::WebContentsObserver {
   public:
    ~ReloadObserver() override = default;

    int load_count() const { return load_count_; }
    void SetWebContents(content::WebContents* web_contents) {
      Observe(web_contents);
    }

    // content::WebContentsObserver
    void DidStartLoading() override { load_count_++; }

   private:
    int load_count_ = 0;
  };
};

// Verify that calling BookmarkCurrentTab() just after closing all tabs doesn't
// cause a crash. https://crbug.com/40557069
IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, BookmarkCurrentTabAfterCloseTabs) {
  browser()->tab_strip_model()->CloseAllTabs();
  BookmarkCurrentTab(browser());
}

// Verify that all of selected tabs are refreshed after executing a reload
// command. https://crbug.com/41400681
IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, ReloadSelectedTabs) {
  constexpr int kTabCount = 3;
  std::vector<ReloadObserver> watcher_vec(kTabCount);
  for (int i = 0; i < kTabCount; i++) {
    ASSERT_TRUE(AddTabAtIndexToBrowser(browser(), i + 1, GURL(kUrl),
                                       ui::PAGE_TRANSITION_LINK, false));
    content::WebContents* tab =
        browser()->tab_strip_model()->GetWebContentsAt(i + 1);
    watcher_vec[i].SetWebContents(tab);
  }

  for (ReloadObserver& watcher : watcher_vec) {
    EXPECT_EQ(0, watcher.load_count());
  }

  // Add two tabs to the selection (the last one created remains selected) and
  // trigger a reload command on all of them.
  for (int i = 0; i < kTabCount - 1; i++) {
    browser()->tab_strip_model()->SelectTabAt(i + 1);
  }
  EXPECT_TRUE(chrome::ExecuteCommand(browser(), IDC_RELOAD));

  int load_sum = 0;
  for (ReloadObserver& watcher : watcher_vec) {
    load_sum += watcher.load_count();
  }
  EXPECT_EQ(kTabCount, load_sum);
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, ReloadSelectedTabsWithinSplitView) {
  // Add 5 tabs.
  constexpr int kTabCount = 5;
  for (int i = 0; i < kTabCount; i++) {
    ASSERT_TRUE(AddTabAtIndexToBrowser(browser(), i + 1, GURL(kUrl),
                                       ui::PAGE_TRANSITION_LINK, false));
  }
  // Helper to stop all tabs. Otherwise, reloading an already-loading tab won't
  // cause a new load.
  auto stop_all_tabs = [&]() {
    for (int i = 0; i < kTabCount; i++) {
      content::WebContents* tab =
          browser()->tab_strip_model()->GetWebContentsAt(i + 1);
      tab->Stop();
    }
  };

  // Create a split tab.
  browser()->tab_strip_model()->AddToNewSplit(
      {3},
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide,
                                     1.0f),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Track how many times each tab is reloaded.
  std::vector<ReloadObserver> reload_observers(kTabCount);
  for (int i = 0; i < kTabCount; i++) {
    content::WebContents* tab =
        browser()->tab_strip_model()->GetWebContentsAt(i + 1);
    reload_observers[i].SetWebContents(tab);
  }
  // Helper to get reload counts as a vector to use in `EXPECT_THAT`.
  auto get_reloads = [&]() {
    std::vector<int> reloads;
    for (ReloadObserver& watcher : reload_observers) {
      reloads.push_back(watcher.load_count());
    }
    return reloads;
  };

  // The split tab should be active.
  EXPECT_THAT(browser()
                  ->tab_strip_model()
                  ->selection_model()
                  .GetListSelectionModel()
                  .selected_indices(),
              testing::ElementsAre(4, 5));
  EXPECT_EQ(browser()->tab_strip_model()->active_index(), 5);
  EXPECT_THAT(get_reloads(), testing::ElementsAre(0, 0, 0, 0, 0));

  // Reload with only the split tab selected. Only the active view should
  // reload.
  EXPECT_TRUE(chrome::ExecuteCommand(browser(), IDC_RELOAD));
  EXPECT_THAT(get_reloads(), testing::ElementsAre(0, 0, 0, 0, 1));
  stop_all_tabs();

  // Select 1st tab.
  browser()->tab_strip_model()->SelectTabAt(1);
  EXPECT_THAT(browser()
                  ->tab_strip_model()
                  ->selection_model()
                  .GetListSelectionModel()
                  .selected_indices(),
              testing::ElementsAre(1, 4, 5));
  EXPECT_EQ(browser()->tab_strip_model()->active_index(), 1);

  // Reload with the split tab selected but not active. All selected tabs should
  // reload.
  EXPECT_TRUE(chrome::ExecuteCommand(browser(), IDC_RELOAD));
  EXPECT_THAT(get_reloads(), testing::ElementsAre(1, 0, 0, 1, 2));
  stop_all_tabs();

  // Activate the split tab.
  browser()->tab_strip_model()->SelectTabAt(5);
  EXPECT_THAT(browser()
                  ->tab_strip_model()
                  ->selection_model()
                  .GetListSelectionModel()
                  .selected_indices(),
              testing::ElementsAre(1, 4, 5));
  EXPECT_EQ(browser()->tab_strip_model()->active_index(), 5);

  // Reload with the split 4|5 tab selected and active. All selected tabs should
  // reload.
  EXPECT_TRUE(chrome::ExecuteCommand(browser(), IDC_RELOAD));
  EXPECT_THAT(get_reloads(), testing::ElementsAre(2, 0, 0, 2, 3));
  stop_all_tabs();
}

// With kCloseHotkeySplitView enabled, only the active tab in the split view is
// closed.
IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, OnlyCloseActiveTabInSplitView) {
  // Add 2 tabs.
  constexpr int kTabCount = 3;
  for (int i = 1; i < kTabCount; i++) {
    ASSERT_TRUE(AddTabAtIndexToBrowser(browser(), i, GURL(kUrl),
                                       ui::PAGE_TRANSITION_LINK, false));
  }

  EXPECT_EQ(kTabCount, browser()->tab_strip_model()->count());

  // Add second last tab to split view with the last tab.
  browser()->tab_strip_model()->AddToNewSplit(
      {kTabCount - 2},
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide,
                                     1.0f),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_TRUE(browser()->tab_strip_model()->GetActiveTab()->IsSplit());

  EXPECT_TRUE(chrome::ExecuteCommand(browser(), IDC_CLOSE_TAB));

  EXPECT_FALSE(browser()->tab_strip_model()->GetActiveTab()->IsSplit());
  EXPECT_EQ(2, browser()->tab_strip_model()->count());
}

// All tabs in the selection model get closed.
IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, CloseAllTabsInSelectionModel) {
  // Add 4 tabs.
  constexpr int kTabCount = 4;
  for (int i = 1; i < kTabCount; i++) {
    ASSERT_TRUE(AddTabAtIndexToBrowser(browser(), i, GURL(kUrl),
                                       ui::PAGE_TRANSITION_LINK, false));
  }

  EXPECT_EQ(kTabCount, browser()->tab_strip_model()->count());

  // Add second last tab to split view with the last tab.
  browser()->tab_strip_model()->AddToNewSplit(
      {kTabCount - 2},
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide,
                                     1.0f),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_TRUE(browser()->tab_strip_model()->GetActiveTab()->IsSplit());

  // Add a non-split tab to the selection model.
  browser()->tab_strip_model()->SelectTabAt(kTabCount - 3);

  EXPECT_TRUE(chrome::ExecuteCommand(browser(), IDC_CLOSE_TAB));

  // Only one, non-split tab should remain.
  EXPECT_FALSE(browser()->tab_strip_model()->GetActiveTab()->IsSplit());
  EXPECT_EQ(1, browser()->tab_strip_model()->count());
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, MoveTabsToNewWindow) {
  // Single Tab Move to New Window.
  // 1 (Current) + 1 (Added) = 2
  AddTabs(1);
  std::vector<int> indices = {0};
  // 2 (Current) - 1 (Moved) = 1
  auto browser_created_observer =
      std::make_optional<ui_test_utils::BrowserCreatedObserver>();
  chrome::MoveTabsToNewWindow(browser(), indices);
  const BrowserWindowInterface* const second_browser =
      browser_created_observer->Wait();
  ASSERT_TRUE(browser()->GetTabStripModel()->count() == 1);

  // Multi-Tab Move to New Window.
  // 1 (Current) + 3 (Added) = 4
  AddTabs(3);
  indices = {0, 1};
  // 4 (Current) - 2 (Moved) = 2
  browser_created_observer.emplace();
  chrome::MoveTabsToNewWindow(browser(), indices);
  const BrowserWindowInterface* const third_browser =
      browser_created_observer->Wait();
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  // Check that the two additional windows have been created.
  EXPECT_EQ(3u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Check that the tabs made it to other windows.
  EXPECT_EQ(1, second_browser->GetTabStripModel()->count());
  EXPECT_EQ(2, third_browser->GetTabStripModel()->count());
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, MoveTabsToNewWindow_WithGroup) {
  // Three tabs with first two in a group
  AddTabs(2);
  std::vector<int> indices = {1, 2};
  tab_groups::TabGroupId group_id =
      browser()->tab_strip_model()->AddToNewGroup(indices);
  browser()->tab_strip_model()->ChangeTabGroupVisuals(
      group_id, tab_groups::TabGroupVisualData(
                    u"Test Group", tab_groups::TabGroupColorId::kGrey));

  // Move both tabs in the group to a new window.
  auto browser_created_observer =
      std::make_optional<ui_test_utils::BrowserCreatedObserver>();
  chrome::MoveTabsToNewWindow(browser(), indices);
  const BrowserWindowInterface* const second_browser =
      browser_created_observer->Wait();

  // Original browser has one tab and no group.
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_FALSE(
      browser()->GetTabStripModel()->group_model()->ContainsTabGroup(group_id));

  // New browser has two tabs with the tab group.
  ASSERT_EQ(2, second_browser->GetTabStripModel()->count());
  CheckBrowserContainsTabGroupWithSize(second_browser, group_id, 2u);
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest,
                       MoveTabsToNewWindow_FromContextMenuWithGroup) {
  // Two tabs with second tab in a group.
  AddTabs(1);
  tab_groups::TabGroupId group_id =
      browser()->tab_strip_model()->AddToNewGroup({1});
  browser()->tab_strip_model()->ChangeTabGroupVisuals(
      group_id, tab_groups::TabGroupVisualData(
                    u"Test Group", tab_groups::TabGroupColorId::kGrey));

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  EXPECT_TRUE(browser()->tab_strip_model()->IsContextMenuCommandEnabled(
      browser()->tab_strip_model()->GetTabAtIndex(1),
      TabStripModel::CommandMoveTabsToNewWindow));
  browser()->tab_strip_model()->ExecuteContextMenuCommand(
      browser()->tab_strip_model()->GetTabAtIndex(1),
      TabStripModel::CommandMoveTabsToNewWindow);
  const BrowserWindowInterface* const second_browser =
      browser_created_observer.Wait();

  // Original browser has one tab and no group.
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_FALSE(
      browser()->GetTabStripModel()->group_model()->ContainsTabGroup(group_id));

  // New browser has one tab with the tab group.
  EXPECT_EQ(1, second_browser->GetTabStripModel()->count());
  CheckBrowserContainsTabGroupWithSize(second_browser, group_id, 1u);
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest,
                       MoveSingleTabFromMultiTabGroupToNewWindow) {
  // Three tabs with first two in a group.
  AddTabs(2);
  tab_groups::TabGroupId group_id =
      browser()->tab_strip_model()->AddToNewGroup({0, 1});
  browser()->tab_strip_model()->ChangeTabGroupVisuals(
      group_id, tab_groups::TabGroupVisualData(
                    u"Test Group", tab_groups::TabGroupColorId::kGrey));

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  EXPECT_TRUE(browser()->tab_strip_model()->IsContextMenuCommandEnabled(
      browser()->tab_strip_model()->GetTabAtIndex(0),
      TabStripModel::CommandMoveTabsToNewWindow));
  browser()->tab_strip_model()->ExecuteContextMenuCommand(
      browser()->tab_strip_model()->GetTabAtIndex(0),
      TabStripModel::CommandMoveTabsToNewWindow);
  const BrowserWindowInterface* const second_browser =
      browser_created_observer.Wait();

  // Original browser has two tabs with the tab group having 1 tab.
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_TRUE(
      browser()->GetTabStripModel()->group_model()->ContainsTabGroup(group_id));
  CheckBrowserContainsTabGroupWithSize(browser(), group_id, 1u);

  // New browser has one ungrouped tab.
  EXPECT_EQ(1, second_browser->GetTabStripModel()->count());
  EXPECT_EQ(std::nullopt,
            second_browser->GetTabStripModel()->GetTabAtIndex(0)->GetGroup());
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, MoveTabsToNewWindow_WithSplitView) {
  // Three tabs with last two in a group
  AddTabs(2);
  browser()->tab_strip_model()->ActivateTabAt(2);
  const split_tabs::SplitTabId split_id =
      browser()->tab_strip_model()->AddToNewSplit(
          {1},
          split_tabs::SplitTabVisualData(
              split_tabs::SplitTabLayout::kSideBySide, 1.0f),
          split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Move both tabs in the split to a new window.
  auto browser_created_observer =
      std::make_optional<ui_test_utils::BrowserCreatedObserver>();
  chrome::MoveTabsToNewWindow(browser(), {1, 2});
  const BrowserWindowInterface* const second_browser =
      browser_created_observer->Wait();

  // Original browser has one tab and no split view.
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_FALSE(browser()->GetTabStripModel()->ContainsSplit(split_id));

  // New browser has two tabs with the split view.
  ASSERT_EQ(2, second_browser->GetTabStripModel()->count());
  EXPECT_TRUE(second_browser->GetTabStripModel()->ContainsSplit(split_id));
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest,
                       MoveTabsToNewWindow_WithTabsAndCollections) {
  // Seven tabs with the following structure: 0 1gs 2gs 3g 4 5 6
  AddTabs(6);
  browser()->tab_strip_model()->ActivateTabAt(1);
  const split_tabs::SplitTabId split_id =
      browser()->tab_strip_model()->AddToNewSplit(
          {2},
          split_tabs::SplitTabVisualData(
              split_tabs::SplitTabLayout::kSideBySide, 1.0f),
          split_tabs::SplitTabCreatedSource::kToolbarButton);
  tab_groups::TabGroupId group_id =
      browser()->tab_strip_model()->AddToNewGroup({1, 2, 3});

  // Move tabs 1 through 4 to a new window.
  auto browser_created_observer =
      std::make_optional<ui_test_utils::BrowserCreatedObserver>();
  chrome::MoveTabsToNewWindow(browser(), {1, 2, 3, 4});
  const BrowserWindowInterface* const second_browser =
      browser_created_observer->Wait();

  // Original browser has three tabs and no split view or group.
  ASSERT_EQ(3, browser()->GetTabStripModel()->count());
  EXPECT_FALSE(browser()->GetTabStripModel()->ContainsSplit(split_id));
  EXPECT_FALSE(
      browser()->GetTabStripModel()->group_model()->ContainsTabGroup(group_id));

  // New browser has 4 tabs with a split and group.
  ASSERT_EQ(4, second_browser->GetTabStripModel()->count());
  EXPECT_TRUE(second_browser->GetTabStripModel()->ContainsSplit(split_id));
  CheckBrowserContainsTabGroupWithSize(second_browser, group_id, 3u);
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, MoveGroupToNewWindow) {
  AddTabs(2);
  std::vector<int> indices = {1, 2};
  tab_groups::TabGroupId group_id =
      browser()->tab_strip_model()->AddToNewGroup(indices);
  browser()->tab_strip_model()->ChangeTabGroupVisuals(
      group_id, tab_groups::TabGroupVisualData(
                    u"Test Group", tab_groups::TabGroupColorId::kGrey));

  auto browser_created_observer =
      std::make_optional<ui_test_utils::BrowserCreatedObserver>();
  chrome::MoveGroupToNewWindow(browser(), group_id);
  ASSERT_EQ(1, browser()->tab_strip_model()->count());

  BrowserWindowInterface* active_browser = browser_created_observer->Wait();

  CheckBrowserContainsTabGroupWithSize(active_browser, group_id, 2u);
  EXPECT_EQ(tab_groups::TabGroupVisualData(u"Test Group",
                                           tab_groups::TabGroupColorId::kGrey),
            *active_browser->tab_strip_model()
                 ->group_model()
                 ->GetTabGroup(group_id)
                 ->visual_data());
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, MoveGroupToExistingWindow) {
  // Prepare the source browser with a few tabs and a tab group.
  AddTabs(browser(), 3);
  std::vector<int> indices = {1, 2};
  tab_groups::TabGroupId group_id =
      browser()->tab_strip_model()->AddToNewGroup(indices);
  browser()->tab_strip_model()->ChangeTabGroupVisuals(
      group_id,
      tab_groups::TabGroupVisualData(u"Test Group ExistingWindow",
                                     tab_groups::TabGroupColorId::kBlue));

  // Prepare the target browser (existing window).
  BrowserWindowInterface* target_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  ASSERT_TRUE(target_browser);
  AddTabs(target_browser, 1);

  // Perform the move to the existing window.
  chrome::MoveGroupToExistingWindow(browser(), target_browser, group_id);

  // Verify the source window no longer contains the tab group.
  EXPECT_FALSE(
      browser()->tab_strip_model()->group_model()->ContainsTabGroup(group_id));
  EXPECT_EQ(2, browser()->tab_strip_model()->count());

  // Verify the target window received the tab group with correct properties.
  CheckBrowserContainsTabGroupWithSize(target_browser, group_id, 2u);
  EXPECT_EQ(tab_groups::TabGroupVisualData(u"Test Group ExistingWindow",
                                           tab_groups::TabGroupColorId::kBlue),
            *target_browser->tab_strip_model()
                 ->group_model()
                 ->GetTabGroup(group_id)
                 ->visual_data());
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, MoveTabsToExistingWindow) {
  // Create another window, and add tabs.
  BrowserWindowInterface* second_window =
      ui_test_utils::OpenNewEmptyWindowAndWaitUntilActivated(
          browser()->GetProfile());
  AddTabs(browser(), 2);
  AddTabs(second_window, 1);
  ASSERT_EQ(3, browser()->tab_strip_model()->count());
  ASSERT_EQ(2, second_window->tab_strip_model()->count());

  // Single tab move to an existing window.
  chrome::MoveTabsToExistingWindow(browser(), second_window, {0});
  ASSERT_EQ(2, browser()->tab_strip_model()->count());
  ASSERT_EQ(3, second_window->tab_strip_model()->count());

  // Multiple tab move to an existing window.
  chrome::MoveTabsToExistingWindow(second_window, browser(), {0, 2});
  ASSERT_EQ(4, browser()->tab_strip_model()->count());
  ASSERT_EQ(1, second_window->tab_strip_model()->count());
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest,
                       MoveTabsToExistingWindow_ActiveTabMoved) {
  // Source browser: 0(NTP),1,2(active),3
  AddTabs(browser(), 3);
  browser()->tab_strip_model()->ActivateTabAt(2);
  content::WebContents* src_active_tab =
      browser()->tab_strip_model()->GetWebContentsAt(2);
  ASSERT_EQ(4, browser()->tab_strip_model()->count());

  // Target browser: 0(active)
  BrowserWindowInterface* target_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  AddTabs(target_browser, 1);
  ASSERT_EQ(1, target_browser->tab_strip_model()->count());

  // Move tabs: includes active tab.
  chrome::MoveTabsToExistingWindow(browser(), target_browser, {1, 2, 3});

  // Verify tab counts after move.
  EXPECT_EQ(1, browser()->tab_strip_model()->count());
  EXPECT_EQ(4, target_browser->tab_strip_model()->count());

  // Verify active tab in target matches the original active tab.
  // 0,1,2(active),3
  EXPECT_EQ(2, target_browser->tab_strip_model()->active_index());
  EXPECT_EQ(src_active_tab,
            target_browser->tab_strip_model()->GetActiveWebContents());
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest,
                       MoveTabsToExistingWindow_ActiveTabNotMoved) {
  // Source browser: 0(NTP,active),1,2,3
  AddTabs(browser(), 3);
  browser()->tab_strip_model()->ActivateTabAt(0);
  ASSERT_EQ(4, browser()->tab_strip_model()->count());

  // Target browser: 0(active)
  BrowserWindowInterface* target_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  AddTabs(target_browser, 1);
  ASSERT_EQ(1, target_browser->tab_strip_model()->count());

  // Move tabs: does NOT include active tab.
  content::WebContents* first_moved_tab =
      browser()->tab_strip_model()->GetWebContentsAt(1);
  chrome::MoveTabsToExistingWindow(browser(), target_browser, {1, 2, 3});

  // Verify tab counts after move.
  EXPECT_EQ(1, browser()->tab_strip_model()->count());
  EXPECT_EQ(4, target_browser->tab_strip_model()->count());

  // Fallback to the first moved tab.
  // 0,1(active),2,3
  EXPECT_EQ(1, target_browser->tab_strip_model()->active_index());
  EXPECT_EQ(first_moved_tab,
            target_browser->tab_strip_model()->GetActiveWebContents());
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest,
                       MoveTabsToExistingWindow_WithGroup) {
  // Source browser: three tabs with first two in a group
  AddTabs(2);
  std::vector<int> indices = {1, 2};
  tab_groups::TabGroupId group_id =
      browser()->tab_strip_model()->AddToNewGroup(indices);
  browser()->tab_strip_model()->ChangeTabGroupVisuals(
      group_id, tab_groups::TabGroupVisualData(
                    u"Test Group", tab_groups::TabGroupColorId::kGrey));

  // Target browser: 0(active)
  BrowserWindowInterface* target_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  AddTabs(target_browser, 1);
  ASSERT_EQ(1, target_browser->tab_strip_model()->count());

  // Move both tabs in the group to a new window.
  chrome::MoveTabsToExistingWindow(browser(), target_browser, indices);

  // Original browser has one tab and no group.
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_FALSE(
      browser()->GetTabStripModel()->group_model()->ContainsTabGroup(group_id));

  // New browser has three tabs with the tab group.
  ASSERT_EQ(3, target_browser->GetTabStripModel()->count());
  CheckBrowserContainsTabGroupWithSize(target_browser, group_id, 2u);
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest,
                       MoveTabsToExistingWindow_WithSplitView) {
  // Source browser: three tabs with last two in a group
  AddTabs(2);
  browser()->tab_strip_model()->ActivateTabAt(2);
  const split_tabs::SplitTabId split_id =
      browser()->tab_strip_model()->AddToNewSplit(
          {1},
          split_tabs::SplitTabVisualData(
              split_tabs::SplitTabLayout::kSideBySide, 1.0f),
          split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Target browser: 0(active)
  BrowserWindowInterface* target_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  AddTabs(target_browser, 1);
  ASSERT_EQ(1, target_browser->tab_strip_model()->count());

  // Move both tabs in the split to a new window.
  chrome::MoveTabsToExistingWindow(browser(), target_browser, {1, 2});

  // Original browser has one tab and no split view.
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_FALSE(browser()->GetTabStripModel()->ContainsSplit(split_id));

  // New browser has three tabs with the split view.
  ASSERT_EQ(3, target_browser->GetTabStripModel()->count());
  EXPECT_TRUE(target_browser->GetTabStripModel()->ContainsSplit(split_id));
}

// Tests IDC_MOVE_TAB_TO_NEW_WINDOW. This is a browser test and not a unit test
// since it needs to create a new browser window, which doesn't work with a
// TestingProfile.
IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, MoveActiveTabToNewWindow) {
  GURL url1("chrome://version");
  GURL url2("chrome://about");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));

  // Should be disabled with 1 tab.
  EXPECT_FALSE(chrome::IsCommandEnabled(browser(), IDC_MOVE_TAB_TO_NEW_WINDOW));
  ASSERT_TRUE(AddTabAtIndex(1, url2, ui::PAGE_TRANSITION_LINK));
  // Two tabs is enough for it to be meaningful to pop one out.
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_MOVE_TAB_TO_NEW_WINDOW));

  // Pre-command, assert that we have one browser, with two tabs, with the
  // url2 tab active.
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);
  EXPECT_EQ(browser()->tab_strip_model()->count(), 2);
  EXPECT_EQ(browser()->tab_strip_model()->GetActiveWebContents()->GetURL(),
            url2);

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::ExecuteCommand(browser(), IDC_MOVE_TAB_TO_NEW_WINDOW);
  BrowserWindowInterface* const active_browser =
      browser_created_observer.Wait();
  ui_test_utils::WaitUntilBrowserBecomeActive(active_browser);

  // Now we should have: two browsers, each with one tab (url1 in browser(),
  // and url2 in the new one).
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 2u);
  EXPECT_NE(active_browser, browser());
  EXPECT_EQ(browser()->GetTabStripModel()->count(), 1);
  EXPECT_EQ(active_browser->GetTabStripModel()->count(), 1);
  EXPECT_EQ(browser()->GetTabStripModel()->GetActiveWebContents()->GetURL(),
            url1);
  EXPECT_EQ(
      active_browser->GetTabStripModel()->GetActiveWebContents()->GetURL(),
      url2);
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest,
                       MoveActiveTabToNewWindowMultipleSelection) {
  GURL url1("chrome://version");
  GURL url2("chrome://about");
  GURL url3("chrome://terms");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));
  ASSERT_TRUE(AddTabAtIndex(1, url2, ui::PAGE_TRANSITION_LINK));
  ASSERT_TRUE(AddTabAtIndex(2, url3, ui::PAGE_TRANSITION_LINK));
  // Select the first tab.
  browser()->tab_strip_model()->SelectTabAt(0);
  // First and third (since it's active) should be selected
  EXPECT_TRUE(browser()->tab_strip_model()->IsTabSelected(0));
  EXPECT_FALSE(browser()->tab_strip_model()->IsTabSelected(1));
  EXPECT_TRUE(browser()->tab_strip_model()->IsTabSelected(2));

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::ExecuteCommand(browser(), IDC_MOVE_TAB_TO_NEW_WINDOW);
  BrowserWindowInterface* const active_browser =
      browser_created_observer.Wait();
  ui_test_utils::WaitUntilBrowserBecomeActive(active_browser);

  // Now we should have two browsers:
  // The original, now with only a single tab: url2
  // The new one with the two tabs we moved: url1 and url3. This one should
  // be active.
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 2u);
  EXPECT_NE(active_browser, browser());
  ASSERT_EQ(browser()->GetTabStripModel()->count(), 1);
  ASSERT_EQ(active_browser->GetTabStripModel()->count(), 2);
  EXPECT_EQ(browser()->GetTabStripModel()->GetActiveWebContents()->GetURL(),
            url2);
  EXPECT_EQ(active_browser->GetTabStripModel()->GetWebContentsAt(0)->GetURL(),
            url1);
  EXPECT_EQ(active_browser->GetTabStripModel()->GetWebContentsAt(1)->GetURL(),
            url3);
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest,
                       ConvertPopupToTabbedBrowserShutdownRace) {
  // Confirm we do not incorrectly start shutdown when converting a popup into a
  // tab, in the case where the popup is the only active Browser object
  BrowserWindowInterface* popup_browser =
      CreateBrowserWindow(BrowserWindowCreateParams(
          BrowserWindowInterface::TYPE_POPUP, browser()->GetProfile(),
          /*from_user_gesture=*/true));
  chrome::AddTabAt(popup_browser, GURL(url::kAboutBlankURL), -1, true);
  popup_browser->tab_strip_model()->SelectTabAt(0);
  browser()->tab_strip_model()->CloseAllTabs();
  ConvertPopupToTabbedBrowser(popup_browser);
  EXPECT_EQ(false, browser_shutdown::HasShutdownStarted());
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, AddingToReadingListOpensToast) {
  GURL main_url(https_server_.GetURL("a.test", "/iframe.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url));
  chrome::ExecuteCommand(browser(), IDC_READING_LIST_MENU_ADD_TAB);
  EXPECT_TRUE(ToastController::From(browser())->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest,
                       AddingToReadingListWithSidePanelShowsNoToast) {
  GURL main_url(https_server_.GetURL("a.test", "/iframe.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url));
  auto* const side_panel_ui = SidePanelUI::From(browser());
  side_panel_ui->Show(SidePanelEntryId::kReadingList);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadingList));
  }));
  chrome::ExecuteCommand(browser(), IDC_READING_LIST_MENU_ADD_TAB);
  EXPECT_FALSE(ToastController::From(browser())->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, CopyingUrlOpensToast) {
  GURL main_url(https_server_.GetURL("a.test", "/iframe.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url));
  chrome::ExecuteCommand(browser(), IDC_COPY_URL);
  EXPECT_TRUE(ToastController::From(browser())->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest,
                       CloseTabShowsToastWhenAllSelectedTabsArePinned) {
  // Add 2 tabs so we have 3 tabs total (indices 0, 1, 2).
  AddTabs(2);
  ASSERT_EQ(3, browser()->tab_strip_model()->count());

  // Pin the first two tabs.
  browser()->tab_strip_model()->SetTabPinned(0, true);
  browser()->tab_strip_model()->SetTabPinned(1, true);
  EXPECT_TRUE(browser()->tab_strip_model()->GetTabAtIndex(0)->IsPinned());
  EXPECT_TRUE(browser()->tab_strip_model()->GetTabAtIndex(1)->IsPinned());

  // Select both tab 0 (pinned) and tab 1 (pinned).
  browser()->tab_strip_model()->ActivateTabAt(0);
  browser()->tab_strip_model()->AddSelectionFromAnchorTo(1);
  EXPECT_TRUE(browser()->tab_strip_model()->IsTabSelected(0));
  EXPECT_TRUE(browser()->tab_strip_model()->IsTabSelected(1));
  EXPECT_FALSE(browser()->tab_strip_model()->IsTabSelected(2));

  ToastController* const toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  // Attempting to close selected tabs when ALL are pinned triggers the toast
  // rather than immediately closing the tabs.
  chrome::CloseTab(browser());
  EXPECT_EQ(ToastId::kClosePinnedTab, toast_controller->GetCurrentToastId());
  EXPECT_EQ(3, browser()->tab_strip_model()->count());

  // Invoking CloseTab a second time while the toast is active closes the
  // selected tabs.
  chrome::CloseTab(browser());
  EXPECT_EQ(1, browser()->tab_strip_model()->count());
}

IN_PROC_BROWSER_TEST_F(
    BrowserCommandsTest,
    CloseTabDoesNotShowToastWhenNotAllSelectedTabsArePinned) {
  // Add 2 tabs so we have 3 tabs total (indices 0, 1, 2).
  AddTabs(2);
  ASSERT_EQ(3, browser()->tab_strip_model()->count());

  // Pin the first tab (index 0) only.
  browser()->tab_strip_model()->SetTabPinned(0, true);
  EXPECT_TRUE(browser()->tab_strip_model()->GetTabAtIndex(0)->IsPinned());

  // Select tab 0 (pinned) and tab 1 (unpinned).
  browser()->tab_strip_model()->ActivateTabAt(0);
  browser()->tab_strip_model()->AddSelectionFromAnchorTo(1);
  EXPECT_TRUE(browser()->tab_strip_model()->IsTabSelected(0));
  EXPECT_TRUE(browser()->tab_strip_model()->IsTabSelected(1));
  EXPECT_FALSE(browser()->tab_strip_model()->IsTabSelected(2));

  ToastController* const toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  // Attempting to close selected tabs when NOT ALL selected tabs are pinned
  // closes them immediately without showing the toast.
  chrome::CloseTab(browser());
  EXPECT_NE(ToastId::kClosePinnedTab, toast_controller->GetCurrentToastId());
  EXPECT_EQ(1, browser()->tab_strip_model()->count());
}

#if BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, NewTabFromClipboardURL) {
  content::BrowserTestClipboardScope clipboard_scope;
  if (!ui::Clipboard::IsMiddleClickPasteEnabled() ||
      !ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    return;
  }

  TabStripModel* const tab_strip_model = browser()->tab_strip_model();
  const int initial_tab_count = tab_strip_model->count();
  const GURL safe_url = https_server_.GetURL("a.test", "/title1.html");
  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kSelection);
    writer.WriteText(base::UTF8ToUTF16(safe_url.spec()));
  }

  ui_test_utils::TabAddedWaiter tab_waiter(browser());
  content::TestNavigationObserver observer(safe_url);
  observer.StartWatchingNewWebContents();

  chrome::NewTabFromClipboardURL(browser());
  tab_waiter.Wait();
  observer.Wait();

  EXPECT_EQ(initial_tab_count + 1, tab_strip_model->count());
  EXPECT_EQ(safe_url,
            tab_strip_model->GetActiveWebContents()->GetLastCommittedURL());
}

struct BlockedClipboardUrlTestCase {
  std::string_view test_name;
  std::u16string_view clipboard_text;
};

class BrowserCommandsBlockedClipboardUrlTest
    : public BrowserCommandsTest,
      public testing::WithParamInterface<BlockedClipboardUrlTestCase> {};

// Tests that non-HTTP(S) schemes (including web-safe schemes such as
// filesystem:, blob:, data:, chrome-extension:, and ws:) are not allowed when
// opening new tabs from a clipboard URL.
IN_PROC_BROWSER_TEST_P(BrowserCommandsBlockedClipboardUrlTest,
                       NewTabFromClipboardURLBlocksUnsafeScheme) {
  content::BrowserTestClipboardScope clipboard_scope;
  if (!ui::Clipboard::IsMiddleClickPasteEnabled() ||
      !ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    return;
  }

  TabStripModel* const tab_strip_model = browser()->tab_strip_model();
  const int initial_tab_count = tab_strip_model->count();
  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kSelection);
    writer.WriteText(GetParam().clipboard_text);
  }

  chrome::NewTabFromClipboardURL(browser());
  EXPECT_EQ(initial_tab_count, tab_strip_model->count());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    BrowserCommandsBlockedClipboardUrlTest,
    testing::Values(
        BlockedClipboardUrlTestCase{"File", u"file:///etc/passwd"},
        BlockedClipboardUrlTestCase{"ChromeUI", u"chrome://version"},
        BlockedClipboardUrlTestCase{"ChromeUntrusted",
                                    u"chrome-untrusted://terminal"},
        BlockedClipboardUrlTestCase{
            "ChromeExtension",
            u"chrome-extension://aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/"
            u"manifest.json"},
        BlockedClipboardUrlTestCase{
            "ChromeSearch", u"chrome-search://local-ntp/local-ntp.html"},
        BlockedClipboardUrlTestCase{
            "Filesystem", u"filesystem:https://a.test/temporary/test.html"},
        BlockedClipboardUrlTestCase{
            "Blob",
            u"blob:https://a.test/550e8400-e29b-41d4-a716-446655440000"},
        BlockedClipboardUrlTestCase{"Data", u"data:text/html,<h1>hi</h1>"},
        BlockedClipboardUrlTestCase{
            "JavascriptFilesystem",
            u"javascript:filesystem:https://a.test/temporary/test.html"},
        BlockedClipboardUrlTestCase{"JavascriptEmpty", u"javascript:"},
        BlockedClipboardUrlTestCase{"AboutBlank", u"about:blank"},
        BlockedClipboardUrlTestCase{"ViewSource",
                                    u"view-source:https://a.test/title1.html"},
        BlockedClipboardUrlTestCase{"Ws", u"ws://a.test/socket"},
        BlockedClipboardUrlTestCase{"Wss", u"wss://a.test/socket"},
        BlockedClipboardUrlTestCase{
            "DevTools", u"devtools://devtools/bundled/inspector.html"},
        BlockedClipboardUrlTestCase{"Whitespace", u"   "}),
    [](const testing::TestParamInfo<BlockedClipboardUrlTestCase>& info) {
      return std::string(info.param.test_name);
    });
#endif

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest, NewIncognitoWindowMetrics) {
  base::UserActionTester action_tester;
  chrome::NewIncognitoWindow(browser()->GetProfile());

  EXPECT_EQ(1, action_tester.GetActionCount("NewIncognitoWindow"));
  EXPECT_EQ(1, action_tester.GetActionCount("NewIncognitoWindow2"));
  EXPECT_EQ(0, action_tester.GetActionCount("NewIsolatedWindow"));
  EXPECT_EQ(0, action_tester.GetActionCount("NewGuestWindow"));
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsTest,
                       CommerceUiTabHelperDisabledInIncognito) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito_browser->GetProfile()->IsIncognitoProfile());

  tabs::TabInterface* incognito_tab =
      incognito_browser->GetTabStripModel()->GetActiveTab();
  ASSERT_NE(incognito_tab, nullptr);
  EXPECT_EQ(commerce::CommerceUiTabHelper::From(incognito_tab), nullptr);
}

class NonGroupFocusMoveToWindowTest : public BrowserCommandsTest {
 public:
  NonGroupFocusMoveToWindowTest() {
    focus_feature_list_.InitWithFeatures(
        {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});
  }

 private:
  base::test::ScopedFeatureList focus_feature_list_;
};

// Selecting every tab of a group normally moves the group itself to the new
// window. That must not happen for an ephemeral group, or the destination
// window ends up showing a tab group the user never created.
IN_PROC_BROWSER_TEST_F(NonGroupFocusMoveToWindowTest,
                       MoveAllTabsOfEphemeralGroupToNewWindow) {
  AddTabs(1);
  TabStripModel* const model = browser()->GetTabStripModel();

  // Focus tab 1 on its own, which wraps it in an ephemeral group.
  model->ExecuteContextMenuCommand(model->GetTabAtIndex(1),
                                   TabStripModel::CommandToggleFocusGroup);
  const std::optional<tab_groups::TabGroupId> ephemeral_group =
      model->GetFocusedGroup();
  ASSERT_TRUE(ephemeral_group.has_value());
  ASSERT_TRUE(model->IsEphemeralTabGroup(ephemeral_group.value()));

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::MoveTabsToNewWindow(browser(), {1});
  BrowserWindowInterface* const second_browser =
      browser_created_observer.Wait();

  // The tab arrives on its own, not wrapped in the ephemeral group.
  TabStripModel* const second_model = second_browser->GetTabStripModel();
  ASSERT_EQ(1, second_model->count());
  EXPECT_EQ(std::nullopt, second_model->GetTabAtIndex(0)->GetGroup());
  EXPECT_TRUE(second_model->group_model()->ListTabGroups().empty());

  // The source window has left focus mode with no leftover group.
  EXPECT_EQ(model->GetFocusedGroup(), std::nullopt);
  EXPECT_FALSE(model->group_model()->ContainsTabGroup(ephemeral_group.value()));
}

class FocusModeMoveToWindowTest : public BrowserCommandsTest {
 public:
  FocusModeMoveToWindowTest() {
    focus_feature_list_.InitAndEnableFeature(features::kTabGroupsFocusing);
  }

 private:
  base::test::ScopedFeatureList focus_feature_list_;
};

// Tabs moved into a group that is focused in the target window join the group
// directly, so the target window stays in focus mode.
IN_PROC_BROWSER_TEST_F(FocusModeMoveToWindowTest,
                       MoveTabsToExistingWindow_IntoFocusedGroup) {
  // Target browser: a focused group with one tab, then an ungrouped tab.
  BrowserWindowInterface* const target_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  ASSERT_TRUE(target_browser);
  AddTabs(target_browser, 2);
  TabStripModel* const target_model = target_browser->GetTabStripModel();
  ASSERT_EQ(2, target_model->count());
  const tab_groups::TabGroupId group = target_model->AddToNewGroup({0});
  target_model->EnterFocusMode(group);
  ASSERT_EQ(std::make_optional(group), target_model->GetFocusedGroup());

  // Source browser: a tab, a split of two tabs, and a tab that stays behind.
  AddTabs(3);
  TabStripModel* const source_model = browser()->GetTabStripModel();
  ASSERT_EQ(4, source_model->count());
  source_model->ActivateTabAt(1);
  source_model->AddToNewSplit(
      {2},
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide,
                                     1.0f),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabs::TabInterface* const tab = source_model->GetTabAtIndex(0);
  tabs::TabInterface* const split_start = source_model->GetTabAtIndex(1);
  tabs::TabInterface* const split_end = source_model->GetTabAtIndex(2);

  chrome::MoveTabsToExistingWindow(browser(), target_browser, {0, 1, 2}, group);

  // The moved tabs are at the end of the group, in their original order.
  ASSERT_EQ(1, source_model->count());
  ASSERT_EQ(5, target_model->count());
  EXPECT_EQ(1, target_model->GetIndexOfTab(tab));
  EXPECT_EQ(2, target_model->GetIndexOfTab(split_start));
  EXPECT_EQ(3, target_model->GetIndexOfTab(split_end));
  CheckBrowserContainsTabGroupWithSize(target_browser, group, 4u);
  EXPECT_EQ(std::make_optional(group), tab->GetGroup());
  EXPECT_EQ(std::make_optional(group), split_start->GetGroup());
  EXPECT_EQ(std::make_optional(group), split_end->GetGroup());
  EXPECT_TRUE(split_start->IsSplit());
  EXPECT_EQ(split_start->GetSplit(), split_end->GetSplit());

  // The target window is still focused on the group.
  EXPECT_EQ(std::make_optional(group), target_model->GetFocusedGroup());
  EXPECT_TRUE(target_model->selection_model().Valid());
}

// Moving a whole group followed by an ungrouped tab appends the group as its
// own group (ending focus mode) and appends the trailing tab ungrouped after
// it to preserve order.
IN_PROC_BROWSER_TEST_F(
    FocusModeMoveToWindowTest,
    MoveTabsToExistingWindow_WholeGroupAndTrailingTabExitsFocusMode) {
  BrowserWindowInterface* const target_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  ASSERT_TRUE(target_browser);
  AddTabs(target_browser, 2);
  TabStripModel* const target_model = target_browser->GetTabStripModel();
  ASSERT_EQ(2, target_model->count());
  const tab_groups::TabGroupId focused_group = target_model->AddToNewGroup({0});
  target_model->EnterFocusMode(focused_group);
  ASSERT_EQ(std::make_optional(focused_group), target_model->GetFocusedGroup());

  // Source browser: a 1-tab group, a trailing ungrouped tab, and a tab that
  // stays behind.
  AddTabs(2);
  TabStripModel* const source_model = browser()->GetTabStripModel();
  ASSERT_EQ(3, source_model->count());
  const tab_groups::TabGroupId source_group = source_model->AddToNewGroup({0});
  tabs::TabInterface* const grouped_tab = source_model->GetTabAtIndex(0);
  tabs::TabInterface* const trailing_tab = source_model->GetTabAtIndex(1);

  chrome::MoveTabsToExistingWindow(browser(), target_browser, {0, 1},
                                   focused_group);

  ASSERT_EQ(1, source_model->count());
  ASSERT_EQ(4, target_model->count());
  CheckBrowserContainsTabGroupWithSize(target_browser, focused_group, 1u);
  CheckBrowserContainsTabGroupWithSize(target_browser, source_group, 1u);
  EXPECT_EQ(2, target_model->GetIndexOfTab(grouped_tab));
  EXPECT_EQ(std::make_optional(source_group), grouped_tab->GetGroup());
  EXPECT_EQ(3, target_model->GetIndexOfTab(trailing_tab));
  EXPECT_EQ(std::nullopt, trailing_tab->GetGroup());
  EXPECT_EQ(std::nullopt, target_model->GetFocusedGroup());
  EXPECT_TRUE(target_model->selection_model().Valid());
}

// Moving an active split into a non-focused group in a focused target window
// adds the tabs to that group, exits focus mode, and keeps selection valid.
IN_PROC_BROWSER_TEST_F(
    FocusModeMoveToWindowTest,
    MoveTabsToExistingWindow_IntoNonFocusedGroupExitsFocusMode) {
  BrowserWindowInterface* const target_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  ASSERT_TRUE(target_browser);
  AddTabs(target_browser, 2);
  TabStripModel* const target_model = target_browser->GetTabStripModel();
  ASSERT_EQ(2, target_model->count());
  const tab_groups::TabGroupId focused_group = target_model->AddToNewGroup({0});
  const tab_groups::TabGroupId other_group = target_model->AddToNewGroup({1});
  target_model->EnterFocusMode(focused_group);
  ASSERT_EQ(std::make_optional(focused_group), target_model->GetFocusedGroup());

  // Source browser: an inactive tab, an active split of two tabs (so
  // InsertDetachedSplitTabAt is the active insertion), and a tab that stays.
  AddTabs(3);
  TabStripModel* const source_model = browser()->GetTabStripModel();
  ASSERT_EQ(4, source_model->count());
  source_model->ActivateTabAt(1);
  source_model->AddToNewSplit(
      {2},
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide,
                                     1.0f),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabs::TabInterface* const tab = source_model->GetTabAtIndex(0);
  tabs::TabInterface* const split_start = source_model->GetTabAtIndex(1);
  tabs::TabInterface* const split_end = source_model->GetTabAtIndex(2);

  chrome::MoveTabsToExistingWindow(browser(), target_browser, {0, 1, 2},
                                   other_group);

  ASSERT_EQ(1, source_model->count());
  ASSERT_EQ(5, target_model->count());
  CheckBrowserContainsTabGroupWithSize(target_browser, focused_group, 1u);
  CheckBrowserContainsTabGroupWithSize(target_browser, other_group, 4u);
  EXPECT_EQ(2, target_model->GetIndexOfTab(tab));
  EXPECT_EQ(3, target_model->GetIndexOfTab(split_start));
  EXPECT_EQ(4, target_model->GetIndexOfTab(split_end));
  EXPECT_EQ(std::make_optional(other_group), tab->GetGroup());
  EXPECT_EQ(std::make_optional(other_group), split_start->GetGroup());
  EXPECT_EQ(std::make_optional(other_group), split_end->GetGroup());
  EXPECT_TRUE(split_start->IsSplit());
  EXPECT_EQ(split_start->GetSplit(), split_end->GetSplit());
  EXPECT_EQ(std::nullopt, target_model->GetFocusedGroup());
  EXPECT_TRUE(target_model->selection_model().Valid());
}

// Pinned tabs and pinned splits moved into a focused group are unpinned when
// inserted into the group and keep the target window in focus mode.
IN_PROC_BROWSER_TEST_F(FocusModeMoveToWindowTest,
                       MoveTabsToExistingWindow_PinnedTabsIntoFocusedGroup) {
  BrowserWindowInterface* const target_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  ASSERT_TRUE(target_browser);
  AddTabs(target_browser, 2);
  TabStripModel* const target_model = target_browser->GetTabStripModel();
  ASSERT_EQ(2, target_model->count());
  const tab_groups::TabGroupId group = target_model->AddToNewGroup({0});
  target_model->EnterFocusMode(group);
  ASSERT_EQ(std::make_optional(group), target_model->GetFocusedGroup());

  // Source browser: a pinned tab, a pinned split of two tabs, and an unpinned
  // tab that stays behind.
  AddTabs(3);
  TabStripModel* const source_model = browser()->GetTabStripModel();
  ASSERT_EQ(4, source_model->count());
  source_model->SetTabPinned(0, true);
  source_model->SetTabPinned(1, true);
  source_model->SetTabPinned(2, true);
  source_model->ActivateTabAt(1);
  source_model->AddToNewSplit(
      {2},
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide,
                                     1.0f),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  tabs::TabInterface* const pinned_tab = source_model->GetTabAtIndex(0);
  tabs::TabInterface* const split_start = source_model->GetTabAtIndex(1);
  tabs::TabInterface* const split_end = source_model->GetTabAtIndex(2);
  ASSERT_TRUE(pinned_tab->IsPinned());
  ASSERT_TRUE(split_start->IsPinned());
  ASSERT_TRUE(split_end->IsPinned());

  chrome::MoveTabsToExistingWindow(browser(), target_browser, {0, 1, 2}, group);

  ASSERT_EQ(1, source_model->count());
  ASSERT_EQ(5, target_model->count());
  CheckBrowserContainsTabGroupWithSize(target_browser, group, 4u);
  EXPECT_EQ(1, target_model->GetIndexOfTab(pinned_tab));
  EXPECT_EQ(2, target_model->GetIndexOfTab(split_start));
  EXPECT_EQ(3, target_model->GetIndexOfTab(split_end));
  EXPECT_FALSE(pinned_tab->IsPinned());
  EXPECT_FALSE(split_start->IsPinned());
  EXPECT_FALSE(split_end->IsPinned());
  EXPECT_EQ(std::make_optional(group), pinned_tab->GetGroup());
  EXPECT_EQ(std::make_optional(group), split_start->GetGroup());
  EXPECT_EQ(std::make_optional(group), split_end->GetGroup());
  EXPECT_TRUE(split_start->IsSplit());
  EXPECT_EQ(split_start->GetSplit(), split_end->GetSplit());
  EXPECT_EQ(std::make_optional(group), target_model->GetFocusedGroup());
  EXPECT_TRUE(target_model->selection_model().Valid());
}

// Moving an inactive split into a non-focused group in a focused target window
// activates the moved split, exits focus mode, and keeps selection valid.
IN_PROC_BROWSER_TEST_F(
    FocusModeMoveToWindowTest,
    MoveTabsToExistingWindow_InactiveSplitIntoNonFocusedGroupExitsFocusMode) {
  BrowserWindowInterface* const target_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  ASSERT_TRUE(target_browser);
  AddTabs(target_browser, 2);
  TabStripModel* const target_model = target_browser->GetTabStripModel();
  ASSERT_EQ(2, target_model->count());
  const tab_groups::TabGroupId focused_group = target_model->AddToNewGroup({0});
  const tab_groups::TabGroupId other_group = target_model->AddToNewGroup({1});
  target_model->EnterFocusMode(focused_group);
  ASSERT_EQ(std::make_optional(focused_group), target_model->GetFocusedGroup());

  // Source browser: an inactive split at {0, 1} and an active tab at 2.
  AddTabs(2);
  TabStripModel* const source_model = browser()->GetTabStripModel();
  ASSERT_EQ(3, source_model->count());
  source_model->ActivateTabAt(0);
  source_model->AddToNewSplit(
      {1},
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide,
                                     1.0f),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  source_model->ActivateTabAt(2);
  tabs::TabInterface* const split_start = source_model->GetTabAtIndex(0);
  tabs::TabInterface* const split_end = source_model->GetTabAtIndex(1);

  chrome::MoveTabsToExistingWindow(browser(), target_browser, {0, 1},
                                   other_group);

  ASSERT_EQ(1, source_model->count());
  ASSERT_EQ(4, target_model->count());
  CheckBrowserContainsTabGroupWithSize(target_browser, focused_group, 1u);
  CheckBrowserContainsTabGroupWithSize(target_browser, other_group, 3u);
  EXPECT_EQ(std::make_optional(other_group), split_start->GetGroup());
  EXPECT_EQ(std::make_optional(other_group), split_end->GetGroup());
  EXPECT_TRUE(split_start->IsSplit());
  EXPECT_EQ(split_start->GetSplit(), split_end->GetSplit());
  EXPECT_EQ(split_start, target_model->GetActiveTab());
  EXPECT_EQ(std::nullopt, target_model->GetFocusedGroup());
  EXPECT_TRUE(target_model->selection_model().Valid());
}

class BrowserCommandsIsolatedModeTest : public InProcessBrowserTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

IN_PROC_BROWSER_TEST_F(BrowserCommandsIsolatedModeTest,
                       NewIsolatedWindowMetrics) {
  base::UserActionTester action_tester;
  chrome::NewIncognitoWindow(browser()->GetProfile());

  EXPECT_EQ(1, action_tester.GetActionCount("NewIncognitoWindow"));
  EXPECT_EQ(1, action_tester.GetActionCount("NewIsolatedWindow"));
  EXPECT_EQ(0, action_tester.GetActionCount("NewIncognitoWindow2"));
  EXPECT_EQ(0, action_tester.GetActionCount("NewGuestWindow"));
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsIsolatedModeTest,
                       NewEmptyWindowAllowedWhenIncognitoDisabled) {
  IncognitoModePrefs::SetAvailability(
      browser()->GetProfile()->GetPrefs(),
      policy::IncognitoModeAvailability::kDisabled);

  base::UserActionTester action_tester;
  chrome::NewIncognitoWindow(browser()->GetProfile());

  EXPECT_EQ(1, action_tester.GetActionCount("NewIncognitoWindow"));
  EXPECT_EQ(1, action_tester.GetActionCount("NewIsolatedWindow"));
  EXPECT_EQ(0, action_tester.GetActionCount("NewIncognitoWindow2"));
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsIsolatedModeTest,
                       CommerceUiTabHelperDisabledInIsolatedMode) {
  tabs::TabInterface* regular_tab =
      browser()->tab_strip_model()->GetActiveTab();
  ASSERT_NE(regular_tab, nullptr);
  EXPECT_NE(commerce::CommerceUiTabHelper::From(regular_tab), nullptr);

  BrowserWindowInterface* isolated_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(
      isolated_browser->GetProfile()->IsEnterpriseIsolatedModeProfile());

  tabs::TabInterface* isolated_tab =
      isolated_browser->GetTabStripModel()->GetActiveTab();
  ASSERT_NE(isolated_tab, nullptr);
  EXPECT_EQ(commerce::CommerceUiTabHelper::From(isolated_tab), nullptr);
}

IN_PROC_BROWSER_TEST_F(BrowserCommandsIsolatedModeTest,
                       NewSplitTab_URLFallback) {
  BrowserWindowInterface* isolated_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(isolated_browser);
  EXPECT_TRUE(
      isolated_browser->GetProfile()->IsEnterpriseIsolatedModeProfile());

  AddBlankTabAndShow(isolated_browser);
  EXPECT_EQ(2, isolated_browser->GetTabStripModel()->count());
  NewSplitTab(isolated_browser, split_tabs::SplitTabLayout::kSideBySide,
              split_tabs::SplitTabCreatedSource::kToolbarButton);
  EXPECT_EQ(ChromeUINewTabURLAsGURL(), isolated_browser->GetTabStripModel()
                                           ->GetActiveWebContents()
                                           ->GetVisibleURL());
}

class OpenCurrentURLExtraHeadersTest : public InProcessBrowserTest {
 public:
  OpenCurrentURLExtraHeadersTest()
      : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {}

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.RegisterRequestHandler(
        base::BindRepeating(&OpenCurrentURLExtraHeadersTest::HandleRequest,
                            base::Unretained(this)));
    ASSERT_TRUE(https_server_.Start());
  }

  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    int hit_count = 0;
    {
      base::AutoLock lock(lock_);
      hit_count = ++request_counts_[request.relative_url];
      auto it = request.headers.find("X-Test-Header");
      last_test_header_[request.relative_url] =
          it != request.headers.end() ? std::make_optional(it->second)
                                      : std::nullopt;
    }

    if (request.relative_url == "/redirect-same-origin") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader("Location", "/dest");
      return response;
    }

    if (request.relative_url == "/redirect-cross-origin") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader("Location",
                                https_server_.GetURL("b.test", "/dest").spec());
      return response;
    }

    if (request.relative_url == "/reload-redirect-cross-origin" &&
        hit_count >= 2) {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader("Location",
                                https_server_.GetURL("b.test", "/dest").spec());
      return response;
    }

    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->AddCustomHeader("Cache-Control", "no-store");
    return response;
  }

  void OpenFromLocationBar(const GURL& url) {
    static constexpr std::string_view kExtraHeaders =
        "X-Test-Header: secret\r\n";
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    content::TestNavigationObserver observer(web_contents);
    BrowserWindow::FromBrowser(browser())
        ->GetLocationBar()
        ->set_navigation_params(LocationBar::NavigationParams{
            .destination_url = url,
            .disposition = ui::mojom::WindowOpenDisposition::kCurrentTab,
            .transition =
                ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                          ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
            .match_selection_timestamp = base::TimeTicks::Now(),
            .url_typed_without_scheme = false,
            .url_typed_with_http_scheme = false,
            .extra_headers = kExtraHeaders,
        });
    chrome::OpenCurrentURL(browser());
    observer.Wait();
  }

  int GetHitCount(const std::string& path) {
    base::AutoLock lock(lock_);
    return request_counts_[path];
  }

  std::optional<std::string> GetLastTestHeader(const std::string& path) {
    base::AutoLock lock(lock_);
    auto it = last_test_header_.find(path);
    return it != last_test_header_.end() ? it->second : std::nullopt;
  }

 protected:
  base::Lock lock_;
  std::map<std::string, int> request_counts_ GUARDED_BY(lock_);
  std::map<std::string, std::optional<std::string>> last_test_header_
      GUARDED_BY(lock_);
  net::test_server::EmbeddedTestServer https_server_;
};

IN_PROC_BROWSER_TEST_F(OpenCurrentURLExtraHeadersTest,
                       KeepsExtraHeadersOnSameOriginRedirect) {
  OpenFromLocationBar(https_server_.GetURL("a.test", "/redirect-same-origin"));

  EXPECT_EQ(browser()
                ->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetLastCommittedURL(),
            https_server_.GetURL("a.test", "/dest"));
  EXPECT_EQ(GetHitCount("/dest"), 1);
  EXPECT_EQ(GetLastTestHeader("/dest"), "secret");
}

IN_PROC_BROWSER_TEST_F(OpenCurrentURLExtraHeadersTest,
                       RemovesExtraHeadersOnCrossOriginRedirect) {
  OpenFromLocationBar(https_server_.GetURL("a.test", "/redirect-cross-origin"));

  EXPECT_EQ(browser()
                ->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetLastCommittedURL(),
            https_server_.GetURL("b.test", "/dest"));
  EXPECT_EQ(GetHitCount("/dest"), 1);
  EXPECT_EQ(GetLastTestHeader("/dest"), std::nullopt);
}

IN_PROC_BROWSER_TEST_F(OpenCurrentURLExtraHeadersTest,
                       RemovesExtraHeadersOnCrossOriginRedirectOfReload) {
  OpenFromLocationBar(
      https_server_.GetURL("a.test", "/reload-redirect-cross-origin"));

  EXPECT_EQ(GetHitCount("/reload-redirect-cross-origin"), 1);
  EXPECT_EQ(GetLastTestHeader("/reload-redirect-cross-origin"), "secret");

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::TestNavigationObserver reload_observer(web_contents);
  chrome::Reload(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
  reload_observer.Wait();

  EXPECT_EQ(web_contents->GetLastCommittedURL(),
            https_server_.GetURL("b.test", "/dest"));
  EXPECT_EQ(GetHitCount("/dest"), 1);
  EXPECT_EQ(GetLastTestHeader("/dest"), std::nullopt);
}

}  // namespace chrome
