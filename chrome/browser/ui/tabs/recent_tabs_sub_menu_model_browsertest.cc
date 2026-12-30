// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/recent_tabs_sub_menu_model.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/user_metrics_action.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/sessions/chrome_tab_restore_service_client.h"
#include "chrome/browser/sessions/exit_type_service.h"
#include "chrome/browser/sessions/session_service.h"
#include "chrome/browser/sessions/session_service_factory.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder_test_helper.h"
#include "chrome/browser/ui/tabs/remote_tabs_menu_util.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/app_menu_icon_controller.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/side_panel/side_panel_coordinator.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/menu_model_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/history/core/common/pref_names.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/content_test_helper.h"
#include "components/sessions/core/serialized_navigation_entry_test_helper.h"
#include "components/sessions/core/session_types.h"
#include "components/sessions/core/tab_restore_service_impl.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/features.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/engine/data_type_activation_response.h"
#include "components/sync/model/data_type_activation_request.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "components/sync/service/data_type_controller.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/mock_commit_queue.h"
#include "components/sync_sessions/fake_open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_sync_service_impl.h"
#include "components/sync_sessions/synced_session.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"

using ::testing::ElementsAre;

namespace {

class TestRecentTabsMenuModelDelegate : public ui::MenuModelDelegate {
 public:
  explicit TestRecentTabsMenuModelDelegate(ui::MenuModel* model)
      : model_(model) {
    model_->SetMenuModelDelegate(this);
  }

  TestRecentTabsMenuModelDelegate(const TestRecentTabsMenuModelDelegate&) =
      delete;
  TestRecentTabsMenuModelDelegate& operator=(
      const TestRecentTabsMenuModelDelegate&) = delete;

  ~TestRecentTabsMenuModelDelegate() override {
    model_->SetMenuModelDelegate(nullptr);
  }

  // ui::MenuModelDelegate implementation:

  void OnIconChanged(int index) override {}

  void OnMenuStructureChanged() override { got_changes_ = true; }

  bool got_changes() const { return got_changes_; }

 private:
  raw_ptr<ui::MenuModel> model_;
  bool got_changes_ = false;
};

struct ModelData {
  ui::MenuModel::ItemType type;
  bool enabled;
};

void VerifyModel(const ui::MenuModel& model, base::span<const ModelData> data) {
  ASSERT_EQ(data.size(), model.GetItemCount());
  for (size_t i = 0; i < data.size(); ++i) {
    SCOPED_TRACE(i);
    const ui::MenuModel::ItemType type = model.GetTypeAt(i);
    EXPECT_EQ(data[i].type, type);
    EXPECT_EQ(data[i].enabled, model.IsEnabledAt(i));
    EXPECT_EQ(type == ui::MenuModel::TYPE_TITLE, !!model.GetLabelFontListAt(i));
  }
}

void VerifyModel(const ui::MenuModel* model, base::span<const ModelData> data) {
  ASSERT_TRUE(model);
  VerifyModel(*model, std::move(data));
}

class RecentTabsSubMenuModelTest : public InProcessBrowserTest {
 public:
  RecentTabsSubMenuModelTest() {
    focus_feature_list_.InitWithFeatures(
        {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});
  }
  RecentTabsSubMenuModelTest(const RecentTabsSubMenuModelTest&) = delete;
  RecentTabsSubMenuModelTest& operator=(const RecentTabsSubMenuModelTest&) =
      delete;
  ~RecentTabsSubMenuModelTest() override = default;

  void WaitForLoadFromLastSession() { content::RunAllTasksUntilIdle(); }

  virtual void Init() {
    auto* session_sync_service =
        SessionSyncServiceFactory::GetForProfile(browser()->GetProfile());

    syncer::DataTypeActivationRequest activation_request;
    activation_request.cache_guid = "test_cache_guid";
    activation_request.error_handler = base::DoNothing();

    std::unique_ptr<syncer::DataTypeActivationResponse> activation_response;
    base::RunLoop loop;
    session_sync_service->GetControllerDelegate()->OnSyncStarting(
        activation_request,
        base::BindLambdaForTesting(
            [&](std::unique_ptr<syncer::DataTypeActivationResponse> response) {
              activation_response = std::move(response);
              loop.Quit();
            }));
    loop.Run();
    ASSERT_NE(nullptr, activation_response);
    ASSERT_NE(nullptr, activation_response->type_processor);
    sync_processor_ = std::move(activation_response->type_processor);

    EnableSync();
  }

  void EnableSync() {
    // ClientTagBasedDataTypeProcessor requires connecting before
    // other interactions with the worker happen.
    sync_processor_->ConnectSync(
        std::make_unique<testing::NiceMock<syncer::MockCommitQueue>>());
  }

  void DisableSync() { sync_processor_->DisconnectSync(); }

  static std::unique_ptr<KeyedService> GetTabRestoreService(
      os_crypt_async::OSCryptAsync* os_crypt_async,
      content::BrowserContext* browser_context) {
    return std::make_unique<sessions::TabRestoreServiceImpl>(
        base::WrapUnique(new ChromeTabRestoreServiceClient(
            Profile::FromBrowserContext(browser_context))),
        nullptr, nullptr, os_crypt_async);
  }

  void RegisterRecentTabs(RecentTabsBuilderTestHelper* helper) {
    helper->ExportToSessionSync(sync_processor_.get());
    helper->VerifyExport(
        SessionSyncServiceFactory::GetForProfile(browser()->GetProfile())
            ->GetOpenTabsUIDelegate());
  }

  void AddTabToBrowser(const GURL& tab_url) {
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), tab_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  }

  BrowserWindowInterface* AddBrowser(BrowserWindowInterface* browser,
                                     const GURL& url) {
    ui_test_utils::BrowserCreatedObserver browser_created_observer;
    content::TestNavigationObserver navigation_observer(url);
    navigation_observer.StartWatchingNewWebContents();
    ui_test_utils::NavigateToURLWithDisposition(
        browser, url, ui::mojom::WindowOpenDisposition::kNewWindow,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
    BrowserWindowInterface* new_browser = browser_created_observer.Wait();
    ui_test_utils::WaitUntilBrowserBecomeActive(new_browser);
    navigation_observer.Wait();
    return new_browser;
  }

 private:
  base::test::ScopedFeatureList focus_feature_list_;
  std::unique_ptr<syncer::DataTypeProcessor> sync_processor_;
};

// Same as RecentTabsSubMenuModelTest, but with kCrossDeviceTabsInAppMenu
// disabled, under which tabs from other devices are listed in the History
// submenu.
class RecentTabsSubMenuModelWithoutOtherDeviceTabsInAppMenuTest
    : public RecentTabsSubMenuModelTest {
 public:
  RecentTabsSubMenuModelWithoutOtherDeviceTabsInAppMenuTest() {
    feature_list_.InitAndDisableFeature(syncer::kCrossDeviceTabsInAppMenu);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Same as RecentTabsSubMenuModelTest, but with kCrossDeviceTabsInAppMenu
// enabled, under which tabs from other devices are not listed in the History
// submenu.
class RecentTabsSubMenuModelWithOtherDeviceTabsInAppMenuTest
    : public RecentTabsSubMenuModelTest {
 private:
  base::test::ScopedFeatureList feature_list_{
      syncer::kCrossDeviceTabsInAppMenu};
};

// Appends the trailing "Your devices" section of the History submenu to
// `data`. It is only shown when kCrossDeviceTabsInAppMenu is disabled;
// otherwise tabs from other devices are listed in a dedicated app menu entry.
void AppendYourDevicesSection(std::vector<ModelData>& data) {
  if (base::FeatureList::IsEnabled(syncer::kCrossDeviceTabsInAppMenu)) {
    return;
  }
  data.push_back({ui::MenuModel::TYPE_SEPARATOR, true});  // <separator>
  data.push_back({ui::MenuModel::TYPE_TITLE, false});     // Your devices
  // Sign-in or "See tabs from other devices" entry.
  data.push_back({ui::MenuModel::TYPE_COMMAND, true});
}

class TestLogMetricsAppMenuModel : public AppMenuModel {
 public:
  using AppMenuModel::AppMenuModel;

  void CallLogMenuMetrics(int command_id) { LogMenuMetrics(command_id); }
};

class FakeIconDelegate : public AppMenuIconController::Delegate {
 public:
  void UpdateTypeAndSeverity(
      AppMenuIconController::TypeAndSeverity type_and_severity) override {}
};

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       LogMenuMetricsForShowHistory) {
  Init();
  FakeIconDelegate fake_delegate;
  AppMenuIconController app_menu_icon_controller(browser()->GetProfile(),
                                                 &fake_delegate);
  TestLogMetricsAppMenuModel app_menu_model(nullptr, browser(),
                                            &app_menu_icon_controller);
  app_menu_model.Init();
  RecentTabsSubMenuModel recent_tab_sub_menu_model(nullptr, browser());
  recent_tab_sub_menu_model.RegisterLogMenuMetricsCallback(
      base::BindRepeating(&TestLogMetricsAppMenuModel::CallLogMenuMetrics,
                          base::Unretained(&app_menu_model)));
  base::HistogramTester histogram_tester;
  recent_tab_sub_menu_model.ExecuteCommand(IDC_SHOW_HISTORY, 0);
  histogram_tester.ExpectUniqueSample("WrenchMenu.MenuAction",
                                      MENU_ACTION_SHOW_HISTORY, 1);
}

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       LogMenuMetricsForShowGroupedHistory) {
  Init();
  FakeIconDelegate fake_delegate;
  AppMenuIconController app_menu_icon_controller(browser()->GetProfile(),
                                                 &fake_delegate);
  TestLogMetricsAppMenuModel app_menu_model(nullptr, browser(),
                                            &app_menu_icon_controller);
  app_menu_model.Init();
  RecentTabsSubMenuModel recent_tab_sub_menu_model(nullptr, browser());
  recent_tab_sub_menu_model.RegisterLogMenuMetricsCallback(
      base::BindRepeating(&TestLogMetricsAppMenuModel::CallLogMenuMetrics,
                          base::Unretained(&app_menu_model)));
  base::HistogramTester histogram_tester;
  recent_tab_sub_menu_model.ExecuteCommand(IDC_SHOW_HISTORY_CLUSTERS_SIDE_PANEL,
                                           0);
  histogram_tester.ExpectUniqueSample(
      "WrenchMenu.MenuAction", MENU_ACTION_SHOW_HISTORY_CLUSTER_SIDE_PANEL, 1);
}

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       LogMenuMetricsForRecentTabsSeeDeviceTabs) {
  Init();
  FakeIconDelegate fake_delegate;
  AppMenuIconController app_menu_icon_controller(browser()->GetProfile(),
                                                 &fake_delegate);
  TestLogMetricsAppMenuModel app_menu_model(nullptr, browser(),
                                            &app_menu_icon_controller);
  app_menu_model.Init();
  RecentTabsSubMenuModel recent_tab_sub_menu_model(nullptr, browser());
  recent_tab_sub_menu_model.RegisterLogMenuMetricsCallback(
      base::BindRepeating(&TestLogMetricsAppMenuModel::CallLogMenuMetrics,
                          base::Unretained(&app_menu_model)));
  base::HistogramTester histogram_tester;
  recent_tab_sub_menu_model.ExecuteCommand(IDC_RECENT_TABS_SEE_DEVICE_TABS, 0);
  histogram_tester.ExpectUniqueSample(
      "WrenchMenu.MenuAction", MENU_ACTION_RECENT_TABS_SEE_DEVICE_TABS, 1);

  // Check that we arrive at the expected page.
  EXPECT_EQ(GURL(chrome::kChromeUIHistoryURL)
                .Resolve(chrome::kChromeUIHistorySyncedTabs),
            browser()->tab_strip_model()->GetActiveWebContents()->GetURL());
}

// Test disabled "Recently closed" header with no foreign tabs.
IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest, NoTabs) {
  Init();
  DisableSync();

  RecentTabsSubMenuModel model(nullptr, browser());

  std::vector<ModelData> kData;
  kData = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, false},   // Recently closed
  };
  AppendYourDevicesSection(kData);

  VerifyModel(model, kData);
}

// Test enabled "Recently closed" header with no foreign tabs.
IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       RecentlyClosedTabsFromCurrentSession) {
  Init();
  DisableSync();

  TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  // Add 2 tabs and close them.
  content::WebContents* tab1 =
      chrome::AddAndReturnTabAt(browser(), GURL("http://foo/1"), 0, true);
  content::WebContents* tab2 =
      chrome::AddAndReturnTabAt(browser(), GURL("http://foo/2"), 1, true);

  ui_test_utils::NavigateToURLBlockUntilNavigationsComplete(
      browser(), GURL("http://foo/0"), 1);

  chrome::CloseWebContents(browser(), tab1, true);
  chrome::CloseWebContents(browser(), tab2, true);

  RecentTabsSubMenuModel model(nullptr, browser());

  std::vector<ModelData> kData;
  EXPECT_TRUE(SidePanelUI::From(browser()));
  kData = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Recently closed
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://foo/2>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://foo/1>
  };
  AppendYourDevicesSection(kData);

  VerifyModel(model, kData);
}

// Test recently closed groups with no foreign tabs.
IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       RecentlyClosedGroupsFromCurrentSession) {
  Init();
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  DisableSync();

  TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  AddTabToBrowser(GURL("http://foo/1"));
  AddTabToBrowser(GURL("http://foo/2"));
  AddTabToBrowser(GURL("http://foo/3"));
  tab_groups::TabGroupId group1 =
      browser()->tab_strip_model()->AddToNewGroup({0});
  tab_groups::TabGroupId group2 =
      browser()->tab_strip_model()->AddToNewGroup({1, 2});
  browser()->tab_strip_model()->CloseAllTabsInGroup(group1);
  browser()->tab_strip_model()->CloseAllTabsInGroup(group2);

  RecentTabsSubMenuModel model(nullptr, browser());

  std::vector<ModelData> kData;

  kData = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Recently closed
      {ui::MenuModel::TYPE_SUBMENU, true},    // <group 1>
      {ui::MenuModel::TYPE_SUBMENU, true},    // <group 0>
  };
  AppendYourDevicesSection(kData);

  VerifyModel(model, kData);

  // Expected group 1 menu items:
  constexpr ModelData kGroup1Data[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore group
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://foo/2>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://foo/3>
  };

  VerifyModel(model.GetSubmenuModelAt(4), kGroup1Data);

  // Expected group 0 menu items:
  constexpr ModelData kGroup0Data[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore group
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://foo/1>
  };

  VerifyModel(model.GetSubmenuModelAt(5), kGroup0Data);
}

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       RecentlyClosedSplitsFromCurrentSession) {
  Init();
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  DisableSync();

  TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  AddTabToBrowser(GURL("http://foo/1"));
  AddTabToBrowser(GURL("http://foo/2"));
  AddTabToBrowser(GURL("http://foo/3"));

  // Pair tabs at index 1 and 2 into a split view.
  browser()->tab_strip_model()->ActivateTabAt(1);
  browser()->tab_strip_model()->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Close the split view.
  browser()->tab_strip_model()->CloseSelectedTabs();

  RecentTabsSubMenuModel model(nullptr, browser());

  std::vector<ModelData> kData;

  kData = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Recently closed
      {ui::MenuModel::TYPE_SUBMENU, true},    // <split view submenu>
  };
  AppendYourDevicesSection(kData);

  VerifyModel(model, kData);

  // Expected split view menu items:
  constexpr ModelData kSplitData[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore split view
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://foo/1>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://foo/2>
  };

  VerifyModel(model.GetSubmenuModelAt(4), kSplitData);
}

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       RecentlyClosedWindowWithSplit) {
  Init();
  DisableSync();

  BrowserWindowInterface* new_browser =
      AddBrowser(browser(), {GURL("about:blank?0")});
  ui_test_utils::NavigateToURLWithDisposition(
      new_browser, GURL("about:blank?1"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  new_browser->GetTabStripModel()->ActivateTabAt(0);
  new_browser->GetTabStripModel()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  chrome::CloseWindow(new_browser);

  RecentTabsSubMenuModel model(nullptr, browser());

  std::vector<ModelData> kData = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Recently closed
      {ui::MenuModel::TYPE_SUBMENU, true},    // <window>
  };
  AppendYourDevicesSection(kData);

  VerifyModel(model, kData);

  constexpr ModelData kWindowSubmenuData[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore window
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_SUBMENU, true},    // <split view>
  };
  const ui::MenuModel* const window_submenu = model.GetSubmenuModelAt(4);
  ASSERT_NO_FATAL_FAILURE(VerifyModel(window_submenu, kWindowSubmenuData));

  constexpr ModelData kSplitSubmenuData[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore split view
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://wnd/split0>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://wnd/split1>
  };
  VerifyModel(window_submenu->GetSubmenuModelAt(2), kSplitSubmenuData);
}

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       RecentlyClosedWindowWithGroupsAndSplits) {
  Init();
  DisableSync();

  BrowserWindowInterface* new_browser =
      AddBrowser(browser(), {GURL("about:blank?0")});
  for (int i = 1; i <= 7; ++i) {
    ui_test_utils::NavigateToURLWithDisposition(
        new_browser, GURL("about:blank?" + base::NumberToString(i)),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  }

  // Put them into groups and splits.
  // Tab 0: Group 1
  // Tab 1: Group 1
  // Tab 2: Split 1
  // Tab 3: Split 1
  // Tab 4: Group 2
  // Tab 5: Group 2
  // Tab 6: Split 2
  // Tab 7: Split 2
  new_browser->GetTabStripModel()->AddToNewGroup({0, 1});

  new_browser->GetTabStripModel()->ActivateTabAt(2);
  new_browser->GetTabStripModel()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  new_browser->GetTabStripModel()->AddToNewGroup({4, 5});

  new_browser->GetTabStripModel()->ActivateTabAt(6);
  new_browser->GetTabStripModel()->AddToNewSplit(
      {7}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  chrome::CloseWindow(new_browser);

  RecentTabsSubMenuModel model(nullptr, browser());

  std::vector<ModelData> kData = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Recently closed
      {ui::MenuModel::TYPE_SUBMENU, true},    // <window>
  };
  AppendYourDevicesSection(kData);

  VerifyModel(model, kData);

  constexpr ModelData kWindowSubmenuData[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore window
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_SUBMENU, true},    // Group 1
      {ui::MenuModel::TYPE_SUBMENU, true},    // Split 1
      {ui::MenuModel::TYPE_SUBMENU, true},    // Group 2
      {ui::MenuModel::TYPE_SUBMENU, true},    // Split 2
  };
  const ui::MenuModel* const window_submenu = model.GetSubmenuModelAt(4);
  ASSERT_NO_FATAL_FAILURE(VerifyModel(window_submenu, kWindowSubmenuData));

  // Verify Group 1 contents (index 2)
  constexpr ModelData kGroup1Data[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore Group 1
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // Tab 0
      {ui::MenuModel::TYPE_COMMAND, true},    // Tab 1
  };
  VerifyModel(window_submenu->GetSubmenuModelAt(2), kGroup1Data);

  // Verify Split 1 contents (index 3)
  constexpr ModelData kSplit1Data[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore Split 1
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // Tab 2
      {ui::MenuModel::TYPE_COMMAND, true},    // Tab 3
  };
  VerifyModel(window_submenu->GetSubmenuModelAt(3), kSplit1Data);

  // Verify Group 2 contents (index 4)
  constexpr ModelData kGroup2Data[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore Group 2
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // Tab 4
      {ui::MenuModel::TYPE_COMMAND, true},    // Tab 5
  };
  VerifyModel(window_submenu->GetSubmenuModelAt(4), kGroup2Data);

  // Verify Split 2 contents (index 5)
  constexpr ModelData kSplit2Data[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore Split 2
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // Tab 6
      {ui::MenuModel::TYPE_COMMAND, true},    // Tab 7
  };
  VerifyModel(window_submenu->GetSubmenuModelAt(5), kSplit2Data);
}

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       RecentlyClosedWindowWithSplitAndRegularTabs) {
  Init();
  DisableSync();

  BrowserWindowInterface* new_browser =
      AddBrowser(browser(), {GURL("about:blank?0")});
  for (int i = 1; i <= 3; ++i) {
    ui_test_utils::NavigateToURLWithDisposition(
        new_browser, GURL("about:blank?" + base::NumberToString(i)),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  }

  // Put Tab 1 and Tab 2 into a split. Tab 0 and Tab 3 remain regular tabs.
  new_browser->GetTabStripModel()->ActivateTabAt(1);
  new_browser->GetTabStripModel()->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  chrome::CloseWindow(new_browser);

  RecentTabsSubMenuModel model(nullptr, browser());

  std::vector<ModelData> kData = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Recently closed
      {ui::MenuModel::TYPE_SUBMENU, true},    // <window>
  };
  AppendYourDevicesSection(kData);

  VerifyModel(model, kData);

  constexpr ModelData kWindowSubmenuData[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore window
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // Tab 0
      {ui::MenuModel::TYPE_SUBMENU, true},    // Split 1
      {ui::MenuModel::TYPE_COMMAND, true},    // Tab 3
  };
  const ui::MenuModel* const window_submenu = model.GetSubmenuModelAt(4);
  ASSERT_NO_FATAL_FAILURE(VerifyModel(window_submenu, kWindowSubmenuData));

  // Verify Split 1 contents (index 3)
  constexpr ModelData kSplitSubmenuData[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore split view
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // Tab 1
      {ui::MenuModel::TYPE_COMMAND, true},    // Tab 2
  };
  VerifyModel(window_submenu->GetSubmenuModelAt(3), kSplitSubmenuData);
}

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       RecentlyClosedGroupWithSplit) {
  Init();
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  DisableSync();

  TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  AddTabToBrowser(GURL("http://foo/1"));
  AddTabToBrowser(GURL("http://foo/2"));
  AddTabToBrowser(GURL("http://foo/3"));

  tab_groups::TabGroupId group =
      browser()->tab_strip_model()->AddToNewGroup({1, 2, 3});

  // Pair tabs at index 1 and 2 into a split view.
  browser()->tab_strip_model()->ActivateTabAt(1);
  browser()->tab_strip_model()->AddToNewSplit(
      {2}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  // Close the group.
  browser()->tab_strip_model()->CloseAllTabsInGroup(group);

  RecentTabsSubMenuModel model(nullptr, browser());

  std::vector<ModelData> kData = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Recently closed
      {ui::MenuModel::TYPE_SUBMENU, true},    // <group>
  };
  AppendYourDevicesSection(kData);

  VerifyModel(model, kData);

  constexpr ModelData kGroupSubmenuData[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore group
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_SUBMENU, true},    // <split view>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://foo/3>
  };
  const ui::MenuModel* const group_submenu = model.GetSubmenuModelAt(4);
  ASSERT_NO_FATAL_FAILURE(VerifyModel(group_submenu, kGroupSubmenuData));

  constexpr ModelData kSplitSubmenuData[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore split view
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://foo/1>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://foo/2>
  };
  VerifyModel(group_submenu->GetSubmenuModelAt(2), kSplitSubmenuData);
}

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       RecentlyClosedTabsAndWindowsFromLastSessionWithRefresh) {
  Init();
  DisableSync();

  TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  RecentTabsSubMenuModel model(nullptr, browser());
  TestRecentTabsMenuModelDelegate delegate(&model);
  EXPECT_FALSE(delegate.got_changes());

  // Expected menu items before tabs/windows from last session are loaded:
  std::vector<ModelData> kDataBeforeLoad = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, false},   // Recently closed
  };
  AppendYourDevicesSection(kDataBeforeLoad);

  VerifyModel(model, kDataBeforeLoad);

  // Add 2 tabs and close them.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("http://wnd/tab0"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_TAB |
          ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("http://wnd/tab1"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  browser()->tab_strip_model()->CloseSelectedTabs();
  browser()->tab_strip_model()->CloseSelectedTabs();

  BrowserWindowInterface* new_browser =
      AddBrowser(browser(), {GURL("http://wnd1/tab0")});
  ui_test_utils::NavigateToURLWithDisposition(
      new_browser, GURL("http://wnd1/tab1"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  chrome::GroupTab(new_browser);
  chrome::CloseWindow(new_browser);

  EXPECT_TRUE(delegate.got_changes());

  // Expected menu items after tabs/windows from last session are loaded:
  std::vector<ModelData> kDataAfterLoad = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Recently closed
      {ui::MenuModel::TYPE_SUBMENU, true},    // <window>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://wnd0/tab1>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://wnd0/tab0>
  };
  AppendYourDevicesSection(kDataAfterLoad);

  VerifyModel(model, kDataAfterLoad);

  constexpr ModelData kWindowSubmenuData[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore window
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://wnd1/tab0>
      {ui::MenuModel::TYPE_SUBMENU, true},    // <group>
  };
  const ui::MenuModel* const window_submenu = model.GetSubmenuModelAt(4);
  ASSERT_NO_FATAL_FAILURE(VerifyModel(window_submenu, kWindowSubmenuData));

  constexpr ModelData kGroupSubmenuData[] = {
      {ui::MenuModel::TYPE_COMMAND, true},    // Restore group
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, true},    // <tab for http://wnd1/tab1>
  };

  VerifyModel(window_submenu->GetSubmenuModelAt(3), kGroupSubmenuData);
}

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       SavingBrowserHistoryDisabledPolicyChangeMidSession) {
  Init();
  DisableSync();
  // Ensure the policy is explicitly false to start with.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kSavingBrowserHistoryDisabled, false);

  TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  // Close some tabs to generate "Recently closed" entries.
  content::WebContents* tab1 =
      chrome::AddAndReturnTabAt(browser(), GURL("http://foo/1"), 0, true);
  content::WebContents* tab2 =
      chrome::AddAndReturnTabAt(browser(), GURL("http://foo/2"), 1, true);

  ui_test_utils::NavigateToURLBlockUntilNavigationsComplete(
      browser(), GURL("http://foo/0"), 1);

  chrome::CloseWebContents(browser(), tab1, true);
  chrome::CloseWebContents(browser(), tab2, true);

  // Construct the sub-menu model and attach a model delegate.
  RecentTabsSubMenuModel model(nullptr, browser());
  TestRecentTabsMenuModelDelegate delegate(&model);

  // Expect standard menu layout with the two recently closed tabs.
  // Note: We only verify the first 6 items and do not check the items of
  // the remote devices, in case sync has not finished, which causes test
  // flakiness.
  std::vector<ModelData> kDataEnabled = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Recently closed
      {ui::MenuModel::TYPE_COMMAND, true},    // tab 2
      {ui::MenuModel::TYPE_COMMAND, true},    // tab 1
  };
  ASSERT_GE(model.GetItemCount(), kDataEnabled.size());
  for (size_t i = 0; i < kDataEnabled.size(); ++i) {
    SCOPED_TRACE(i);
    EXPECT_EQ(kDataEnabled[i].type, model.GetTypeAt(i));
    EXPECT_EQ(kDataEnabled[i].enabled, model.IsEnabledAt(i));
  }

  // Enable the policy mid-session.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kSavingBrowserHistoryDisabled, true);

  // The model delegate should have been notified of menu structure changes.
  EXPECT_TRUE(delegate.got_changes());

  // Expect recently closed tab entries to be wiped and the header to become a
  // disabled command.
  std::vector<ModelData> kDataDisabled = {
      {ui::MenuModel::TYPE_COMMAND, true},  // History
      {ui::MenuModel::TYPE_COMMAND, true},  // History Cluster
  };
  VerifyModel(model, kDataDisabled);

  // Disable the policy again mid-session.
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      prefs::kSavingBrowserHistoryDisabled, false);

  // Expect recently closed tabs to remain empty since they were wiped when
  // the policy was activated.
  // Note: We only verify the first 4 items and do not check the items of
  // the remote devices, in case sync has not finished, which causes test
  // flakiness.
  std::vector<ModelData> kDataEmpty = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, false},   // Recently closed
  };
  ASSERT_GE(model.GetItemCount(), kDataEmpty.size());
  for (size_t i = 0; i < kDataEmpty.size(); ++i) {
    SCOPED_TRACE(i);
    EXPECT_EQ(kDataEmpty[i].type, model.GetTypeAt(i));
    EXPECT_EQ(kDataEmpty[i].enabled, model.IsEnabledAt(i));
  }
}

// Test disabled "Recently closed" header with multiple sessions, multiple
// windows, and multiple enabled tabs from other devices.
IN_PROC_BROWSER_TEST_F(
    RecentTabsSubMenuModelWithoutOtherDeviceTabsInAppMenuTest,
    OtherDevices) {
  Init();
  EnableSync();

  // Tabs are populated in decreasing timestamp.
  base::Time timestamp = base::Time::Now();
  const base::TimeDelta time_delta = base::Minutes(10);

  RecentTabsBuilderTestHelper recent_tabs_builder;

  // Create session 0: 1 window, 3 tabs
  recent_tabs_builder.AddSession();
  recent_tabs_builder.AddWindow(0);
  for (int i = 0; i < 3; ++i) {
    timestamp -= time_delta;
    recent_tabs_builder.AddTabWithInfo(0, 0, timestamp, std::u16string());
  }

  // Create session 1: 2 windows, 1 tab in 1st window, 2 tabs in 2nd window
  recent_tabs_builder.AddSession();
  recent_tabs_builder.AddWindow(1);
  recent_tabs_builder.AddWindow(1);
  timestamp -= time_delta;
  recent_tabs_builder.AddTabWithInfo(1, 0, timestamp, std::u16string());
  timestamp -= time_delta;
  recent_tabs_builder.AddTabWithInfo(1, 1, timestamp, std::u16string());
  timestamp -= time_delta;
  recent_tabs_builder.AddTabWithInfo(1, 1, timestamp, std::u16string());

  RegisterRecentTabs(&recent_tabs_builder);

  RecentTabsSubMenuModel model(nullptr, browser());

  std::vector<ModelData> kData;

  kData = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, false},   // Recently closed
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Your devices
      {ui::MenuModel::TYPE_SUBMENU, true},    // session 0 submenu
      {ui::MenuModel::TYPE_SUBMENU, true},    // session 1 submenu
  };

  VerifyModel(model, kData);
}

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       ForeignTabReportsRejectedWindowCreation) {
  constexpr char kSessionTag[] = "other-device";
  sync_sessions::FakeOpenTabsUIDelegate open_tabs;
  const SessionID tab_id =
      open_tabs.AddTabToForeignSession(kSessionTag, GURL("about:blank"))
          ->tab_id;
  auto open_in_new_window = [&] {
    return remote_tabs_menu_util::OpenForeignSessionTab(
        browser(), &open_tabs, kSessionTag, tab_id,
        ui::mojom::WindowOpenDisposition::kNewWindow,
        base::UserMetricsAction("RecentTabs"));
  };
  const size_t window_count = GlobalBrowserCollection::GetInstance()->GetSize();
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(
      policy::policy_prefs::kIncognitoModeAvailability,
      static_cast<int>(policy::IncognitoModeAvailability::kForced));

  EXPECT_FALSE(open_in_new_window());
  EXPECT_EQ(window_count, GlobalBrowserCollection::GetInstance()->GetSize());

  prefs->SetInteger(
      policy::policy_prefs::kIncognitoModeAvailability,
      static_cast<int>(policy::IncognitoModeAvailability::kEnabled));
  EXPECT_TRUE(open_in_new_window());
}

IN_PROC_BROWSER_TEST_F(
    RecentTabsSubMenuModelWithoutOtherDeviceTabsInAppMenuTest,
    OtherDevicesDynamicUpdate) {
  Init();
  EnableSync();

  // Before creating menu fill foreign sessions.
  base::Time update_timestamp = base::Time::Now() - base::Minutes(10);

  // Create one foreign session with one window and one tab.
  RecentTabsBuilderTestHelper recent_tabs_builder;
  recent_tabs_builder.AddSession();
  recent_tabs_builder.AddWindow(0);
  recent_tabs_builder.AddTabWithInfo(0, 0, update_timestamp, std::u16string());
  RegisterRecentTabs(&recent_tabs_builder);

  RecentTabsSubMenuModel model(nullptr, browser());

  std::vector<ModelData> kDataSyncEnabled;

  kDataSyncEnabled = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, false},   // Recently closed
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Your devices
      {ui::MenuModel::TYPE_SUBMENU, true},    // session 0 submenu
  };

  VerifyModel(model, kDataSyncEnabled);

  // Make changes dynamically.
  update_timestamp = base::Time::Now() - base::Minutes(5);

  // Add tab to the only window.
  recent_tabs_builder.AddTabWithInfo(0, 0, update_timestamp, std::u16string());

  RegisterRecentTabs(&recent_tabs_builder);

  // Expected menu items after update:
  std::vector<ModelData> kDataAfterUpdate;

  kDataAfterUpdate = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, false},   // Recently closed
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Your devices
      {ui::MenuModel::TYPE_SUBMENU, true},    // session 0 submenu
  };

  VerifyModel(model, kDataAfterUpdate);
}

IN_PROC_BROWSER_TEST_F(
    RecentTabsSubMenuModelWithoutOtherDeviceTabsInAppMenuTest,
    MaxSessionsAndRecency) {
  Init();
  EnableSync();

  // Create 4 sessions. Each session has 1 window with 1 tab.
  RecentTabsBuilderTestHelper recent_tabs_builder;
  for (int s = 0; s < 4; ++s) {
    recent_tabs_builder.AddSession();
    recent_tabs_builder.AddWindow(s);
    recent_tabs_builder.AddTab(s, 0);
  }
  RegisterRecentTabs(&recent_tabs_builder);

  RecentTabsSubMenuModel model(nullptr, browser());

  std::vector<ModelData> kData;
  kData = {{ui::MenuModel::TYPE_COMMAND, true},    // History
           {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
           {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
           {ui::MenuModel::TYPE_COMMAND, false},   // Recently closed
           {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
           {ui::MenuModel::TYPE_TITLE, false},     // Your devices
           {ui::MenuModel::TYPE_SUBMENU, true},
           {ui::MenuModel::TYPE_SUBMENU, true},
           {ui::MenuModel::TYPE_SUBMENU, true},
           {ui::MenuModel::TYPE_SUBMENU, true}};

  VerifyModel(model, kData);

  EXPECT_THAT(base::span<const std::u16string>(
                  recent_tabs_builder.GetTabTitlesSortedByRecency())
                  .first(4u),
              ElementsAre(model.GetSubmenuModelAt(6)->GetLabelAt(0),
                          model.GetSubmenuModelAt(7)->GetLabelAt(0),
                          model.GetSubmenuModelAt(8)->GetLabelAt(0),
                          model.GetSubmenuModelAt(9)->GetLabelAt(0)));
}

IN_PROC_BROWSER_TEST_F(
    RecentTabsSubMenuModelWithoutOtherDeviceTabsInAppMenuTest,
    MaxTabsPerSessionAndRecency) {
  Init();
  EnableSync();

  // Create a session: 2 windows with 5 tabs each.
  RecentTabsBuilderTestHelper recent_tabs_builder;
  recent_tabs_builder.AddSession();
  for (int w = 0; w < 2; ++w) {
    recent_tabs_builder.AddWindow(0);
    for (int t = 0; t < 5; ++t) {
      recent_tabs_builder.AddTab(0, w);
    }
  }
  RegisterRecentTabs(&recent_tabs_builder);

  RecentTabsSubMenuModel model(nullptr, browser());

  std::vector<ModelData> kData;
  // Expected menu items:

  kData = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, false},   // Recently closed
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Your devices
      {ui::MenuModel::TYPE_SUBMENU, true}     // session 0 submenu
  };

  VerifyModel(model, kData);

  EXPECT_THAT(
      base::span<const std::u16string>(
          recent_tabs_builder.GetTabTitlesSortedByRecency())
          .first(4u),
      ElementsAre(
          model.GetSubmenuModelAt(model.GetItemCount() - 1)->GetLabelAt(0),
          model.GetSubmenuModelAt(model.GetItemCount() - 1)->GetLabelAt(1),
          model.GetSubmenuModelAt(model.GetItemCount() - 1)->GetLabelAt(2),
          model.GetSubmenuModelAt(model.GetItemCount() - 1)->GetLabelAt(3)));
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(
    RecentTabsSubMenuModelWithoutOtherDeviceTabsInAppMenuTest,
    OtherDevicesAvailability) {
  std::vector<ModelData> kDataWithOtherDevices = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, false},   // Recent Tabs
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_TITLE, false},     // Your devices
      {ui::MenuModel::TYPE_SUBMENU, true}     // session 0 submenu
  };

  std::vector<ModelData> kDataWithoutOtherDevices = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, false}    // Recent Tabs
  };

  Init();
  EnableSync();
  RecentTabsBuilderTestHelper recent_tabs_builder;
  recent_tabs_builder.AddSession();
  recent_tabs_builder.AddWindow(0);
  recent_tabs_builder.AddTab(0, 0);
  RegisterRecentTabs(&recent_tabs_builder);

  // Default state.
  VerifyModel(RecentTabsSubMenuModel(nullptr, browser()),
              kDataWithOtherDevices);

  // Signed in.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(browser()->GetProfile());
  signin::MakePrimaryAccountAvailable(identity_manager, "test@gmail.com",
                                      signin::ConsentLevel::kSignin);
  VerifyModel(RecentTabsSubMenuModel(nullptr, browser()),
              kDataWithOtherDevices);

  // History sync explicitly disabled: tabs from other devices are not shown.
  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(browser()->GetProfile());
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kTabs, false);
  VerifyModel(RecentTabsSubMenuModel(nullptr, browser()),
              kDataWithoutOtherDevices);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelWithOtherDeviceTabsInAppMenuTest,
                       OtherDevicesOmittedWhenOtherDeviceTabsInAppMenuEnabled) {
  Init();
  EnableSync();

  RecentTabsBuilderTestHelper recent_tabs_builder;
  recent_tabs_builder.AddSession();
  recent_tabs_builder.AddWindow(0);
  recent_tabs_builder.AddTabWithInfo(0, 0, base::Time::Now() - base::Minutes(1),
                                     std::u16string());
  RegisterRecentTabs(&recent_tabs_builder);

  RecentTabsSubMenuModel model(nullptr, browser());

  // The "Your devices" section, and the device's submenu, are gone.
  std::vector<ModelData> kData = {
      {ui::MenuModel::TYPE_COMMAND, true},    // History
      {ui::MenuModel::TYPE_COMMAND, true},    // History Cluster
      {ui::MenuModel::TYPE_SEPARATOR, true},  // <separator>
      {ui::MenuModel::TYPE_COMMAND, false},   // Recently closed
  };
  VerifyModel(model, kData);
  for (size_t i = 0; i < model.GetItemCount(); ++i) {
    EXPECT_NE(l10n_util::GetStringUTF16(IDS_YOUR_DEVICES), model.GetLabelAt(i));
  }

  std::vector<RecentTabItem> recent_tabs =
      RecentTabsBuilder::BuildRecentTabs(browser()->GetProfile(), browser());
  for (const auto& item : recent_tabs) {
    EXPECT_NE(l10n_util::GetStringUTF16(IDS_YOUR_DEVICES), item.title());
    EXPECT_NE(RecentTabItem::Type::kDevice, item.type());
  }
}

IN_PROC_BROWSER_TEST_F(RecentTabsSubMenuModelTest,
                       RecentlyClosedEphemeralGroupTabAndWindow) {
  Init();
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());
  DisableSync();

  TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());

  AddTabToBrowser(GURL("http://foo/1"));
  AddTabToBrowser(GURL("http://foo/2"));

  // Put tabs 1 and 2 into an ephemeral group and close tab 2.
  browser()->tab_strip_model()->EnterFocusMode({1, 2});
  browser()->tab_strip_model()->CloseWebContentsAt(
      2, TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);

  RecentTabsSubMenuModel model(nullptr, browser());
  // Index 4 is the first item under "Recently closed". It should be a command
  // (tab) with no group minor icon.
  ASSERT_GT(model.GetItemCount(), 4u);
  EXPECT_EQ(ui::MenuModel::TYPE_COMMAND, model.GetTypeAt(4));
  EXPECT_TRUE(model.GetMinorIconAt(4).IsEmpty());
}

IN_PROC_BROWSER_TEST_F(
    RecentTabsSubMenuModelWithoutOtherDeviceTabsInAppMenuTest,
    PickUpCujLocalAndForeignTabRestore) {
  Init();
  EnableSync();

  std::vector<ui::CustomElementEventType> events;
  const ui::ElementContext context =
      BrowserElements::From(browser())->GetContext();
  std::vector<ui::ElementTracker::Subscription> subscriptions;
  for (ui::CustomElementEventType event_id :
       {kPickUpEnteredViaRecentTabsEventId,
        kPickUpEnteredViaReopenClosedTabEventId}) {
    subscriptions.push_back(
        ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
            event_id, context,
            base::BindLambdaForTesting(
                [&events, event_id](ui::TrackedElement*) {
                  events.push_back(event_id);
                })));
  }

  // Close a local tab and register a synced foreign device tab.
  AddTabToBrowser(GURL("http://foo/local"));
  browser()->tab_strip_model()->CloseWebContentsAt(
      browser()->tab_strip_model()->active_index(),
      TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);

  RecentTabsBuilderTestHelper recent_tabs_builder;
  recent_tabs_builder.AddSession();
  recent_tabs_builder.AddWindow(0);
  recent_tabs_builder.AddTab(0, 0);
  RegisterRecentTabs(&recent_tabs_builder);

  RecentTabsSubMenuModel model(nullptr, browser());

  // Restore the local recently closed tab.
  std::optional<size_t> local_tab_index;
  for (size_t i = 0; i < model.GetItemCount(); ++i) {
    if (model.GetTypeAt(i) == ui::MenuModel::TYPE_COMMAND &&
        model.GetCommandIdAt(i) >= AppMenuModel::kMinRecentTabsCommandId &&
        model.IsEnabledAt(i)) {
      local_tab_index = i;
      break;
    }
  }
  ASSERT_TRUE(local_tab_index.has_value());
  model.ActivatedAt(*local_tab_index);
  EXPECT_THAT(events, ElementsAre(kPickUpEnteredViaRecentTabsEventId));
  events.clear();

  // Restore a synced foreign device tab from the device submenu.
  ui::MenuModel* device_submenu = nullptr;
  for (size_t i = 0; i < model.GetItemCount(); ++i) {
    if (model.GetTypeAt(i) == ui::MenuModel::TYPE_SUBMENU) {
      device_submenu = model.GetSubmenuModelAt(i);
      break;
    }
  }
  ASSERT_TRUE(device_submenu);
  ASSERT_GT(device_submenu->GetItemCount(), 0u);
  device_submenu->ActivatedAt(0);
  EXPECT_THAT(events, ElementsAre(kPickUpEnteredViaRecentTabsEventId));
}

// Parameterized over kCrossDeviceTabsInAppMenu. History hides the side panel
// entry whenever kCrossDeviceTabsInAppMenu is enabled.
class RecentTabsSubMenuModelSidePanelEntryTest
    : public InProcessBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  RecentTabsSubMenuModelSidePanelEntryTest() {
    feature_list_.InitWithFeatureStates(
        {{features::kTabsFromOtherDevicesSidePanel, true},
         {syncer::kCrossDeviceTabsInAppMenu, GetParam()}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(RecentTabsSubMenuModelSidePanelEntryTest,
                       HiddenWhenCrossDeviceTabsInAppMenuEnabled) {
  const bool expect_entry = !GetParam();
  EXPECT_EQ(expect_entry,
            RecentTabsSubMenuModel(nullptr, browser())
                .GetIndexOfCommandId(
                    IDC_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL)
                .has_value());
  EXPECT_EQ(expect_entry,
            std::ranges::any_of(
                RecentTabsBuilder::BuildRecentTabs(browser()->GetProfile(),
                                                   browser()),
                [](const RecentTabItem& item) {
                  return item.action_id() ==
                         kActionSidePanelShowTabsFromOtherDevices;
                }));
}

INSTANTIATE_TEST_SUITE_P(,
                         RecentTabsSubMenuModelSidePanelEntryTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "CrossDeviceTabsInAppMenu"
                                             : "HistorySubmenuOnly";
                         });

}  // namespace
