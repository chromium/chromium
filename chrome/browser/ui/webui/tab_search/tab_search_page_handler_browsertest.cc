// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/tab_search/tab_search_page_handler.h"

#include <stdint.h>

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/timer/mock_timer.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_state.mojom.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/sessions/chrome_tab_restore_service_client.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_ui_controller/browser_ui_controller.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/recently_audible_helper.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_controller.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_utils.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_sync_service_initialized_observer.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_deletion_dialog_controller.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/metrics_reporter/metrics_reporter.h"
#include "chrome/browser/ui/webui/metrics_reporter/mock_metrics_reporter.h"
#include "chrome/browser/ui/webui/tab_search/tab_search.mojom-forward.h"
#include "chrome/browser/ui/webui/tab_search/tab_search_ui.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/browser/vr/vr_tab_helper.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/browser_apis/tab_strip/types/node_id.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/tab_restore_service_impl.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_web_ui.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/base_window.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "ui/gfx/color_utils.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller_test_support.h"
#include "chrome/common/chrome_features.h"
#include "chromeos/ash/components/browser_delegate/browser_controller.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#endif

using testing::_;
using testing::Truly;

namespace {

#if BUILDFLAG(IS_CHROMEOS)
void SetLockedFullscreen(BrowserWindowInterface* browser, bool locked) {
  if (features::IsUseUnifiedLockedStateControllerEnabled()) {
    auto* controller = chromeos::LockedStateController::From(browser);
    ASSERT_TRUE(controller);
    if (locked) {
      ASSERT_TRUE(controller->Lock(chromeos::LockedState::kExtensionLocked));
    } else {
      ASSERT_TRUE(controller->Unlock(chromeos::LockedState::kExtensionLocked));
    }
    return;
  }
  auto* delegate = ash::BrowserController::GetInstance()->GetDelegate(browser);
  ASSERT_TRUE(delegate);
  if (locked) {
    delegate->EnterLockedFullscreen();
  } else {
    delegate->LeaveLockedFullscreen();
  }
}
#endif  // BUILDFLAG(IS_CHROMEOS)

constexpr char kTabName1[] = "Tab 1";
constexpr char kTabName2[] = "Tab 2";
constexpr char kTabName3[] = "Tab 3";
constexpr char kTabName4[] = "Tab 4";
constexpr char kTabName5[] = "Tab 5";
constexpr char kTabName6[] = "Tab 6";

class MockPage : public tab_search::mojom::Page {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  mojo::PendingRemote<tab_search::mojom::Page> BindAndGetRemote() {
    DCHECK(!receiver_.is_bound());
    return receiver_.BindNewPipeAndPassRemote();
  }
  mojo::Receiver<tab_search::mojom::Page> receiver_{this};

  MOCK_METHOD(void, HostWindowChanged, ());
  MOCK_METHOD(void, TabsChanged, (tab_search::mojom::ProfileDataPtr));
  MOCK_METHOD(void, TabUpdated, (tab_search::mojom::TabUpdateInfoPtr));
  MOCK_METHOD(void, TabsRemoved, (tab_search::mojom::TabsRemovedInfoPtr));
  MOCK_METHOD(void, TabUnsplit, ());
};

void ExpectNewTab(const tab_search::mojom::Tab* tab,
                  const std::string url,
                  const std::string title) {
  EXPECT_LT(0, tab->tab_id);
  EXPECT_FALSE(tab->group_id.has_value());
  EXPECT_EQ(title, tab->title);
  EXPECT_EQ(url, tab->url.spec());
  // When kTabSearchPerformanceImprovements is enabled, non-OTR profiles do not
  // populate favicon_url and leave is_default_favicon as false because favicons
  // are loaded lazily via chrome://favicon2.
  if (base::FeatureList::IsEnabled(tabs::kTabSearchPerformanceImprovements)) {
    EXPECT_FALSE(tab->favicon_url.has_value());
    EXPECT_FALSE(tab->is_default_favicon);
  } else {
    EXPECT_TRUE(tab->favicon_url.has_value());
    EXPECT_TRUE(tab->is_default_favicon);
  }
  EXPECT_GT(tab->last_active_time_ticks, base::TimeTicks());
}

void ExpectRecentlyClosedTab(const tab_search::mojom::RecentlyClosedTab* tab,
                             const std::string url,
                             const std::string title) {
  EXPECT_EQ(url, tab->url);
  EXPECT_EQ(title, tab->title);
}

[[nodiscard]] bool WaitForActiveTab(BrowserWindowInterface* browser,
                                    const GURL& url) {
  return base::test::RunUntil([&]() {
    return browser->GetTabStripModel()->GetActiveWebContents() &&
           browser->GetTabStripModel()
                   ->GetActiveWebContents()
                   ->GetLastCommittedURL() == url;
  });
}

void ExpectProfileTabs(tab_search::mojom::ProfileData* profile_tabs) {
  ASSERT_EQ(2u, profile_tabs->windows.size());
  const tab_search::mojom::Window* host_window = nullptr;
  const tab_search::mojom::Window* other_window = nullptr;
  for (const auto& window : profile_tabs->windows) {
    if (window->is_host_window) {
      host_window = window.get();
    } else {
      other_window = window.get();
    }
  }
  ASSERT_TRUE(host_window);
  ASSERT_TRUE(other_window);

  ASSERT_EQ(3u, host_window->tabs.size());
  EXPECT_FALSE(host_window->tabs[0]->active);
  EXPECT_TRUE(host_window->tabs[1]->active);
  EXPECT_FALSE(host_window->tabs[2]->active);

  ASSERT_EQ(1u, other_window->tabs.size());
  EXPECT_TRUE(other_window->tabs[0]->active);
}

class TestTabSearchPageHandler : public TabSearchPageHandler {
 public:
  TestTabSearchPageHandler(mojo::PendingRemote<tab_search::mojom::Page> page,
                           content::WebUI* web_ui,
                           TabSearchUI* webui_controller)
      : TabSearchPageHandler(
            mojo::PendingReceiver<tab_search::mojom::PageHandler>(),
            std::move(page),
            web_ui,
            webui_controller,
            &metrics_reporter_,
            /*log_metrics=*/true) {
    auto timer = std::make_unique<base::MockRetainingOneShotTimer>();
    mock_debounce_timer_ = timer.get();
    SetTimerForTesting(std::move(timer));
  }

  base::MockRetainingOneShotTimer* mock_debounce_timer() {
    return mock_debounce_timer_;
  }

 private:
  raw_ptr<base::MockRetainingOneShotTimer> mock_debounce_timer_ = nullptr;
  testing::NiceMock<MockMetricsReporter> metrics_reporter_;
};

// Counts Tab Search Critical User Journey (CUJ) custom events emitted on a
// browser window.
class TabSearchCujEventCounter {
 public:
  explicit TabSearchCujEventCounter(BrowserWindowInterface* browser) {
    const ui::ElementContext context =
        BrowserElements::From(browser)->GetContext();
    action_subscription_ =
        ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
            kTabSearchActionTakenEventId, kBrowserViewElementId, context,
            base::BindLambdaForTesting(
                [this](ui::TrackedElement*) { ++action_count_; }));
    no_action_subscription_ =
        ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
            kTabSearchClosedNoActionEventId, kBrowserViewElementId, context,
            base::BindLambdaForTesting(
                [this](ui::TrackedElement*) { ++no_action_count_; }));
    pickup_subscription_ =
        ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
            kPickUpEnteredViaTabSearchEventId, kBrowserViewElementId, context,
            base::BindLambdaForTesting(
                [this](ui::TrackedElement*) { ++pickup_count_; }));
  }
  TabSearchCujEventCounter(const TabSearchCujEventCounter&) = delete;
  TabSearchCujEventCounter& operator=(const TabSearchCujEventCounter&) = delete;

  int action_count() const { return action_count_; }
  int no_action_count() const { return no_action_count_; }
  int pickup_count() const { return pickup_count_; }

 private:
  int action_count_ = 0;
  int no_action_count_ = 0;
  int pickup_count_ = 0;
  ui::ElementTracker::Subscription action_subscription_;
  ui::ElementTracker::Subscription no_action_subscription_;
  ui::ElementTracker::Subscription pickup_subscription_;
};

// Calls `SwitchToTab()` on `handler` for the tab at `index` in `browser`.
void SwitchToTabInBrowser(TabSearchPageHandler* handler,
                          BrowserWindowInterface* browser,
                          int index) {
  auto switch_info = tab_search::mojom::SwitchToTabInfo::New();
  switch_info->tab_id = browser->GetTabStripModel()
                            ->GetTabAtIndex(index)
                            ->GetHandle()
                            .raw_value();
  handler->SwitchToTab(std::move(switch_info), base::DoNothing());
}

// Deterministically marks `browser`'s widget and `BrowserActiveStateManager`
// inactive regardless of async window-manager activation.
void DeactivateBrowserWidget(BrowserWindowInterface* browser) {
  views::Widget* const widget = views::Widget::GetWidgetForNativeWindow(
      browser->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(widget);
  browser->GetWindow()->Deactivate();
  if (browser->IsActive()) {
    // On platforms where `BrowserView::Show()` marks
    // `BrowserActiveStateManager` active synchronously before async OS
    // activation arrives, `Widget::IsTreeActive()` may already be false,
    // making a single `OnNativeWidgetActivationChanged(/*active=*/false)` a
    // no-op. Prime native activation first when needed so `IsTreeActive()`
    // transitions from true to false and notifies `DidBecomeInactive()`.
    if (!widget->IsTreeActive()) {
      widget->OnNativeWidgetActivationChanged(/*active=*/true);
    }
    widget->OnNativeWidgetActivationChanged(/*active=*/false);
  }
  ASSERT_FALSE(browser->IsActive());
}

class TabSearchPageHandlerTest : public InProcessBrowserTest,
                                 public testing::WithParamInterface<bool> {
 public:
  TabSearchPageHandlerTest() {
    // Parametrize tests on kTabSearchPerformanceImprovements to verify
    // behavior in both enabled and disabled experiment arms.
    feature_list_.InitWithFeatureStates(
        {{tabs::kTabSearchPerformanceImprovements, GetParam()},
         {features::kTabGroupsFocusing, true},
         {features::kNonGroupFocus, true},
         {features::kWebContentsDiscard, false}});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    ASSERT_TRUE(embedded_test_server()->Start());

    tab_url1_ = embedded_test_server()->GetURL("/title1.html?1");
    tab_url2_ = embedded_test_server()->GetURL("/title1.html?2");
    tab_url3_ = embedded_test_server()->GetURL("/title1.html?3");
    tab_url4_ = embedded_test_server()->GetURL("/title1.html?4");
    tab_url5_ = embedded_test_server()->GetURL("/title1.html?5");
    tab_url6_ = embedded_test_server()->GetURL("/title1.html?6");

#if !BUILDFLAG(IS_CHROMEOS)
    base::FilePath path =
        g_browser_process->profile_manager()->user_data_dir().AppendASCII(
            "testing_profile2");
    profile2_ = &profiles::testing::CreateProfileSync(
        g_browser_process->profile_manager(), path);
#endif

    browser2_ =
        CreateBrowserForTest(profile1(), BrowserWindowInterface::TYPE_NORMAL);
    browser3_ =
        CreateBrowserForTest(browser()->GetProfile()->GetPrimaryOTRProfile(
                                 /*create_if_needed=*/true),
                             BrowserWindowInterface::TYPE_NORMAL);
#if !BUILDFLAG(IS_CHROMEOS)
    browser4_ =
        CreateBrowserForTest(profile2_, BrowserWindowInterface::TYPE_NORMAL);
#endif
    browser5_ =
        CreateBrowserForTest(profile1(), BrowserWindowInterface::TYPE_POPUP);

    browser1()->GetWindow()->Activate();
    BrowserUiController::From(browser1())
        ->set_update_ui_immediately_for_testing();

    if (ShouldCreateDefaultHandler()) {
      web_contents_ = content::WebContents::Create(
          content::WebContents::CreateParams(profile1()));
      webui::SetBrowserWindowInterface(web_contents_.get(), browser1());
      CreateHandlerForWebContents(web_contents_.get());
    }

    WaitForTabGroupSyncServiceInitialized();

    content::WaitForLoadStop(
        browser1()->tab_strip_model()->GetActiveWebContents());
    BrowserUiController::From(browser1())->ProcessPendingUIUpdates();
    if (page_.receiver_.is_bound()) {
      page_.receiver_.FlushForTesting();
    }
  }

  void TearDownOnMainThread() override {
    handler_.reset();
    webui_controller_.reset();
    profile2_ = nullptr;

    if (browser5_) {
      BrowserWindowInterface* browser = browser5_;
      browser5_ = nullptr;
      CloseBrowserSynchronously(browser);
    }
    if (browser4_) {
      BrowserWindowInterface* browser = browser4_;
      browser4_ = nullptr;
      CloseBrowserSynchronously(browser);
    }
    if (browser3_) {
      BrowserWindowInterface* browser = browser3_;
      browser3_ = nullptr;
      CloseBrowserSynchronously(browser);
    }
    if (browser2_) {
      BrowserWindowInterface* browser = browser2_;
      browser2_ = nullptr;
      CloseBrowserSynchronously(browser);
    }

    web_contents_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  void ClearSetupExpectations() {
    page_.receiver_.FlushForTesting();
    testing::Mock::VerifyAndClearExpectations(&page_);
  }

  // Default favicons are refreshed whenever a window's activation changes,
  // which can happen asynchronously at any point in a test. Allows the
  // resulting TabUpdated() calls.
  void AllowFaviconUpdates() {
    EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  }

  content::TestWebUI* web_ui() { return &web_ui_; }
  Profile* profile1() { return browser()->GetProfile(); }
  Profile* profile2() { return profile2_; }

  // The default browser.
  BrowserWindowInterface* browser1() { return browser(); }

  BrowserWindowInterface* browser2() { return browser2_; }
  BrowserWindowInterface* browser3() { return browser3_; }
  BrowserWindowInterface* browser4() { return browser4_; }
  BrowserWindowInterface* browser5() { return browser5_; }

  TestTabSearchPageHandler* handler() { return handler_.get(); }
  void reset_handler() { handler_.reset(); }

  // Calls `SwitchToTab()` for the tab at `index` in `browser`.
  void SwitchToTabAt(BrowserWindowInterface* browser, int index) {
    SwitchToTabInBrowser(handler(), browser, index);
  }
  void FireTimer() { handler_->mock_debounce_timer()->Fire(); }
  bool IsTimerRunning() { return handler_->mock_debounce_timer()->IsRunning(); }

  void WaitForTabGroupSyncServiceInitialized() {
    tab_groups::TabGroupSyncService* tab_group_service_1 =
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile1());
    auto observer_1 =
        std::make_unique<tab_groups::TabGroupSyncServiceInitializedObserver>(
            tab_group_service_1);
    ASSERT_TRUE(observer_1->Wait());

#if !BUILDFLAG(IS_CHROMEOS)
    tab_groups::TabGroupSyncService* tab_group_service_2 =
        tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile2());
    auto observer_2 =
        std::make_unique<tab_groups::TabGroupSyncServiceInitializedObserver>(
            tab_group_service_2);
    ASSERT_TRUE(observer_2->Wait());
#endif
  }

 protected:
  BrowserWindowInterface* CreateBrowserForTest(
      Profile* profile,
      BrowserWindowInterface::Type type) {
    BrowserWindowCreateParams params(type, profile, /*from_user_gesture=*/true);
    BrowserWindowInterface* browser =
        CreateBrowserWindowForTesting(std::move(params));
    browser->GetWindow()->Show();
    BrowserUiController::From(browser)->set_update_ui_immediately_for_testing();
    return browser;
  }

  void AddTabWithTitle(BrowserWindowInterface* browser,
                       const GURL& url,
                       const std::string& title) {
    chrome::AddTabAt(browser, url, 0, true);
    content::WebContents* web_contents =
        browser->GetTabStripModel()->GetActiveWebContents();
    content::WaitForLoadStop(web_contents);
    content::TitleWatcher title_watcher(web_contents, base::UTF8ToUTF16(title));
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        base::StringPrintf("document.title = '%s';", title.c_str())));
    ASSERT_EQ(base::UTF8ToUTF16(title), title_watcher.WaitAndGetTitle());
    BrowserUiController::From(browser)->ProcessPendingUIUpdates();
    page_.receiver_.FlushForTesting();
  }

  TabSearchUI* webui_controller() { return webui_controller_.get(); }

  void HideWebContents() {
    web_contents_->WasHidden();
    ASSERT_FALSE(handler_->IsWebContentsVisible());
  }

  virtual bool ShouldCreateDefaultHandler() const { return true; }

  void CreateHandlerForWebContents(content::WebContents* contents) {
    web_ui_.set_web_contents(contents);
    webui_controller_ = std::make_unique<TabSearchUI>(web_ui());
    handler_ = std::make_unique<TestTabSearchPageHandler>(
        page_.BindAndGetRemote(), web_ui(), webui_controller_.get());
    EXPECT_CALL(page_, HostWindowChanged()).Times(testing::AnyNumber());
    EXPECT_CALL(page_, TabsChanged(_)).Times(testing::AnyNumber());
    EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
    EXPECT_CALL(page_, TabsRemoved(_)).Times(testing::AnyNumber());
    EXPECT_CALL(page_, TabUnsplit()).Times(testing::AnyNumber());
  }

 protected:
  testing::StrictMock<MockPage> page_;

  std::unique_ptr<content::WebContents> web_contents_;
  GURL tab_url1_;
  GURL tab_url2_;
  GURL tab_url3_;
  GURL tab_url4_;
  GURL tab_url5_;
  GURL tab_url6_;
  raw_ptr<Profile> profile2_ = nullptr;
  raw_ptr<BrowserWindowInterface> browser2_ = nullptr;
  raw_ptr<BrowserWindowInterface> browser3_ = nullptr;
  raw_ptr<BrowserWindowInterface> browser4_ = nullptr;
  raw_ptr<BrowserWindowInterface> browser5_ = nullptr;

 private:
  content::TestWebUI web_ui_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<TestTabSearchPageHandler> handler_;
  std::unique_ptr<TabSearchUI> webui_controller_;
};

INSTANTIATE_TEST_SUITE_P(All, TabSearchPageHandlerTest, testing::Bool());

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, GetTabs) {
  // Browser3 and browser4 are using different profiles, browser5 is not a
  // normal type browser, thus their tabs should not be accessible.
  AddTabWithTitle(browser5(), tab_url6_, kTabName6);
#if !BUILDFLAG(IS_CHROMEOS)
  AddTabWithTitle(browser4(), tab_url5_, kTabName5);
#endif
  AddTabWithTitle(browser3(), tab_url4_, kTabName4);
  AddTabWithTitle(browser2(), tab_url3_, kTabName3);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);

  ClearSetupExpectations();

  EXPECT_CALL(page_, TabsChanged(_)).Times(1);
  AllowFaviconUpdates();
  EXPECT_CALL(page_, TabsRemoved(_)).Times(0);
  handler()->mock_debounce_timer()->Fire();

  int32_t tab_id2 = 0;
  int32_t tab_id3 = 0;

  // Get Tabs.
  tab_search::mojom::PageHandler::GetProfileDataCallback callback1 =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            ASSERT_EQ(2u, profile_tabs->windows.size());
            const tab_search::mojom::Window* host_window = nullptr;
            const tab_search::mojom::Window* other_window = nullptr;
            for (const auto& window : profile_tabs->windows) {
              if (window->is_host_window) {
                host_window = window.get();
              } else {
                other_window = window.get();
              }
            }
            ASSERT_TRUE(host_window);
            ASSERT_TRUE(other_window);

            ASSERT_EQ(3u, host_window->tabs.size());
            auto* tab1 = host_window->tabs[0].get();
            ExpectNewTab(tab1, tab_url1_.spec(), kTabName1);
            ASSERT_TRUE(tab1->active);

            auto* tab2 = host_window->tabs[1].get();
            ExpectNewTab(tab2, tab_url2_.spec(), kTabName2);
            ASSERT_FALSE(tab2->active);

            ASSERT_EQ(1u, other_window->tabs.size());
            auto* tab3 = other_window->tabs[0].get();
            ExpectNewTab(tab3, tab_url3_.spec(), kTabName3);
            ASSERT_TRUE(tab3->active);

            tab_id2 = tab2->tab_id;
            tab_id3 = tab3->tab_id;
          });
  handler()->GetProfileData(std::move(callback1));

  // Switch to 2nd tab.
  auto switch_to_tab_info = tab_search::mojom::SwitchToTabInfo::New();
  switch_to_tab_info->tab_id = tab_id2;
  handler()->SwitchToTab(std::move(switch_to_tab_info), base::DoNothing());
  ASSERT_TRUE(WaitForActiveTab(browser1(), tab_url2_));

  // Get Tabs again to verify tab switch.
  tab_search::mojom::PageHandler::GetProfileDataCallback callback2 =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            ExpectProfileTabs(profile_tabs.get());
          });
  handler()->GetProfileData(std::move(callback2));

  // Switch to 3rd tab.
  switch_to_tab_info = tab_search::mojom::SwitchToTabInfo::New();
  switch_to_tab_info->tab_id = tab_id3;
  handler()->SwitchToTab(std::move(switch_to_tab_info), base::DoNothing());
  ASSERT_TRUE(WaitForActiveTab(browser2(), tab_url3_));

  // Get Tabs again to verify tab switch.
  tab_search::mojom::PageHandler::GetProfileDataCallback callback3 =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            ExpectProfileTabs(profile_tabs.get());
          });
  handler()->GetProfileData(std::move(callback3));
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       TabActivationChangedByInteraction) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  ClearSetupExpectations();

  AllowFaviconUpdates();
  EXPECT_CALL(page_, TabsRemoved(_)).Times(0);

  base::TimeTicks tab1_ticks;
  base::TimeTicks tab2_ticks;

  // Get initial last active time ticks.
  tab_search::mojom::PageHandler::GetProfileDataCallback callback1 =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            ASSERT_EQ(2u, profile_tabs->windows.size());
            const tab_search::mojom::Window* host_window = nullptr;
            for (const auto& window : profile_tabs->windows) {
              if (window->is_host_window) {
                host_window = window.get();
                break;
              }
            }
            ASSERT_TRUE(host_window);
            ASSERT_EQ(3u, host_window->tabs.size());
            // Tabs are in index order: ?2 (index 0), ?1 (index 1), about:blank
            // (index 2)
            tab1_ticks = host_window->tabs[0]->last_active_time_ticks;
            tab2_ticks = host_window->tabs[1]->last_active_time_ticks;
          });
  handler()->GetProfileData(std::move(callback1));

  // Simulate interaction with the first tab (which is at index 0: ?2).
  browser1()->tab_strip_model()->GetWebContentsAt(0)->Copy();

  // Get last active time ticks again and verify.
  tab_search::mojom::PageHandler::GetProfileDataCallback callback2 =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            ASSERT_EQ(2u, profile_tabs->windows.size());
            const tab_search::mojom::Window* host_window = nullptr;
            for (const auto& window : profile_tabs->windows) {
              if (window->is_host_window) {
                host_window = window.get();
                break;
              }
            }
            ASSERT_TRUE(host_window);
            ASSERT_EQ(3u, host_window->tabs.size());
            base::TimeTicks new_tab1_ticks =
                host_window->tabs[0]->last_active_time_ticks;
            base::TimeTicks new_tab2_ticks =
                host_window->tabs[1]->last_active_time_ticks;
            EXPECT_GT(new_tab1_ticks, tab1_ticks);
            EXPECT_EQ(new_tab2_ticks, tab2_ticks);
          });
  handler()->GetProfileData(std::move(callback2));
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, TabsAndGroups) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  // Prevent showing the deletion dialog so this test can verify ProfileData
  // and recently closed tabs without dialog interception.
  if (auto* dialog_controller =
          tab_groups::DeletionDialogController::From(browser1())) {
    dialog_controller->SetPrefsPreventShowingDialogForTesting(true);
  }

  // Add tabs to a browser.
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  TabStripModel* tab_strip_model = browser1()->tab_strip_model();

  // Associate a tab to a given tab group.
  tab_groups::TabGroupId group1 = tab_strip_model->AddToNewGroup({0});

  std::u16string sample_title = u"Sample title";
  const tab_groups::TabGroupColorId sample_color =
      tab_groups::TabGroupColorId::kGrey;
  tab_groups::TabGroupVisualData visual_data1(sample_title, sample_color);
  tab_strip_model->ChangeTabGroupVisuals(group1, visual_data1);

  // Get Tabs and Tab Group details.
  tab_search::mojom::PageHandler::GetProfileDataCallback callback1 =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            ASSERT_EQ(2u, profile_tabs->windows.size());
            const tab_search::mojom::Window* host_window = nullptr;
            for (const auto& window : profile_tabs->windows) {
              if (window->is_host_window) {
                host_window = window.get();
                break;
              }
            }
            ASSERT_TRUE(host_window);
            ASSERT_EQ(3u, host_window->tabs.size());

            ASSERT_EQ(1u, profile_tabs->tab_groups.size());
            auto* tab_group = profile_tabs->tab_groups[0].get();
            ASSERT_EQ(sample_color, tab_group->color);
            ASSERT_EQ(base::UTF16ToUTF8(sample_title), tab_group->title);
          });
  handler()->GetProfileData(std::move(callback1));

  ClearSetupExpectations();

  EXPECT_CALL(page_, TabsRemoved(_)).Times(1);
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());

  // Close a group's tab.
  const int tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return browser1()->tab_strip_model()->count() == 2; }));

  // Assert the closed tab's data is correct in ProfileData.
  tab_search::mojom::PageHandler::GetProfileDataCallback callback2 =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            ASSERT_EQ(2u, profile_tabs->windows.size());
            const tab_search::mojom::Window* host_window = nullptr;
            for (const auto& window : profile_tabs->windows) {
              if (window->is_host_window) {
                host_window = window.get();
                break;
              }
            }
            ASSERT_TRUE(host_window);
            ASSERT_EQ(2u, host_window->tabs.size());

            auto& tab_groups = profile_tabs->tab_groups;
            ASSERT_EQ(1u, tab_groups.size());
            tab_search::mojom::TabGroup* tab_group = tab_groups[0].get();
            ASSERT_EQ(sample_color, tab_group->color);
            ASSERT_EQ(base::UTF16ToUTF8(sample_title), tab_group->title);

            auto& recently_closed_tabs = profile_tabs->recently_closed_tabs;
            ASSERT_EQ(1u, recently_closed_tabs.size());
            tab_search::mojom::RecentlyClosedTab* tab =
                recently_closed_tabs[0].get();
            ExpectRecentlyClosedTab(tab, tab_url2_.spec(), kTabName2);
            ASSERT_TRUE(tab->group_id);
            ASSERT_EQ(tab_group->id, tab->group_id);
          });
  handler()->GetProfileData(std::move(callback2));
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CloseLastTabInGroupWithDeletionDialog_Ok) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  tab_groups::DeletionDialogController* dialog_controller =
      tab_groups::DeletionDialogController::From(browser1());
  ASSERT_TRUE(dialog_controller);

  // Add tabs to browser1.
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  TabStripModel* tab_strip_model = browser1()->tab_strip_model();
  ASSERT_EQ(3, tab_strip_model->count());

  // Associate tab at index 0 to a tab group.
  tab_strip_model->AddToNewGroup({0});

  ClearSetupExpectations();

  EXPECT_CALL(page_, TabsRemoved(_)).Times(1);
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());

  // Close the group's only tab via tab search.
  const int tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id);

  // The tab deletion dialog should be shown, and the tab should not be closed
  // yet.
  EXPECT_TRUE(dialog_controller->IsShowingDialog());
  EXPECT_EQ(3, browser1()->tab_strip_model()->count());

  // Confirm deletion in the dialog.
  dialog_controller->SimulateOkButtonForTesting();

  // The dialog should be dismissed and the tab should be closed.
  EXPECT_FALSE(dialog_controller->IsShowingDialog());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return browser1()->tab_strip_model()->count() == 2; }));
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CloseLastTabInGroupWithDeletionDialog_Cancel) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  tab_groups::DeletionDialogController* dialog_controller =
      tab_groups::DeletionDialogController::From(browser1());
  ASSERT_TRUE(dialog_controller);

  // Add tabs to browser1.
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  TabStripModel* tab_strip_model = browser1()->tab_strip_model();
  ASSERT_EQ(3, tab_strip_model->count());

  // Associate tab at index 0 to a tab group.
  tab_strip_model->AddToNewGroup({0});

  ClearSetupExpectations();

  // Closing the tab should not succeed, so no tabs are removed.
  EXPECT_CALL(page_, TabsRemoved(_)).Times(0);
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());

  // Attempt to close the group's only tab via tab search.
  const int tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id);

  // The tab deletion dialog should be shown, and the tab should not be closed.
  EXPECT_TRUE(dialog_controller->IsShowingDialog());
  EXPECT_EQ(3, browser1()->tab_strip_model()->count());

  // Cancel deletion in the dialog.
  dialog_controller->SimulateCancelButtonForTesting();

  // The dialog should be dismissed, and the tab should remain in the strip.
  EXPECT_FALSE(dialog_controller->IsShowingDialog());
  EXPECT_EQ(3, browser1()->tab_strip_model()->count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, MediaTabsTest) {
  AddTabWithTitle(browser(), tab_url1_, kTabName1);
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  LOG(INFO) << "MediaTabsTest: browser profile matches handler profile: "
            << (browser()->GetProfile() == profile1());
  LOG(INFO) << "MediaTabsTest: browser type: "
            << static_cast<int>(browser()->GetType());
  LOG(INFO) << "MediaTabsTest: has committed entry: "
            << (web_contents->GetController().GetLastCommittedEntry() !=
                nullptr);
  if (web_contents->GetController().GetLastCommittedEntry()) {
    LOG(INFO) << "MediaTabsTest: committed URL: "
              << web_contents->GetController()
                     .GetLastCommittedEntry()
                     ->GetURL()
                     .spec();
  }

  RecentlyAudibleHelper* audible_helper =
      RecentlyAudibleHelper::FromWebContents(web_contents);
  ASSERT_TRUE(audible_helper);
  audible_helper->SetCurrentlyAudibleForTesting();

  tab_search::mojom::PageHandler::GetProfileDataCallback callback =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            LOG(INFO) << "MediaTabsTest: Callback invoked";
            LOG(INFO) << "MediaTabsTest: Windows count: "
                      << profile_tabs->windows.size();
            tab_search::mojom::Window* host_window = nullptr;
            for (const auto& window : profile_tabs->windows) {
              if (window->is_host_window) {
                host_window = window.get();
                break;
              }
            }
            ASSERT_TRUE(host_window);
            LOG(INFO) << "MediaTabsTest: Host window tabs count: "
                      << host_window->tabs.size();
            for (size_t i = 0; i < host_window->tabs.size(); ++i) {
              LOG(INFO) << "MediaTabsTest: Tab " << i
                        << " URL: " << host_window->tabs[i]->url.spec();
            }
            ASSERT_FALSE(host_window->tabs.empty());
            auto* tab1 = host_window->tabs[0].get();
            ASSERT_FALSE(tab1->alert_states.empty());
            EXPECT_EQ(tabs::TabAlert::kAudioPlaying, tab1->alert_states[0]);
          });
  handler()->GetProfileData(std::move(callback));

  EXPECT_CALL(page_, TabsRemoved(_)).Times(0);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, RecentlyClosedTabGroup) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  // Add tabs to a browser.
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  TabStripModel* tab_strip_model = browser1()->tab_strip_model();

  // Associate a tab to a given tab group.
  tab_groups::TabGroupId group1 = tab_strip_model->AddToNewGroup({0});

  std::u16string sample_title = u"Sample title";
  const tab_groups::TabGroupColorId sample_color =
      tab_groups::TabGroupColorId::kGrey;
  tab_groups::TabGroupVisualData visual_data1(sample_title, sample_color);
  tab_strip_model->ChangeTabGroupVisuals(group1, visual_data1);

  ClearSetupExpectations();

  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  EXPECT_CALL(page_, TabsRemoved(_)).Times(1);

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());

  // Close a group and its tabs.
  tab_strip_model->CloseAllTabsInGroup(group1);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() == 1u; }));

  // Assert the closed tab group and tab data is correct in ProfileData.
  base::test::TestFuture<tab_search::mojom::ProfileDataPtr> future;
  handler()->GetProfileData(future.GetCallback());
  tab_search::mojom::ProfileDataPtr profile_tabs = future.Take();

  ASSERT_EQ(2u, profile_tabs->windows.size());
  const tab_search::mojom::Window* host_window = nullptr;
  for (const auto& window : profile_tabs->windows) {
    if (window->is_host_window) {
      host_window = window.get();
      break;
    }
  }
  ASSERT_TRUE(host_window);
  ASSERT_EQ(2u, host_window->tabs.size());

  ASSERT_EQ(1u, profile_tabs->tab_groups.size());

  auto& recently_closed_tab_groups = profile_tabs->recently_closed_tab_groups;
  ASSERT_EQ(1u, recently_closed_tab_groups.size());
  tab_search::mojom::RecentlyClosedTabGroup* tab_group =
      recently_closed_tab_groups[0].get();
  ASSERT_EQ(sample_color, tab_group->color);
  ASSERT_EQ(base::UTF16ToUTF8(sample_title), tab_group->title);

  auto& recently_closed_tabs = profile_tabs->recently_closed_tabs;
  ASSERT_EQ(1u, recently_closed_tabs.size());
  tab_search::mojom::RecentlyClosedTab* tab = recently_closed_tabs[0].get();
  ExpectRecentlyClosedTab(tab, tab_url2_.spec(), kTabName2);
  ASSERT_TRUE(tab->group_id);
  ASSERT_EQ(tab_group->id, tab->group_id);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       ClosingTabGroupNotifiesTabsChanged) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  TabStripModel* tab_strip_model = browser1()->tab_strip_model();
  tab_groups::TabGroupId group = tab_strip_model->AddToNewGroup({0});
  FireTimer();
  ClearSetupExpectations();
  ASSERT_FALSE(IsTimerRunning());

  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  EXPECT_CALL(page_, TabsRemoved(_)).Times(1);
  EXPECT_CALL(
      page_,
      TabsChanged(Truly([](const tab_search::mojom::ProfileDataPtr& data) {
        return data->recently_closed_tab_groups.size() == 1u;
      })))
      .Times(1);

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());
  tab_strip_model->CloseAllTabsInGroup(group);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() == 1u; }));
  page_.receiver_.FlushForTesting();

  ASSERT_TRUE(IsTimerRunning());
  FireTimer();
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       ClosingSplitViewNotifiesTabsChanged) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  TabStripModel* tab_strip_model = browser1()->tab_strip_model();
  tab_strip_model->AddToNewSplit(
      {1},
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kStacked, 0.5),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_TRUE(tab_strip_model->GetTabAtIndex(0)->GetSplit().has_value());
  ASSERT_TRUE(tab_strip_model->GetTabAtIndex(1)->GetSplit().has_value());
  FireTimer();
  ClearSetupExpectations();
  ASSERT_FALSE(IsTimerRunning());

  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  EXPECT_CALL(page_, TabsRemoved(_)).Times(testing::AtLeast(1));
  EXPECT_CALL(
      page_,
      TabsChanged(Truly([](const tab_search::mojom::ProfileDataPtr& data) {
        return data->recently_closed_split_views.size() == 1u;
      })))
      .Times(1);

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());
  tab_strip_model->CloseSelectedTabs();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() == 1u; }));
  page_.receiver_.FlushForTesting();

  ASSERT_TRUE(IsTimerRunning());
  FireTimer();
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       ClosingTabGroupDoesNotNotifyWhenWebUIIsHidden) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  TabStripModel* tab_strip_model = browser1()->tab_strip_model();
  tab_groups::TabGroupId group = tab_strip_model->AddToNewGroup({0});
  FireTimer();
  HideWebContents();
  ClearSetupExpectations();
  ASSERT_FALSE(IsTimerRunning());

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());
  tab_strip_model->CloseAllTabsInGroup(group);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() == 1u; }));
  page_.receiver_.FlushForTesting();

  EXPECT_FALSE(IsTimerRunning());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       RecentlyClosedWindowWithGroupTabs) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  // Add tabs to browser windows.
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  AddTabWithTitle(browser2(), tab_url3_, kTabName3);
  AddTabWithTitle(browser2(), tab_url4_, kTabName4);

  // Associate a tab to a given tab group.
  TabStripModel* tab_strip_model = browser1()->tab_strip_model();
  tab_groups::TabGroupId group1 = tab_strip_model->AddToNewGroup({0});

  std::u16string sample_title = u"Sample title";
  const tab_groups::TabGroupColorId sample_color =
      tab_groups::TabGroupColorId::kGrey;
  tab_groups::TabGroupVisualData visual_data1(sample_title, sample_color);
  tab_strip_model->ChangeTabGroupVisuals(group1, visual_data1);

  ClearSetupExpectations();

  EXPECT_CALL(page_, TabsRemoved(_)).Times(1);
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  EXPECT_CALL(page_, HostWindowChanged()).Times(testing::AnyNumber());

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());

  // Close the tabs associated with a browser.
  browser1()->tab_strip_model()->CloseAllTabs();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() >= 2u; }));

  // Assert that the tabs that were in groups in the closed window contain the
  // associated group data necessary to render properly.
  base::test::TestFuture<tab_search::mojom::ProfileDataPtr> future;
  handler()->GetProfileData(future.GetCallback());
  tab_search::mojom::ProfileDataPtr profile_tabs = future.Take();

  ASSERT_EQ(1u, profile_tabs->windows.size());
  auto* window2 = profile_tabs->windows[0].get();
  ASSERT_EQ(2u, window2->tabs.size());

  ASSERT_EQ(1u, profile_tabs->tab_groups.size());
  tab_search::mojom::TabGroup* tab_group = profile_tabs->tab_groups[0].get();
  ASSERT_EQ(sample_color, tab_group->color);
  ASSERT_EQ(base::UTF16ToUTF8(sample_title), tab_group->title);

  ASSERT_EQ(0u, profile_tabs->recently_closed_tab_groups.size());

  auto& recently_closed_tabs = profile_tabs->recently_closed_tabs;
  ASSERT_EQ(3u, recently_closed_tabs.size());
  const tab_search::mojom::RecentlyClosedTab* target_tab = nullptr;
  for (const auto& tab : recently_closed_tabs) {
    if (tab->url == tab_url2_) {
      target_tab = tab.get();
      break;
    }
  }
  ASSERT_TRUE(target_tab);
  ExpectRecentlyClosedTab(target_tab, tab_url2_.spec(), kTabName2);
  ASSERT_TRUE(target_tab->group_id);
  ASSERT_EQ(tab_group->id, target_tab->group_id);
}

// Ensure that repeated tab model changes do not result in repeated calls to
// TabsChanged() and TabsChanged() is only called when the page handler's
// timer fires.
IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, TabsChanged) {
  webui::SetBrowserWindowInterface(web_contents_.get(), nullptr);
  browser1()->tab_strip_model()->AppendWebContents(std::move(web_contents_),
                                                   true);
  ASSERT_TRUE(IsTimerRunning());

  EXPECT_CALL(page_, TabsChanged(_)).Times(3);
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  EXPECT_CALL(page_, TabsRemoved(_)).Times(1);

  FireTimer();  // Call 1.
  ASSERT_FALSE(IsTimerRunning());

  // Add 2 tabs in browser1 in background.
  chrome::AddTabAt(browser1(), tab_url1_, 0, false);
  ASSERT_TRUE(IsTimerRunning());
  chrome::AddTabAt(browser1(), tab_url2_, 0, false);
  ASSERT_TRUE(IsTimerRunning());
  FireTimer();  // Call 2.
  ASSERT_FALSE(IsTimerRunning());

  // Add 1 tab in browser2.
  AddTabWithTitle(browser2(), tab_url3_, kTabName3);
  ASSERT_TRUE(IsTimerRunning());
  FireTimer();  // Call 3.
  ASSERT_FALSE(IsTimerRunning());

  // Close a tab in browser 1.
  browser1()->tab_strip_model()->CloseWebContentsAt(
      0, TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return browser1()->tab_strip_model()->count() == 3; }));
  EXPECT_FALSE(IsTimerRunning());
}

// Assert that no browser -> renderer messages are sent when the WebUI is not
// visible.
IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       EventsDoNotPropagatedWhenWebUIIsHidden) {
  HideWebContents();
  ClearSetupExpectations();
  EXPECT_CALL(page_, TabsChanged(_)).Times(0);
  EXPECT_CALL(page_, TabUpdated(_)).Times(0);
  EXPECT_CALL(page_, TabsRemoved(_)).Times(0);
  FireTimer();

  // Inserting tabs should not cause the debounce timer to start running.
  ASSERT_FALSE(IsTimerRunning());
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  ASSERT_FALSE(IsTimerRunning());

  // Adding the following tab would usually trigger TabUpdated() for the first
  // tab since the tab index will change from 0 to 1
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  // Closing a tab would usually result in a call to TabsRemoved().
  browser1()->tab_strip_model()->CloseWebContentsAt(
      0, TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
}

// Ensure that tab model changes in a browser with a different profile
// will not call TabsChanged().
IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, TabsNotChanged) {
  ClearSetupExpectations();
  EXPECT_CALL(page_, TabsChanged(_)).Times(1);
  AllowFaviconUpdates();
  EXPECT_CALL(page_, TabUpdated(Truly([&](const auto& info) {
                const tabs::TabInterface* const tab =
                    tabs::TabHandle(info->tab->tab_id).Get();
                return tab && tab->GetBrowserWindowInterface()->GetProfile() !=
                                  profile1();
              })))
      .Times(0);
  FireTimer();  // Will call TabsChanged().
  ASSERT_FALSE(IsTimerRunning());
  AddTabWithTitle(browser3(), tab_url1_,
                  kTabName1);  // Will not kick off timer.
  ASSERT_FALSE(IsTimerRunning());
#if !BUILDFLAG(IS_CHROMEOS)
  AddTabWithTitle(browser4(), tab_url2_,
                  kTabName2);  // Will not kick off timer.
  ASSERT_FALSE(IsTimerRunning());
#endif
}

// Verify tab update event is called correctly with data
IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, TabUpdated) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);

  ClearSetupExpectations();

  const std::string updated_title = "Updated Tab 1";
  EXPECT_CALL(page_, TabsChanged(_)).Times(1);
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  EXPECT_CALL(
      page_,
      TabUpdated(Truly(
          [this, updated_title](
              const tab_search::mojom::TabUpdateInfoPtr& tab_update_info) {
            const tab_search::mojom::TabPtr& tab = tab_update_info->tab;
            if (tab->url == this->tab_url1_.spec()) {
              ExpectNewTab(tab.get(), this->tab_url1_.spec(), updated_title);
              return true;
            }
            return false;
          })))
      .Times(1);
  EXPECT_CALL(page_, TabsRemoved(_)).Times(0);

  content::WebContents* web_contents =
      browser1()->GetTabStripModel()->GetActiveWebContents();
  content::TitleWatcher title_watcher(web_contents,
                                      base::UTF8ToUTF16(updated_title));
  ASSERT_TRUE(content::ExecJs(
      web_contents,
      base::StringPrintf("document.title = '%s';", updated_title.c_str())));
  ASSERT_EQ(base::UTF8ToUTF16(updated_title), title_watcher.WaitAndGetTitle());
  BrowserUiController::From(browser1())->ProcessPendingUIUpdates();
  page_.receiver_.FlushForTesting();

  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  FireTimer();
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, CloseTab) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser2(), tab_url2_, kTabName2);
  AddTabWithTitle(browser2(), tab_url2_, kTabName2);
  ASSERT_EQ(2, browser1()->tab_strip_model()->count());
  ASSERT_EQ(2, browser2()->tab_strip_model()->count());

  ClearSetupExpectations();

  const int tab_id =
      browser2()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  EXPECT_CALL(
      page_,
      TabsRemoved(Truly(
          [this, tab_id](const tab_search::mojom::TabsRemovedInfoPtr& info) {
            if (info->tab_ids.size() != 1u || info->tab_ids[0] != tab_id ||
                info->recently_closed_tabs.size() != 1u) {
              return false;
            }
            ExpectRecentlyClosedTab(info->recently_closed_tabs[0].get(),
                                    this->tab_url2_.spec(), kTabName2);
            return true;
          })))
      .Times(1);
  handler()->CloseTab(tab_id);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return browser2()->tab_strip_model()->count() == 1; }));
  page_.receiver_.FlushForTesting();
  ASSERT_EQ(2, browser1()->tab_strip_model()->count());
  ASSERT_EQ(1, browser2()->tab_strip_model()->count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, RecentlyClosedTab) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  AddTabWithTitle(browser2(), tab_url3_, kTabName3);
  AddTabWithTitle(browser2(), tab_url4_, kTabName4);
  AddTabWithTitle(browser3(), tab_url5_, kTabName5);

  ClearSetupExpectations();

  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  EXPECT_CALL(page_, TabsRemoved(_)).Times(2);

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());

  const int tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() >= 1u; }));

  browser2()->tab_strip_model()->CloseAllTabs();
  browser2_ = nullptr;
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() >= 3u; }));

  // Browser 3 is incognito so does not show up in TabsRemoved.
  BrowserWindowInterface* browser3_interface = browser3_;
  browser3()->tab_strip_model()->CloseAllTabs();
  browser3_ = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    const auto& browsers = GetAllBrowserWindowInterfaces();
    return std::find(browsers.begin(), browsers.end(), browser3_interface) ==
           browsers.end();
  }));

  base::test::TestFuture<tab_search::mojom::ProfileDataPtr> future;
  handler()->GetProfileData(future.GetCallback());
  tab_search::mojom::ProfileDataPtr profile_tabs = future.Take();

  auto& tabs = profile_tabs->recently_closed_tabs;
  ASSERT_EQ(3u, tabs.size());
  ExpectRecentlyClosedTab(tabs[0].get(), tab_url4_.spec(), kTabName4);
  ExpectRecentlyClosedTab(tabs[1].get(), tab_url3_.spec(), kTabName3);
  ExpectRecentlyClosedTab(tabs[2].get(), tab_url2_.spec(), kTabName2);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, OpenRecentlyClosedTab) {
  const GURL tab_url1("data:text/html,<title>Tab 1</title>");
  const GURL tab_url2("data:text/html,<title>Tab 2</title>");
  AddTabWithTitle(browser1(), tab_url1, kTabName1);
  AddTabWithTitle(browser1(), tab_url2, kTabName2);

  ClearSetupExpectations();

  EXPECT_CALL(page_, TabsRemoved(_)).Times(1);
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());

  int tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() >= 1u; }));

  base::test::TestFuture<tab_search::mojom::ProfileDataPtr> future1;
  handler()->GetProfileData(future1.GetCallback());
  tab_search::mojom::ProfileDataPtr profile_tabs1 = future1.Take();

  const tab_search::mojom::Window* host_window1 = nullptr;
  for (const auto& window : profile_tabs1->windows) {
    if (window->is_host_window) {
      host_window1 = window.get();
      break;
    }
  }
  ASSERT_TRUE(host_window1);
  ASSERT_EQ(2u, host_window1->tabs.size());
  const tab_search::mojom::Tab* target_tab = nullptr;
  for (const auto& tab : host_window1->tabs) {
    if (tab->url == tab_url1) {
      target_tab = tab.get();
      break;
    }
  }
  ASSERT_TRUE(target_tab);
  ExpectNewTab(target_tab, tab_url1.spec(), kTabName1);

  auto& recently_closed_tabs1 = profile_tabs1->recently_closed_tabs;
  ASSERT_EQ(1u, recently_closed_tabs1.size());
  ExpectRecentlyClosedTab(recently_closed_tabs1[0].get(), tab_url2.spec(),
                          kTabName2);
  int32_t restore_id = recently_closed_tabs1[0]->tab_id;

  EXPECT_CALL(page_, TabsRemoved(_)).Times(0);
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());

  std::vector<content::WebContents*> typical_contents;
  for (int i = 0; i < browser1()->tab_strip_model()->count(); ++i) {
    typical_contents.push_back(
        browser1()->tab_strip_model()->GetWebContentsAt(i));
  }

  handler()->OpenRecentlyClosedEntry(restore_id, base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return browser1()->tab_strip_model()->count() == 3; }));

  content::WebContents* restored_contents = nullptr;
  for (int i = 0; i < browser1()->tab_strip_model()->count(); ++i) {
    content::WebContents* wc =
        browser1()->tab_strip_model()->GetWebContentsAt(i);
    if (std::find(typical_contents.begin(), typical_contents.end(), wc) ==
        typical_contents.end()) {
      restored_contents = wc;
      break;
    }
  }
  ASSERT_TRUE(restored_contents);
  content::WaitForLoadStop(restored_contents);
  content::TitleWatcher title_watcher(restored_contents, u"Tab 2");
  ASSERT_EQ(u"Tab 2", title_watcher.WaitAndGetTitle());

  base::test::TestFuture<tab_search::mojom::ProfileDataPtr> future2;
  handler()->GetProfileData(future2.GetCallback());
  tab_search::mojom::ProfileDataPtr profile_tabs2 = future2.Take();

  const tab_search::mojom::Window* host_window2 = nullptr;
  for (const auto& window : profile_tabs2->windows) {
    if (window->is_host_window) {
      host_window2 = window.get();
      break;
    }
  }
  ASSERT_TRUE(host_window2);
  ASSERT_EQ(3u, host_window2->tabs.size());
  const tab_search::mojom::Tab* tab1 = nullptr;
  const tab_search::mojom::Tab* tab2 = nullptr;
  for (const auto& tab : host_window2->tabs) {
    if (tab->url == tab_url1) {
      tab1 = tab.get();
    } else if (tab->url == tab_url2) {
      tab2 = tab.get();
    }
  }
  ASSERT_TRUE(tab1);
  ASSERT_TRUE(tab2);
  ExpectNewTab(tab1, tab_url1.spec(), kTabName1);
  ExpectNewTab(tab2, tab_url2.spec(), kTabName2);

  auto& recently_closed_tabs2 = profile_tabs2->recently_closed_tabs;
  ASSERT_EQ(0u, recently_closed_tabs2.size());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       RecentlyClosedTabsHaveNoRepeatedURLEntry) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);

  ClearSetupExpectations();

  EXPECT_CALL(page_, TabsRemoved(_)).Times(1);
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  EXPECT_CALL(page_, HostWindowChanged()).Times(testing::AnyNumber());

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());

  browser1()->tab_strip_model()->CloseAllTabs();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() >= 2u; }));

  base::test::TestFuture<tab_search::mojom::ProfileDataPtr> future;
  handler()->GetProfileData(future.GetCallback());
  tab_search::mojom::ProfileDataPtr profile_tabs = future.Take();

  auto& recently_closed_tabs = profile_tabs->recently_closed_tabs;
  ASSERT_EQ(2u, recently_closed_tabs.size());
  const tab_search::mojom::RecentlyClosedTab* target_tab = nullptr;
  for (const auto& tab : recently_closed_tabs) {
    if (tab->url == tab_url1_) {
      target_tab = tab.get();
      break;
    }
  }
  ASSERT_TRUE(target_tab);
  ExpectRecentlyClosedTab(target_tab, tab_url1_.spec(), kTabName1);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       RecentlyClosedTabGroupsHaveNoRepeatedURLEntries) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  // Add tabs to a browser.
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser2(), tab_url1_, kTabName1);
  AddTabWithTitle(browser2(), tab_url1_, kTabName1);

  // Associate tabs to a given tab group.
  TabStripModel* tab_strip_model = browser1()->tab_strip_model();
  tab_groups::TabGroupId group1 = tab_strip_model->AddToNewGroup({0, 1});

  std::u16string sample_title = u"Sample title";
  const tab_groups::TabGroupColorId sample_color =
      tab_groups::TabGroupColorId::kGrey;
  tab_groups::TabGroupVisualData visual_data1(sample_title, sample_color);
  tab_strip_model->ChangeTabGroupVisuals(group1, visual_data1);

  ClearSetupExpectations();

  EXPECT_CALL(page_, TabsRemoved(_)).Times(2);
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  EXPECT_CALL(page_, HostWindowChanged()).Times(testing::AnyNumber());

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());

  browser1()->tab_strip_model()->CloseAllTabs();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() >= 2u; }));

  browser2()->tab_strip_model()->CloseAllTabs();
  browser2_ = nullptr;
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() >= 4u; }));

  base::test::TestFuture<tab_search::mojom::ProfileDataPtr> future;
  handler()->GetProfileData(future.GetCallback());
  tab_search::mojom::ProfileDataPtr profile_tabs = future.Take();

  auto& recently_closed_tabs = profile_tabs->recently_closed_tabs;
  ASSERT_EQ(3u, recently_closed_tabs.size());
  int found_grouped = 0;
  int found_ungrouped = 0;
  for (const auto& tab : recently_closed_tabs) {
    if (tab->url == tab_url1_) {
      if (tab->group_id.has_value()) {
        found_grouped++;
        ExpectRecentlyClosedTab(tab.get(), tab_url1_.spec(), kTabName1);
      } else {
        found_ungrouped++;
        ExpectRecentlyClosedTab(tab.get(), tab_url1_.spec(), kTabName1);
      }
    }
  }
  EXPECT_EQ(1, found_grouped);
  EXPECT_EQ(1, found_ungrouped);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       RecentlyClosedTabEntriesFilterOpenTabUrls) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);

  ClearSetupExpectations();

  EXPECT_CALL(page_, TabsRemoved(_)).Times(1);
  AllowFaviconUpdates();

  const int tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return browser1()->tab_strip_model()->count() == 2; }));

  tab_search::mojom::PageHandler::GetProfileDataCallback callback1 =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            const tab_search::mojom::Window* host_window = nullptr;
            for (const auto& window : profile_tabs->windows) {
              if (window->is_host_window) {
                host_window = window.get();
                break;
              }
            }
            ASSERT_TRUE(host_window);
            ASSERT_EQ(2u, host_window->tabs.size());
            const tab_search::mojom::Tab* target_tab = nullptr;
            for (const auto& tab : host_window->tabs) {
              if (tab->url == tab_url1_) {
                target_tab = tab.get();
                break;
              }
            }
            ASSERT_TRUE(target_tab);
            ExpectNewTab(target_tab, tab_url1_.spec(), kTabName1);
            auto& recently_closed_tabs = profile_tabs->recently_closed_tabs;
            ASSERT_EQ(0u, recently_closed_tabs.size());
          });
  handler()->GetProfileData(std::move(callback1));
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       RecentlyClosedSectionExpandedUserPref) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  ClearSetupExpectations();

  EXPECT_CALL(page_, TabsRemoved(_)).Times(1);
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());

  const int tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return browser1()->tab_strip_model()->count() == 2; }));

  tab_search::mojom::PageHandler::GetProfileDataCallback callback1 =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            const tab_search::mojom::Window* host_window = nullptr;
            for (const auto& window : profile_tabs->windows) {
              if (window->is_host_window) {
                host_window = window.get();
                break;
              }
            }
            ASSERT_TRUE(host_window);
            ASSERT_EQ(2u, host_window->tabs.size());
            const tab_search::mojom::Tab* target_tab = nullptr;
            for (const auto& tab : host_window->tabs) {
              if (tab->url == tab_url1_) {
                target_tab = tab.get();
                break;
              }
            }
            ASSERT_TRUE(target_tab);
            ExpectNewTab(target_tab, tab_url1_.spec(), kTabName1);
            auto& recently_closed_tabs = profile_tabs->recently_closed_tabs;
            ASSERT_EQ(1u, recently_closed_tabs.size());
            ASSERT_TRUE(profile_tabs->recently_closed_section_expanded);
          });
  handler()->GetProfileData(std::move(callback1));

  handler()->SaveRecentlyClosedExpandedPref(false);
  tab_search::mojom::PageHandler::GetProfileDataCallback callback2 =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            ASSERT_FALSE(profile_tabs->recently_closed_section_expanded);
          });
  handler()->GetProfileData(std::move(callback2));
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, RecentlyClosedTabInFuture) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  ClearSetupExpectations();

  EXPECT_CALL(page_, TabsRemoved(_)).Times(1);
  AllowFaviconUpdates();

  int tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return browser1()->tab_strip_model()->count() == 2; }));

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());
  ASSERT_TRUE(tab_restore_service);
  ASSERT_FALSE(tab_restore_service->entries().empty());
  tab_restore_service->entries().front()->timestamp =
      base::Time::Now() + base::Hours(2);

  tab_search::mojom::PageHandler::GetProfileDataCallback callback =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            auto& recently_closed_tabs = profile_tabs->recently_closed_tabs;
            ASSERT_EQ(1u, recently_closed_tabs.size());
            ExpectRecentlyClosedTab(recently_closed_tabs[0].get(),
                                    tab_url2_.spec(), kTabName2);
            EXPECT_FALSE(
                recently_closed_tabs[0]->last_active_elapsed_text.empty());
          });
  handler()->GetProfileData(std::move(callback));
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, ReplaceActiveSplitTab) {
  AddTabWithTitle(browser(), tab_url1_, kTabName1);
  AddTabWithTitle(browser(), tab_url2_, kTabName2);
  AddTabWithTitle(browser(), tab_url3_, kTabName3);
  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  const split_tabs::SplitTabId split_id = tab_strip_model->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  const split_tabs::SplitTabData* split_data =
      tab_strip_model->GetSplitData(split_id);
  const std::vector<tabs::TabInterface*> tabs_in_split = split_data->ListTabs();
  EXPECT_EQ(tabs_in_split.size(), 2u);
  EXPECT_EQ(tab_url3_.spec(), tabs_in_split[0]->GetContents()->GetURL().spec());
  EXPECT_EQ(tab_url2_.spec(), tabs_in_split[1]->GetContents()->GetURL().spec());

  EXPECT_FALSE(tab_strip_model->GetTabAtIndex(2)->IsSplit());

  // Add a tab in another window to verify cross-window replacements are
  // ignored.
  AddTabWithTitle(browser2(), tab_url4_, kTabName4);
  const int32_t other_window_tab_id =
      browser2()->GetTabStripModel()->GetTabAtIndex(0)->GetHandle().raw_value();
  const int32_t already_split_tab_id =
      tabs_in_split[1]->GetHandle().raw_value();

  ClearSetupExpectations();

  AllowFaviconUpdates();
  EXPECT_CALL(page_, TabsRemoved(_)).Times(1);

  // Invalid, already-split, and cross-window replacement tabs should be
  // safely ignored without failing the CHECK.
  handler()->ReplaceActiveSplitTab(-1);
  handler()->ReplaceActiveSplitTab(already_split_tab_id);
  handler()->ReplaceActiveSplitTab(other_window_tab_id);
  const int32_t replacement_tab_id =
      tab_strip_model->GetTabAtIndex(2)->GetHandle().raw_value();
  handler()->ReplaceActiveSplitTab(replacement_tab_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    const split_tabs::SplitTabData* split_data =
        tab_strip_model->GetSplitData(split_id);
    if (!split_data) {
      return false;
    }
    const std::vector<tabs::TabInterface*> tabs_in_split =
        split_data->ListTabs();
    return tabs_in_split.size() == 2u &&
           tabs_in_split[0]->GetContents()->GetURL() == tab_url1_;
  }));

  EXPECT_EQ(3, tab_strip_model->count());

  const split_tabs::SplitTabData* split_data_after_replacement =
      tab_strip_model->GetSplitData(split_id);
  const std::vector<tabs::TabInterface*> tabs_in_split_after_replacement =
      split_data_after_replacement->ListTabs();
  EXPECT_EQ(tabs_in_split_after_replacement.size(), 2u);
  EXPECT_EQ(tab_url1_.spec(),
            tabs_in_split_after_replacement[0]->GetContents()->GetURL().spec());
  EXPECT_EQ(tab_url2_.spec(),
            tabs_in_split_after_replacement[1]->GetContents()->GetURL().spec());
}

class TabSearchPageHandlerSplitTest : public TabSearchPageHandlerTest {
 protected:
  bool ShouldCreateDefaultHandler() const override { return false; }

  split_tabs::SplitTabId CreateSplitTabWithHandler(const GURL& navigate_url) {
    // Add two tabs while leaving the initial tab at index 0 unsplit in the
    // background so split_view/app.ts has an eligible tab and does not
    // auto-redirect to the regular NTP.
    TabStripModel* tab_strip_model = browser1()->tab_strip_model();
    chrome::AddTabAt(browser1(), tab_url1_, -1, true);
    content::WaitForLoadStop(tab_strip_model->GetActiveWebContents());
    chrome::AddTabAt(browser1(), tab_url1_, -1, true);
    content::WaitForLoadStop(tab_strip_model->GetActiveWebContents());

    const split_tabs::SplitTabId split_id = tab_strip_model->AddToNewSplit(
        {1}, split_tabs::SplitTabVisualData(),
        split_tabs::SplitTabCreatedSource::kToolbarButton);

    // Flush the scheduled layout from showing the secondary split pane so its
    // NativeViewHost gets non-empty bounds and marks the WebContents visible.
    views::test::RunScheduledLayout(views::Widget::GetWidgetForNativeWindow(
        browser1()->GetWindow()->GetNativeWindow()));

    EXPECT_TRUE(ui_test_utils::NavigateToURL(browser1(), navigate_url));

    CreateHandlerForWebContents(tab_strip_model->GetActiveWebContents());
    BrowserUiController::From(browser1())->ProcessPendingUIUpdates();
    page_.receiver_.FlushForTesting();
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return handler()->IsWebContentsVisible(); }));
    return split_id;
  }
};

INSTANTIATE_TEST_SUITE_P(All, TabSearchPageHandlerSplitTest, testing::Bool());

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerSplitTest, RemoveSplit_NTP) {
  const split_tabs::SplitTabId split_id =
      CreateSplitTabWithHandler(GURL(chrome::kChromeUISplitViewNewTabPageURL));

  base::RunLoop run_loop;
  EXPECT_CALL(page_, TabUnsplit()).WillOnce([&]() { run_loop.Quit(); });
  browser1()->tab_strip_model()->RemoveSplit(split_id);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerSplitTest,
                       RemoveSplit_NTPWhileHidden) {
  const split_tabs::SplitTabId split_id =
      CreateSplitTabWithHandler(GURL(chrome::kChromeUISplitViewNewTabPageURL));

  web_ui()->GetWebContents()->WasHidden();
  ASSERT_EQ(content::Visibility::HIDDEN,
            web_ui()->GetWebContents()->GetVisibility());

  base::RunLoop run_loop;
  EXPECT_CALL(page_, TabUnsplit()).WillOnce([&]() { run_loop.Quit(); });
  browser1()->tab_strip_model()->RemoveSplit(split_id);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerSplitTest,
                       SplitViewNtpDoesNotEmitTabSearchCujEvents) {
  CreateSplitTabWithHandler(GURL(chrome::kChromeUISplitViewNewTabPageURL));
  base::HistogramTester histogram_tester;
  TabSearchCujEventCounter counter(browser1());

  // Hiding without taking an action exercises `LogCloseMetrics()` with
  // `kNoAction`.
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(0, counter.no_action_count());

  // Re-showing must not re-arm a bubble session or emit a second close metric.
  // Check the histogram before switching tabs, since switching away hides the
  // real Split View NTP WebUI's own `TabSearchPageHandler`.
  handler()->OnVisibilityChanged(content::Visibility::VISIBLE);
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(0, counter.action_count());
  EXPECT_EQ(0, counter.no_action_count());
  histogram_tester.ExpectUniqueSample("Tabs.TabSearch.CloseAction2",
                                      TabSearchCloseAction::kNoAction, 1);

  // Even when a session is explicitly armed, tab-hosted UIs must not emit on
  // direct actions or destruction.
  handler()->BeforeBubbleWidgetShowed();
  // Index 0 is the unsplit background tab.
  SwitchToTabAt(browser1(), 0);
  reset_handler();
  EXPECT_EQ(0, counter.action_count());
  EXPECT_EQ(0, counter.no_action_count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerSplitTest,
                       ClosePartnerTabInSplit_NTP) {
  const split_tabs::SplitTabId split_id =
      CreateSplitTabWithHandler(GURL(chrome::kChromeUISplitViewNewTabPageURL));

  TabStripModel* tab_strip_model = browser1()->tab_strip_model();
  const std::vector<tabs::TabInterface*> split_tabs =
      tab_strip_model->GetSplitData(split_id)->ListTabs();
  ASSERT_EQ(2u, split_tabs.size());
  const int partner_index = tab_strip_model->GetIndexOfTab(
      split_tabs[0]->GetContents() == web_ui()->GetWebContents()
          ? split_tabs[1]
          : split_tabs[0]);

  base::RunLoop run_loop;
  EXPECT_CALL(page_, TabUnsplit()).WillOnce([&]() { run_loop.Quit(); });
  tab_strip_model->CloseWebContentsAt(partner_index, TabCloseTypes::CLOSE_NONE);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerSplitTest, RemoveSplit_OtherPage) {
  const split_tabs::SplitTabId split_id =
      CreateSplitTabWithHandler(GURL(chrome::kChromeUITabSearchURL));

  EXPECT_CALL(page_, TabUnsplit()).Times(0);
  browser1()->tab_strip_model()->RemoveSplit(split_id);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, RecentlyClosedSplitView) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  TabStripModel* tab_strip_model = browser1()->tab_strip_model();

  EXPECT_EQ(3, tab_strip_model->count());
  EXPECT_EQ(0, tab_strip_model->active_index());

  // Create a split view with indices 1 and the active index 0.
  tab_strip_model->AddToNewSplit(
      {1},
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kStacked, 0.5),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(0)->GetSplit().has_value());
  EXPECT_TRUE(tab_strip_model->GetTabAtIndex(1)->GetSplit().has_value());

  // Close the split tabs.
  tab_strip_model->CloseSelectedTabs();

  // Assert the closed split view data is correct in ProfileData.
  base::test::TestFuture<tab_search::mojom::ProfileDataPtr> future;
  handler()->GetProfileData(future.GetCallback());
  tab_search::mojom::ProfileDataPtr profile_tabs = future.Take();

  auto& recently_closed_split_views = profile_tabs->recently_closed_split_views;
  ASSERT_EQ(1u, recently_closed_split_views.size());
  tab_search::mojom::RecentlyClosedSplitView* split_view =
      recently_closed_split_views[0].get();
  EXPECT_EQ(2u, split_view->tab_count);
  EXPECT_EQ(tab_search::mojom::SplitTabLayout::kStacked, split_view->layout);
  ASSERT_EQ(2u, split_view->tab_urls.size());
  EXPECT_EQ(tab_url2_.spec(), split_view->tab_urls[0].spec());
  EXPECT_EQ(tab_url1_.spec(), split_view->tab_urls[1].spec());
  ASSERT_EQ(2u, split_view->tab_titles.size());
  EXPECT_EQ(kTabName2, split_view->tab_titles[0]);
  EXPECT_EQ(kTabName1, split_view->tab_titles[1]);

  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  EXPECT_CALL(page_, TabsRemoved(_)).Times(testing::AnyNumber());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CloseActionHistogram_NoAction) {
  base::HistogramTester histogram_tester;
  reset_handler();
  histogram_tester.ExpectUniqueSample("Tabs.TabSearch.CloseAction2",
                                      TabSearchCloseAction::kNoAction, 1);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CloseActionHistogram_CloseTab) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  int32_t tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id);

  base::HistogramTester histogram_tester;
  reset_handler();
  histogram_tester.ExpectUniqueSample("Tabs.TabSearch.CloseAction2",
                                      TabSearchCloseAction::kCloseTab, 1);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CloseActionHistogram_SwitchTab) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  int32_t tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  auto switch_to_tab_info = tab_search::mojom::SwitchToTabInfo::New();
  switch_to_tab_info->tab_id = tab_id;
  handler()->SwitchToTab(std::move(switch_to_tab_info), base::DoNothing());

  base::HistogramTester histogram_tester;
  reset_handler();
  histogram_tester.ExpectUniqueSample("Tabs.TabSearch.CloseAction2",
                                      TabSearchCloseAction::kSwitchTab, 1);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CloseActionHistogram_CloseThenSwitchTab) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  int32_t tab_id1 =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  int32_t tab_id2 =
      browser1()->tab_strip_model()->GetTabAtIndex(1)->GetHandle().raw_value();

  handler()->CloseTab(tab_id1);

  auto switch_to_tab_info = tab_search::mojom::SwitchToTabInfo::New();
  switch_to_tab_info->tab_id = tab_id2;
  handler()->SwitchToTab(std::move(switch_to_tab_info), base::DoNothing());

  base::HistogramTester histogram_tester;
  reset_handler();
  histogram_tester.ExpectUniqueSample(
      "Tabs.TabSearch.CloseAction2",
      TabSearchCloseAction::kSwitchTabAndCloseTab, 1);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CloseActionHistogram_OpenRecentTab) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());
  int32_t tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() >= 1u; }));

  handler()->BeforeBubbleWidgetShowed();

  int32_t session_id = tab_restore_service->entries().front()->id.id();
  handler()->OpenRecentlyClosedEntry(session_id, base::DoNothing());

  base::HistogramTester histogram_tester;
  reset_handler();
  histogram_tester.ExpectUniqueSample("Tabs.TabSearch.CloseAction2",
                                      TabSearchCloseAction::kOpenRecentTab, 1);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CloseActionHistogram_CloseThenOpenRecentTab) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());

  int32_t tab_id1 =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id1);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_restore_service->entries().size() >= 1u; }));

  handler()->BeforeBubbleWidgetShowed();

  int32_t tab_id2 =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id2);

  int32_t session_id = tab_restore_service->entries().front()->id.id();
  handler()->OpenRecentlyClosedEntry(session_id, base::DoNothing());

  base::HistogramTester histogram_tester;
  reset_handler();
  histogram_tester.ExpectUniqueSample(
      "Tabs.TabSearch.CloseAction2",
      TabSearchCloseAction::kOpenRecentTabAndCloseTab, 1);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CloseActionHistogram_MultipleSessionsWithCaching) {
  base::HistogramTester histogram_tester;

  // Session 1: Before showing bubble
  handler()->BeforeBubbleWidgetShowed();
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  int32_t tab_id1 =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id1);

  // Bubble closes (visibility becomes HIDDEN)
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);

  histogram_tester.ExpectBucketCount("Tabs.TabSearch.CloseAction2",
                                     TabSearchCloseAction::kCloseTab, 1);

  // Session 2: Bubble re-opened (preloaded/cached)
  handler()->BeforeBubbleWidgetShowed();
  int32_t open_tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  auto switch_to_tab_info = tab_search::mojom::SwitchToTabInfo::New();
  switch_to_tab_info->tab_id = open_tab_id;
  handler()->SwitchToTab(std::move(switch_to_tab_info), base::DoNothing());

  // Bubble closes again (visibility becomes HIDDEN)
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);

  histogram_tester.ExpectBucketCount("Tabs.TabSearch.CloseAction2",
                                     TabSearchCloseAction::kCloseTab, 1);
  histogram_tester.ExpectBucketCount("Tabs.TabSearch.CloseAction2",
                                     TabSearchCloseAction::kSwitchTab, 1);
  histogram_tester.ExpectTotalCount("Tabs.TabSearch.CloseAction2", 2);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, EphemeralTabGroupFilteredOut) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  TabStripModel* tab_strip_model = browser1()->tab_strip_model();
  tab_strip_model->EnterFocusMode({0, 1});

  tab_search::mojom::PageHandler::GetProfileDataCallback callback =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            EXPECT_TRUE(profile_tabs->tab_groups.empty());
            for (const auto& window : profile_tabs->windows) {
              for (const auto& tab : window->tabs) {
                EXPECT_FALSE(tab->group_id.has_value());
              }
            }
          });
  handler()->GetProfileData(std::move(callback));

  // Close one tab in the ephemeral group and verify it does not show group
  // metadata in recently closed tabs.
  const int tab_id = tab_strip_model->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return tab_strip_model->count() == 2; }));

  tab_search::mojom::PageHandler::GetProfileDataCallback callback2 =
      base::BindLambdaForTesting(
          [&](tab_search::mojom::ProfileDataPtr profile_tabs) {
            EXPECT_TRUE(profile_tabs->tab_groups.empty());
            ASSERT_EQ(1u, profile_tabs->recently_closed_tabs.size());
            EXPECT_FALSE(
                profile_tabs->recently_closed_tabs[0]->group_id.has_value());
          });
  handler()->GetProfileData(std::move(callback2));
}

// Verify that New Tab Page favicons (which require theming via
// ShouldThemifyFavicon()) always populate `favicon_url` as a themed data URI,
// even when kTabSearchPerformanceImprovements is enabled.
IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       NewTabPageFaviconUrlPopulated) {
  chrome::AddTabAt(browser1(), GURL(chrome::kChromeUINewTabURL), 0, true);
  content::WaitForLoadStop(
      browser1()->tab_strip_model()->GetActiveWebContents());
  BrowserUiController::From(browser1())->ProcessPendingUIUpdates();
  page_.receiver_.FlushForTesting();

  base::test::TestFuture<tab_search::mojom::ProfileDataPtr> future;
  handler()->GetProfileData(future.GetCallback());
  tab_search::mojom::ProfileDataPtr profile_tabs = future.Take();

  const tab_search::mojom::Window* host_window = nullptr;
  for (const auto& window : profile_tabs->windows) {
    if (window->is_host_window) {
      host_window = window.get();
      break;
    }
  }
  ASSERT_TRUE(host_window);
  ASSERT_FALSE(host_window->tabs.empty());
  const tab_search::mojom::Tab* ntp_tab = host_window->tabs[0].get();
  EXPECT_TRUE(ntp_tab->favicon_url.has_value());
  EXPECT_TRUE(ntp_tab->favicon_url->SchemeIs(url::kDataScheme));
  EXPECT_FALSE(ntp_tab->is_default_favicon);
}

class TabSearchPageHandlerOrganizerMetricsTest : public InProcessBrowserTest {
 public:
  TabSearchPageHandlerOrganizerMetricsTest() {
    feature_list_.InitAndEnableFeature(organizer_panel::kOrganizerPanel);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());

    web_contents_ = content::WebContents::Create(
        content::WebContents::CreateParams(browser()->GetProfile()));
    web_ui_.set_web_contents(web_contents_.get());
    webui::SetBrowserWindowInterface(web_contents_.get(), browser());
    webui_controller_ = std::make_unique<TabSearchUI>(&web_ui_);
    metrics_reporter_ =
        std::make_unique<testing::NiceMock<MockMetricsReporter>>();
    page_ = std::make_unique<testing::StrictMock<MockPage>>();
    handler_ = std::make_unique<TabSearchPageHandler>(
        mojo::PendingReceiver<tab_search::mojom::PageHandler>(),
        page_->BindAndGetRemote(), &web_ui_, webui_controller_.get(),
        metrics_reporter_.get(), /*log_metrics=*/false);
    EXPECT_CALL(*page_, HostWindowChanged()).Times(testing::AnyNumber());
    EXPECT_CALL(*page_, TabUpdated(_)).Times(testing::AnyNumber());
    EXPECT_CALL(*page_, TabsChanged(_)).Times(testing::AnyNumber());
    EXPECT_CALL(*page_, TabsRemoved(_)).Times(testing::AnyNumber());
    EXPECT_CALL(*page_, TabUnsplit()).Times(testing::AnyNumber());
  }

  void TearDownOnMainThread() override {
    handler_.reset();
    page_.reset();
    metrics_reporter_.reset();
    webui_controller_.reset();
    web_contents_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  TabSearchPageHandler* handler() { return handler_.get(); }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<content::WebContents> web_contents_;
  content::TestWebUI web_ui_;
  std::unique_ptr<TabSearchUI> webui_controller_;
  std::unique_ptr<testing::NiceMock<MockMetricsReporter>> metrics_reporter_;
  std::unique_ptr<testing::StrictMock<MockPage>> page_;
  std::unique_ptr<TabSearchPageHandler> handler_;
};

IN_PROC_BROWSER_TEST_F(TabSearchPageHandlerOrganizerMetricsTest,
                       RecordsOrganizerCloseMetricsDirectly) {
  base::HistogramTester histogram_tester;
  auto* const controller = OrganizerPanelController::From(browser());
  ASSERT_TRUE(controller);

  ASSERT_TRUE(AddTabAtIndex(0, embedded_test_server()->GetURL("/title1.html?1"),
                            ui::PAGE_TRANSITION_TYPED));
  ASSERT_TRUE(AddTabAtIndex(1, embedded_test_server()->GetURL("/title1.html?2"),
                            ui::PAGE_TRANSITION_TYPED));
  ASSERT_TRUE(AddTabAtIndex(2, embedded_test_server()->GetURL("/title1.html?3"),
                            ui::PAGE_TRANSITION_TYPED));
  ASSERT_TRUE(AddTabAtIndex(3, embedded_test_server()->GetURL("/title1.html?4"),
                            ui::PAGE_TRANSITION_TYPED));

  // Session 1: CloseTab + CloseTabs accumulate count and record kClosedTab.
  controller->SetOrganizerVisible(true, /*immediate=*/true);
  int32_t tab_id0 =
      browser()->GetTabStripModel()->GetTabAtIndex(0)->GetHandle().raw_value();
  int32_t tab_id1 =
      browser()->GetTabStripModel()->GetTabAtIndex(1)->GetHandle().raw_value();
  int32_t tab_id2 =
      browser()->GetTabStripModel()->GetTabAtIndex(2)->GetHandle().raw_value();
  handler()->CloseTab(tab_id0);
  handler()->CloseTabs({tab_id1, tab_id2});
  // Invalid tab IDs must not affect metrics.
  handler()->CloseTab(-1);
  handler()->CloseTabs({-1});
  if (controller->IsOrganizerPanelVisible()) {
    controller->SetOrganizerVisible(false, /*immediate=*/true);
  }
  histogram_tester.ExpectBucketCount("Tabs.Organizer.CloseAction",
                                     OrganizerPanelCloseAction::kClosedTab, 1);
  histogram_tester.ExpectBucketCount("Tabs.Organizer.NumTabsClosedPerInstance",
                                     3, 1);

  // Session 2: CloseTab followed by SwitchToTab records kSwitchToTab and 1.
  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !tab_restore_service->entries().empty(); }));
  controller->SetOrganizerVisible(true, /*immediate=*/true);
  int32_t switch_tab_id =
      browser()->GetTabStripModel()->GetTabAtIndex(0)->GetHandle().raw_value();
  int32_t close_tab_id =
      browser()->GetTabStripModel()->GetTabAtIndex(1)->GetHandle().raw_value();
  handler()->CloseTab(close_tab_id);
  auto switch_to_tab_info = tab_search::mojom::SwitchToTabInfo::New();
  switch_to_tab_info->tab_id = switch_tab_id;
  handler()->SwitchToTab(std::move(switch_to_tab_info), base::DoNothing());
  if (controller->IsOrganizerPanelVisible()) {
    controller->SetOrganizerVisible(false, /*immediate=*/true);
  }
  histogram_tester.ExpectBucketCount(
      "Tabs.Organizer.CloseAction", OrganizerPanelCloseAction::kSwitchToTab, 1);
  histogram_tester.ExpectBucketCount("Tabs.Organizer.NumTabsClosedPerInstance",
                                     1, 1);

  // Session 3: OpenRecentlyClosedEntry records kOpenRecentlyClosed.
  controller->SetOrganizerVisible(true, /*immediate=*/true);
  int32_t recent_id = tab_restore_service->entries().front()->id.id();
  handler()->OpenRecentlyClosedEntry(recent_id, base::DoNothing());
  if (controller->IsOrganizerPanelVisible()) {
    controller->SetOrganizerVisible(false, /*immediate=*/true);
  }
  histogram_tester.ExpectBucketCount(
      "Tabs.Organizer.CloseAction",
      OrganizerPanelCloseAction::kOpenRecentlyClosed, 1);

  // No Tab Search close metrics are recorded when log_metrics is false.
  histogram_tester.ExpectTotalCount("Tabs.TabSearch.CloseAction2", 0);
}

IN_PROC_BROWSER_TEST_F(TabSearchPageHandlerOrganizerMetricsTest,
                       DoesNotEmitTabSearchCujEvents) {
  ASSERT_TRUE(AddTabAtIndex(0, embedded_test_server()->GetURL("/title1.html?1"),
                            ui::PAGE_TRANSITION_TYPED));
  TabSearchCujEventCounter counter(browser());

  // Session with an action.
  handler()->BeforeBubbleWidgetShowed();
  SwitchToTabInBrowser(handler(), browser(), 0);
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);

  // Session without an action.
  handler()->BeforeBubbleWidgetShowed();
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);

  EXPECT_EQ(0, counter.action_count());
  EXPECT_EQ(0, counter.no_action_count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       SwitchToDiscardedTabReloadsTab) {
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);

  TabStripModel* tab_strip_model = browser1()->GetTabStripModel();
  content::WebContents* background_contents =
      tab_strip_model->GetWebContentsAt(1);
  auto* lifecycle_unit =
      resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
          background_contents);
  ASSERT_TRUE(lifecycle_unit);
  ASSERT_TRUE(lifecycle_unit->DiscardTab(
      ::mojom::LifecycleUnitDiscardReason::EXTERNAL));

  content::WebContents* discarded_contents =
      tab_strip_model->GetWebContentsAt(1);
  ASSERT_EQ(::mojom::LifecycleUnitState::DISCARDED,
            resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
                discarded_contents)
                ->GetTabState());

  // When the Tab Search bubble widget is open and focused, it holds a
  // PaintAsActiveLock on the browser widget while the bubble widget itself is
  // the active OS widget (`GetWindow()->IsActive()` is false, while
  // `browser1()->IsActive()` remains true).
  views::Widget* browser_widget = views::Widget::GetWidgetForNativeWindow(
      browser1()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(browser_widget);
  views::BubbleDialogDelegate bubble_delegate(browser_widget->GetRootView(),
                                              views::BubbleBorder::TOP_RIGHT);
  std::unique_ptr<views::Widget> bubble_widget =
      views::BubbleDialogDelegate::CreateBubble(&bubble_delegate);
  bubble_widget->Show();
  ASSERT_TRUE(browser1()->IsActive());
  ASSERT_FALSE(browser1()->GetWindow()->IsActive());

  base::HistogramTester histogram_tester;
  const int32_t discarded_tab_id =
      tab_strip_model->GetTabAtIndex(1)->GetHandle().raw_value();
  auto switch_to_tab_info = tab_search::mojom::SwitchToTabInfo::New();
  switch_to_tab_info->tab_id = discarded_tab_id;
  handler()->SwitchToTab(std::move(switch_to_tab_info), base::DoNothing());
  bubble_widget->CloseNow();

  EXPECT_EQ(1, tab_strip_model->active_index());
  content::WebContents* active_contents =
      tab_strip_model->GetActiveWebContents();
  ASSERT_TRUE(active_contents);
  ASSERT_NE(::mojom::LifecycleUnitState::DISCARDED,
            resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
                active_contents)
                ->GetTabState());
  histogram_tester.ExpectUniqueSample("Tab.Discarding.Reload.CausedByFocus",
                                      true, 1);
  EXPECT_TRUE(content::WaitForLoadStop(active_contents));
  EXPECT_FALSE(active_contents->WasDiscarded());
  EXPECT_TRUE(active_contents->GetPrimaryMainFrame()->IsRenderFrameLive());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       ActionsIgnoreDetachedAndPopupBrowser) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  AddTabWithTitle(browser5(), tab_url3_, kTabName3);
  sessions::TabRestoreService* const tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());
  ASSERT_TRUE(tab_restore_service);

  const int32_t tab_id =
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->CloseTab(tab_id);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !tab_restore_service->entries().empty(); }));
  const int32_t recent_id = tab_restore_service->entries().front()->id.id();
  const int browser1_tab_count = browser1()->tab_strip_model()->count();
  const int browser5_tab_count = browser5()->tab_strip_model()->count();

  // `web_contents_` is not inside a tab strip, so CloseWebUiTab() must be a
  // no-op instead of crashing on TabInterface::GetFromContents().
  handler()->CloseWebUiTab();
  EXPECT_EQ(browser1_tab_count, browser1()->tab_strip_model()->count());

  // Detached / preloaded WebContents (`browser == nullptr`) must ignore
  // actions that require a host browser.
  webui::SetBrowserWindowInterface(web_contents_.get(), nullptr);
  handler()->OpenRecentlyClosedEntry(recent_id, base::DoNothing());
  handler()->ReplaceActiveSplitTab(tab_id);
  EXPECT_EQ(browser1_tab_count, browser1()->tab_strip_model()->count());
  EXPECT_FALSE(tab_restore_service->entries().empty());

  // Non-normal host windows (e.g. `TYPE_POPUP`) must also ignore actions that
  // restore tabs into the host window.
  webui::SetBrowserWindowInterface(web_contents_.get(), browser5());
  handler()->OpenRecentlyClosedEntry(recent_id, base::DoNothing());
  EXPECT_EQ(browser1_tab_count, browser1()->tab_strip_model()->count());
  EXPECT_EQ(browser5_tab_count, browser5()->tab_strip_model()->count());
  EXPECT_FALSE(tab_restore_service->entries().empty());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       OnTabDataChangedIgnoresDetachedTab) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  std::unique_ptr<tabs::TabModel> detached_tab =
      browser1()->tab_strip_model()->DetachTabAtForInsertion(1);
  ASSERT_TRUE(detached_tab);
  ASSERT_EQ(nullptr, detached_tab->GetBrowserWindowInterface());

  ClearSetupExpectations();
  ASSERT_TRUE(handler()->IsWebContentsVisible());

  auto tab_change = tabs_api::mojom::TabChange::New();
  tab_change->data.id =
      tabs_api::NodeId::FromTabHandle(detached_tab->GetHandle());
  tab_change->mask = tabs_api::mojom::TabFieldMask::New();
  tab_change->mask->title = true;

  std::vector<tabs_api::mojom::TabsEventPtr> events;
  events.push_back(tabs_api::mojom::TabsEvent::NewDataChangedEvent(
      tabs_api::mojom::OnDataChangedEvent::NewTab(std::move(tab_change))));

  const int32_t detached_tab_id = detached_tab->GetHandle().raw_value();
  AllowFaviconUpdates();
  EXPECT_CALL(page_, TabUpdated(Truly([detached_tab_id](const auto& info) {
                return info->tab->tab_id == detached_tab_id;
              })))
      .Times(0);
  handler()->OnTabEvents(events);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       OnTabDataChangedFiltersActivationOnlyFaviconUpdates) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);

  ClearSetupExpectations();
  ASSERT_TRUE(handler()->IsWebContentsVisible());

  const tabs::TabHandle target_handle =
      browser1()->tab_strip_model()->GetTabAtIndex(1)->GetHandle();
  auto send_tab_change = [&](tabs_api::mojom::TabFieldMaskPtr mask) {
    auto tab_change = tabs_api::mojom::TabChange::New();
    tab_change->data.id = tabs_api::NodeId::FromTabHandle(target_handle);
    tab_change->mask = std::move(mask);

    std::vector<tabs_api::mojom::TabsEventPtr> events;
    events.push_back(tabs_api::mojom::TabsEvent::NewDataChangedEvent(
        tabs_api::mojom::OnDataChangedEvent::NewTab(std::move(tab_change))));
    handler()->OnTabEvents(events);
    page_.receiver_.FlushForTesting();
  };

  // Activation-only favicon re-tints are ignored.
  EXPECT_CALL(page_, TabUpdated(_)).Times(0);
  auto activation_favicon_mask = tabs_api::mojom::TabFieldMask::New();
  activation_favicon_mask->favicon = true;
  activation_favicon_mask->is_active = true;
  send_tab_change(std::move(activation_favicon_mask));
  testing::Mock::VerifyAndClearExpectations(&page_);

  // Favicon-only updates without activation still emit TabUpdated.
  EXPECT_CALL(page_, TabUpdated(_)).Times(1);
  auto favicon_only_mask = tabs_api::mojom::TabFieldMask::New();
  favicon_only_mask->favicon = true;
  send_tab_change(std::move(favicon_only_mask));
  testing::Mock::VerifyAndClearExpectations(&page_);

  // Activation + favicon combined with another site-data field still emits.
  EXPECT_CALL(page_, TabUpdated(_)).Times(1);
  auto favicon_and_title_mask = tabs_api::mojom::TabFieldMask::New();
  favicon_and_title_mask->favicon = true;
  favicon_and_title_mask->is_active = true;
  favicon_and_title_mask->title = true;
  send_tab_change(std::move(favicon_and_title_mask));
  testing::Mock::VerifyAndClearExpectations(&page_);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       PickUpCujSwitchAndRecentlyClosed) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser2(), tab_url2_, kTabName2);
  AddTabWithTitle(browser2(), tab_url3_, kTabName3);

  std::vector<ui::CustomElementEventType> window1_events;
  std::vector<ui::CustomElementEventType> window2_events;
  std::vector<ui::ElementTracker::Subscription> subscriptions;
  auto subscribe = [&](BrowserWindowInterface* bwi,
                       std::vector<ui::CustomElementEventType>& out) {
    const ui::ElementContext context = BrowserElements::From(bwi)->GetContext();
    for (ui::CustomElementEventType event_id :
         {kPickUpEnteredViaTabSearchEventId,
          kPickUpEnteredViaReopenClosedTabEventId}) {
      subscriptions.push_back(
          ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
              event_id, context,
              base::BindLambdaForTesting([&out, event_id](ui::TrackedElement*) {
                out.push_back(event_id);
              })));
    }
  };
  subscribe(browser1(), window1_events);
  subscribe(browser2(), window2_events);

  // SwitchToTab targeting another window emits kTabSearch on the target window.
  auto switch_info = tab_search::mojom::SwitchToTabInfo::New();
  switch_info->tab_id =
      browser2()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value();
  handler()->SwitchToTab(std::move(switch_info), base::DoNothing());
  EXPECT_THAT(window1_events, testing::IsEmpty());
  EXPECT_THAT(window2_events,
              testing::ElementsAre(kPickUpEnteredViaTabSearchEventId));

  // OpenRecentlyClosedEntry emits kTabSearch only (never kReopenClosedTab).
  browser1()->tab_strip_model()->CloseWebContentsAt(
      browser1()->tab_strip_model()->active_index(),
      TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
  sessions::TabRestoreService* const tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser1()->GetProfile());
  ASSERT_TRUE(tab_restore_service);
  ASSERT_FALSE(tab_restore_service->entries().empty());
  handler()->OpenRecentlyClosedEntry(
      tab_restore_service->entries().front()->id.id(), base::DoNothing());
  EXPECT_THAT(window1_events,
              testing::ElementsAre(kPickUpEnteredViaTabSearchEventId));
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       SwitchToTabHandlesTabClosedDuringActivation) {
  AddTabWithTitle(browser2(), tab_url2_, kTabName2);
  AddTabWithTitle(browser2(), tab_url3_, kTabName3);

  ASSERT_NO_FATAL_FAILURE(DeactivateBrowserWidget(browser2()));

  const tabs::TabHandle target_handle =
      browser2()->tab_strip_model()->GetTabAtIndex(0)->GetHandle();
  bool closed_in_callback = false;
  base::CallbackListSubscription activation_sub =
      browser2()->RegisterDidBecomeActive(
          base::BindLambdaForTesting([&](BrowserWindowInterface* bwi) {
            const int index =
                bwi->GetTabStripModel()->GetIndexOfTab(target_handle);
            ASSERT_NE(TabStripModel::kNoTab, index);
            bwi->GetTabStripModel()->CloseWebContentsAt(
                index, TabCloseTypes::CLOSE_NONE);
            closed_in_callback = true;
          }));

  auto switch_info = tab_search::mojom::SwitchToTabInfo::New();
  switch_info->tab_id = target_handle.raw_value();
  handler()->SwitchToTab(std::move(switch_info), base::DoNothing());

  EXPECT_TRUE(closed_in_callback);
  EXPECT_EQ(nullptr, target_handle.Get());
}

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       ReplaceActiveSplitTabBlockedInLockedFullscreen) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  AddTabWithTitle(browser1(), tab_url3_, kTabName3);

  TabStripModel* const tab_strip_model = browser1()->tab_strip_model();
  const int initial_tab_count = tab_strip_model->count();
  ASSERT_EQ(4, initial_tab_count);
  const split_tabs::SplitTabId split_id = tab_strip_model->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  const int32_t unsplit_tab_id =
      tab_strip_model->GetTabAtIndex(2)->GetHandle().raw_value();
  const GURL initial_tab_url =
      tab_strip_model->GetActiveWebContents()->GetURL();

  ASSERT_NO_FATAL_FAILURE(SetLockedFullscreen(browser1(), true));
  ASSERT_TRUE(
      BrowserWindowFullscreenController::IsLockedFullscreen(browser1()));

  handler()->ReplaceActiveSplitTab(unsplit_tab_id);
  EXPECT_EQ(initial_tab_count, tab_strip_model->count());
  EXPECT_EQ(initial_tab_url, tab_strip_model->GetActiveWebContents()->GetURL());

  ASSERT_NO_FATAL_FAILURE(SetLockedFullscreen(browser1(), false));
  ASSERT_FALSE(
      BrowserWindowFullscreenController::IsLockedFullscreen(browser1()));
  ClearSetupExpectations();
  EXPECT_CALL(page_, TabUpdated(_)).Times(testing::AnyNumber());
  EXPECT_CALL(page_, TabsRemoved(_)).Times(testing::AnyNumber());
  handler()->ReplaceActiveSplitTab(unsplit_tab_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    const auto* split_data = tab_strip_model->GetSplitData(split_id);
    return split_data && split_data->ListTabs().size() == 2u &&
           tab_strip_model->GetActiveWebContents()->GetURL() != initial_tab_url;
  }));
  EXPECT_EQ(initial_tab_count - 1, tab_strip_model->count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerSplitTest,
                       SplitNewTabPageLockedFullscreenBehavior) {
  const split_tabs::SplitTabId split_id =
      CreateSplitTabWithHandler(GURL(chrome::kChromeUISplitViewNewTabPageURL));
  ASSERT_TRUE(handler()->IsWebContentsVisible());

  TabStripModel* const tab_strip_model = browser1()->tab_strip_model();
  const int initial_tab_count = tab_strip_model->count();
  ASSERT_EQ(3, initial_tab_count);
  const int32_t unsplit_tab_id =
      tab_strip_model->GetTabAtIndex(0)->GetHandle().raw_value();

  ASSERT_NO_FATAL_FAILURE(SetLockedFullscreen(browser1(), true));
  ASSERT_TRUE(
      BrowserWindowFullscreenController::IsLockedFullscreen(browser1()));

  base::test::TestFuture<bool> locked_split_future;
  handler()->GetIsSplit(locked_split_future.GetCallback());
  EXPECT_TRUE(locked_split_future.Get());

  // Both closing and replacing the Split NTP tab must be blocked while locked.
  handler()->CloseWebUiTab();
  handler()->ReplaceActiveSplitTab(unsplit_tab_id);
  EXPECT_EQ(initial_tab_count, tab_strip_model->count());
  const auto* locked_split_data = tab_strip_model->GetSplitData(split_id);
  ASSERT_TRUE(locked_split_data);
  EXPECT_EQ(GURL(chrome::kChromeUISplitViewNewTabPageURL),
            tab_strip_model->GetActiveWebContents()->GetURL());

  ASSERT_NO_FATAL_FAILURE(SetLockedFullscreen(browser1(), false));
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       ActionsBlockedInLockedFullscreen) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  AddTabWithTitle(browser1(), tab_url3_, kTabName3);

  TabStripModel* const tab_strip_model = browser1()->tab_strip_model();
  tab_strip_model->CloseWebContentsAt(
      0, TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
  sessions::TabRestoreService* const tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());
  ASSERT_TRUE(tab_restore_service);
  ASSERT_FALSE(tab_restore_service->entries().empty());
  const int32_t closed_session_id =
      tab_restore_service->entries().front()->id.id();
  const size_t initial_restore_count = tab_restore_service->entries().size();

  const int initial_tab_count = tab_strip_model->count();
  ASSERT_GE(initial_tab_count, 2);
  const int initial_active_index = tab_strip_model->active_index();
  const int other_tab_index = initial_active_index == 0 ? 1 : 0;
  const int32_t other_tab_id =
      tab_strip_model->GetTabAtIndex(other_tab_index)->GetHandle().raw_value();

  // Locking the host browser blocks show, switch, restore, and close actions.
  ASSERT_NO_FATAL_FAILURE(SetLockedFullscreen(browser1(), true));
  ASSERT_TRUE(
      BrowserWindowFullscreenController::IsLockedFullscreen(browser1()));

  {
    TestEmbedder embedder;
    webui_controller()->set_embedder(embedder.GetWeakPtr());
    handler()->MaybeShowUI();
    EXPECT_FALSE(embedder.ui_shown());
  }

  {
    base::test::TestFuture<void> switch_future;
    auto switch_info = tab_search::mojom::SwitchToTabInfo::New();
    switch_info->tab_id = other_tab_id;
    handler()->SwitchToTab(std::move(switch_info), switch_future.GetCallback());
    EXPECT_TRUE(switch_future.Wait());
    EXPECT_EQ(initial_active_index, tab_strip_model->active_index());
  }

  {
    base::test::TestFuture<void> restore_future;
    handler()->OpenRecentlyClosedEntry(closed_session_id,
                                       restore_future.GetCallback());
    EXPECT_TRUE(restore_future.Wait());
    EXPECT_EQ(initial_tab_count, tab_strip_model->count());
    EXPECT_EQ(initial_restore_count, tab_restore_service->entries().size());
  }

  handler()->CloseTab(other_tab_id);
  handler()->CloseTabs({other_tab_id});
  EXPECT_EQ(initial_tab_count, tab_strip_model->count());

  ASSERT_NO_FATAL_FAILURE(SetLockedFullscreen(browser1(), false));
  ASSERT_FALSE(
      BrowserWindowFullscreenController::IsLockedFullscreen(browser1()));

  // Actions resume normally once unlocked.
  {
    TestEmbedder embedder;
    webui_controller()->set_embedder(embedder.GetWeakPtr());
    handler()->MaybeShowUI();
    EXPECT_TRUE(embedder.ui_shown());
  }

  {
    base::test::TestFuture<void> switch_future;
    auto switch_info = tab_search::mojom::SwitchToTabInfo::New();
    switch_info->tab_id = other_tab_id;
    handler()->SwitchToTab(std::move(switch_info), switch_future.GetCallback());
    EXPECT_TRUE(switch_future.Wait());
    EXPECT_EQ(other_tab_index, tab_strip_model->active_index());
  }

  {
    base::test::TestFuture<void> restore_future;
    handler()->OpenRecentlyClosedEntry(closed_session_id,
                                       restore_future.GetCallback());
    EXPECT_TRUE(restore_future.Wait());
    EXPECT_EQ(initial_tab_count + 1, tab_strip_model->count());
  }
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       ActionsOnLockedOtherWindowBlocked) {
  AddTabWithTitle(browser2(), tab_url1_, kTabName1);
  AddTabWithTitle(browser2(), tab_url2_, kTabName2);

  TabStripModel* const tab_strip_model = browser2()->tab_strip_model();
  const int initial_tab_count = tab_strip_model->count();
  ASSERT_GE(initial_tab_count, 2);
  const int initial_active_index = tab_strip_model->active_index();
  const int other_tab_index = initial_active_index == 0 ? 1 : 0;
  const int32_t other_tab_id =
      tab_strip_model->GetTabAtIndex(other_tab_index)->GetHandle().raw_value();

  // Tab Search is hosted in browser1, which stays unlocked.
  ASSERT_NO_FATAL_FAILURE(SetLockedFullscreen(browser2(), true));
  ASSERT_TRUE(
      BrowserWindowFullscreenController::IsLockedFullscreen(browser2()));
  ASSERT_FALSE(
      BrowserWindowFullscreenController::IsLockedFullscreen(browser1()));

  base::test::TestFuture<void> switch_future;
  auto switch_info = tab_search::mojom::SwitchToTabInfo::New();
  switch_info->tab_id = other_tab_id;
  handler()->SwitchToTab(std::move(switch_info), switch_future.GetCallback());
  EXPECT_TRUE(switch_future.Wait());
  EXPECT_EQ(initial_active_index, tab_strip_model->active_index());

  handler()->CloseTab(other_tab_id);
  handler()->CloseTabs({other_tab_id});
  EXPECT_EQ(initial_tab_count, tab_strip_model->count());

  ASSERT_NO_FATAL_FAILURE(SetLockedFullscreen(browser2(), false));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CujSwitchToTabEmitsActionOnHostBrowserOnly) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser2(), tab_url2_, kTabName2);
  TabSearchCujEventCounter counter1(browser1());
  TabSearchCujEventCounter counter2(browser2());

  // Same-window switch emits on `browser1()` only, and closing afterwards
  // does not emit a duplicate action or a no-action event.
  handler()->BeforeBubbleWidgetShowed();
  SwitchToTabAt(browser1(), 0);
  EXPECT_EQ(1, counter1.action_count());
  EXPECT_EQ(0, counter2.action_count());
  EXPECT_EQ(1, counter1.pickup_count());
  EXPECT_EQ(0, counter2.pickup_count());
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(1, counter1.action_count());
  EXPECT_EQ(0, counter1.no_action_count());

  // Cross-window switch to `browser2()` still emits Tab Search CUJ on host
  // `browser1()` while Pick Up CUJ emits on target `browser2()`.
  handler()->BeforeBubbleWidgetShowed();
  SwitchToTabAt(browser2(), 0);
  EXPECT_EQ(2, counter1.action_count());
  EXPECT_EQ(0, counter2.action_count());
  EXPECT_EQ(1, counter1.pickup_count());
  EXPECT_EQ(1, counter2.pickup_count());
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(2, counter1.action_count());
  EXPECT_EQ(0, counter1.no_action_count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CujRepeatedActionsEmitOncePerSession) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  TabSearchCujEventCounter counter(browser1());

  handler()->BeforeBubbleWidgetShowed();
  SwitchToTabAt(browser1(), 0);
  SwitchToTabAt(browser1(), 0);
  EXPECT_EQ(1, counter.action_count());
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(1, counter.action_count());
  EXPECT_EQ(0, counter.no_action_count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest, CujCloseTabEmitsActionOnHide) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  AddTabWithTitle(browser1(), tab_url3_, kTabName3);
  TabSearchCujEventCounter counter(browser1());
  TabStripModel* tab_strip_model = browser1()->tab_strip_model();

  // `CloseTab()` defers the action event until the bubble hides.
  handler()->BeforeBubbleWidgetShowed();
  handler()->CloseTab(
      tab_strip_model->GetTabAtIndex(0)->GetHandle().raw_value());
  EXPECT_EQ(0, counter.action_count());
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(1, counter.action_count());
  EXPECT_EQ(0, counter.no_action_count());

  // `CloseTabs()` follows the same path.
  handler()->BeforeBubbleWidgetShowed();
  handler()->CloseTabs(
      {tab_strip_model->GetTabAtIndex(0)->GetHandle().raw_value(),
       tab_strip_model->GetTabAtIndex(1)->GetHandle().raw_value()});
  EXPECT_EQ(1, counter.action_count());
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(2, counter.action_count());
  EXPECT_EQ(0, counter.no_action_count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CujOpenRecentlyClosedEntryEmitsAction) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  AddTabWithTitle(browser1(), tab_url2_, kTabName2);
  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(profile1());
  browser1()->tab_strip_model()->CloseWebContentsAt(
      0, TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !tab_restore_service->entries().empty(); }));
  TabSearchCujEventCounter counter(browser1());
  const int tab_count = browser1()->tab_strip_model()->count();

  handler()->BeforeBubbleWidgetShowed();
  handler()->OpenRecentlyClosedEntry(
      tab_restore_service->entries().front()->id.id(), base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return browser1()->tab_strip_model()->count() == tab_count + 1;
  }));
  EXPECT_EQ(1, counter.action_count());
  EXPECT_EQ(1, counter.pickup_count());
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(1, counter.action_count());
  EXPECT_EQ(0, counter.no_action_count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CujCloseWithoutActionEmitsNoActionOnce) {
  TabSearchCujEventCounter counter(browser1());

  handler()->BeforeBubbleWidgetShowed();
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(0, counter.action_count());
  EXPECT_EQ(1, counter.no_action_count());

  // A second HIDDEN while not showing does not emit again.
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(1, counter.no_action_count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CujDestructionWhileShowingEmitsNoAction) {
  TabSearchCujEventCounter counter(browser1());

  handler()->BeforeBubbleWidgetShowed();
  reset_handler();
  EXPECT_EQ(0, counter.action_count());
  EXPECT_EQ(1, counter.no_action_count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CujVisibilityRearmsOnlyWhenFullyVisible) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  // Leave `SetUpOnMainThread()`'s initial visible state before counting.
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  TabSearchCujEventCounter counter(browser1());

  // OCCLUDED does not start a new session.
  handler()->OnVisibilityChanged(content::Visibility::OCCLUDED);
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(0, counter.action_count());
  EXPECT_EQ(0, counter.no_action_count());

  // VISIBLE starts a session without `BeforeBubbleWidgetShowed()`.
  handler()->OnVisibilityChanged(content::Visibility::VISIBLE);
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(0, counter.action_count());
  EXPECT_EQ(1, counter.no_action_count());

  handler()->OnVisibilityChanged(content::Visibility::VISIBLE);
  SwitchToTabAt(browser1(), 0);
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(1, counter.action_count());
  EXPECT_EQ(1, counter.no_action_count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CujOpenRecentlyClosedInvalidIdDoesNotEmitAction) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  base::HistogramTester histogram_tester;
  TabSearchCujEventCounter counter(browser1());
  // Use a valid unused SessionID rather than -1 (`SessionID::InvalidValue()`),
  // which matches newly closed entries whose `original_id` is invalid.
  const int32_t missing_session_id = SessionID::NewUnique().id();

  handler()->BeforeBubbleWidgetShowed();
  handler()->OpenRecentlyClosedEntry(missing_session_id, base::DoNothing());
  EXPECT_EQ(0, counter.action_count());
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(0, counter.action_count());
  EXPECT_EQ(1, counter.no_action_count());

  // A failed restore after closing a tab preserves the prior `kCloseTab`
  // action when the session ends.
  handler()->BeforeBubbleWidgetShowed();
  handler()->CloseTab(
      browser1()->tab_strip_model()->GetTabAtIndex(0)->GetHandle().raw_value());
  handler()->OpenRecentlyClosedEntry(missing_session_id, base::DoNothing());
  EXPECT_EQ(0, counter.action_count());
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(1, counter.action_count());
  EXPECT_EQ(1, counter.no_action_count());
  histogram_tester.ExpectBucketCount("Tabs.TabSearch.CloseAction2",
                                     TabSearchCloseAction::kCloseTab, 1);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CujLateActionAfterHideDoesNotEmit) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  TabSearchCujEventCounter counter(browser1());

  handler()->BeforeBubbleWidgetShowed();
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);
  EXPECT_EQ(0, counter.action_count());
  EXPECT_EQ(1, counter.no_action_count());

  // An in-flight action arriving after hide does not emit on the closed
  // session.
  SwitchToTabAt(browser1(), 0);
  EXPECT_EQ(0, counter.action_count());
  EXPECT_EQ(1, counter.no_action_count());
}

IN_PROC_BROWSER_TEST_P(
    TabSearchPageHandlerTest,
    CujSwitchToTabHandlesHandlerDestructionDuringActivation) {
  AddTabWithTitle(browser2(), tab_url2_, kTabName2);
  AddTabWithTitle(browser2(), tab_url3_, kTabName3);

  ASSERT_NO_FATAL_FAILURE(DeactivateBrowserWidget(browser2()));

  TabSearchCujEventCounter counter(browser1());
  bool destroyed_in_callback = false;
  base::CallbackListSubscription activation_sub =
      browser2()->RegisterDidBecomeActive(
          base::BindLambdaForTesting([&](BrowserWindowInterface*) {
            reset_handler();
            destroyed_in_callback = true;
          }));

  handler()->BeforeBubbleWidgetShowed();
  SwitchToTabAt(browser2(), 0);

  EXPECT_TRUE(destroyed_in_callback);
  EXPECT_EQ(nullptr, handler());
  EXPECT_EQ(1, counter.action_count());
  EXPECT_EQ(0, counter.no_action_count());
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       CujHideHandlesHandlerDestructionDuringNoActionEmit) {
  base::HistogramTester histogram_tester;
  TabSearchCujEventCounter counter(browser1());
  bool destroyed_in_callback = false;
  auto destroy_sub =
      ui::ElementTracker::GetElementTracker()->AddCustomEventCallback(
          kTabSearchClosedNoActionEventId, kBrowserViewElementId,
          BrowserElements::From(browser1())->GetContext(),
          base::BindLambdaForTesting([&](ui::TrackedElement*) {
            reset_handler();
            destroyed_in_callback = true;
          }));

  handler()->BeforeBubbleWidgetShowed();
  handler()->OnVisibilityChanged(content::Visibility::HIDDEN);

  EXPECT_TRUE(destroyed_in_callback);
  EXPECT_EQ(nullptr, handler());
  EXPECT_EQ(0, counter.action_count());
  EXPECT_EQ(1, counter.no_action_count());
  histogram_tester.ExpectUniqueSample("Tabs.TabSearch.CloseAction2",
                                      TabSearchCloseAction::kNoAction, 1);
}

IN_PROC_BROWSER_TEST_P(TabSearchPageHandlerTest,
                       GetProfileDataHandlesMissingTabAlertController) {
  AddTabWithTitle(browser1(), tab_url1_, kTabName1);
  tabs::TabInterface* const tab =
      browser1()->tab_strip_model()->GetTabAtIndex(0);
  ASSERT_TRUE(tab);
  ASSERT_TRUE(tab->GetTabFeatures());

  // Simulate TabAlertController already being destroyed while the tab is still
  // accessible (as happens during TabStripModel::RemoveTabFromIndexImpl()).
  tab->GetTabFeatures()->SetTabAlertControllerForTesting(nullptr);
  ASSERT_EQ(tabs::TabAlertController::From(tab), nullptr);

  base::test::TestFuture<tab_search::mojom::ProfileDataPtr> future;
  handler()->GetProfileData(future.GetCallback());
  tab_search::mojom::ProfileDataPtr profile_data = future.Take();
  ASSERT_TRUE(profile_data);

  tab_search::mojom::Window* host_window = nullptr;
  for (const auto& window : profile_data->windows) {
    if (window->is_host_window) {
      host_window = window.get();
      break;
    }
  }
  ASSERT_TRUE(host_window);
  const int32_t expected_tab_id = tab->GetHandle().raw_value();
  auto it = std::ranges::find_if(host_window->tabs,
                                 [expected_tab_id](const auto& entry) {
                                   return entry->tab_id == expected_tab_id;
                                 });
  ASSERT_NE(it, host_window->tabs.end());
  EXPECT_TRUE((*it)->alert_states.empty());
}

}  // namespace
