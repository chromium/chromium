// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/content_settings/cookie_settings_factory.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/cookie_controls/cookie_controls_bubble_coordinator.h"
#include "chrome/browser/ui/views/location_bar/cookie_controls/cookie_controls_bubble_view_controller.h"
#include "chrome/browser/ui/views/location_bar/cookie_controls/cookie_controls_bubble_view_impl.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/cookie_controls_state.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/privacy_sandbox/privacy_sandbox_features.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/mock_web_contents_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/views/test/widget_test.h"

class CookieControlsBubbleViewBrowserTest : public InProcessBrowserTest {
 public:
  CookieControlsBubbleViewBrowserTest() {
    https_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
  }

  void SetUp() override {
    https_server()->SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server()->ServeFilesFromSourceDirectory(GetChromeTestDataDir());

    set_open_about_blank_on_browser_launch(true);
    ASSERT_TRUE(https_server()->InitializeAndListen());

    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    content::SetupCrossSiteRedirector(https_server());
    https_server()->StartAcceptingConnections();

    // Block 3PC and navigate to a page which accesses 3PC, to ensure entry
    // point is available.
    browser()->GetProfile()->GetPrefs()->SetInteger(
        prefs::kCookieControlsMode,
        static_cast<int>(
            content_settings::CookieControlsMode::kBlockThirdParty));
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(browser(), third_party_cookie_page_url()));

    controller_ = std::make_unique<content_settings::CookieControlsController>(
        CookieSettingsFactory::GetForProfile(browser()->GetProfile()), nullptr,
        HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile()),
        /*is_incognito_profile=*/false);

    incognito_controller_ =
        std::make_unique<content_settings::CookieControlsController>(
            CookieSettingsFactory::GetForProfile(incognito_profile()),
            CookieSettingsFactory::GetForProfile(browser()->GetProfile()),
            HostContentSettingsMapFactory::GetForProfile(incognito_profile()),
            /*is_incognito_profile=*/true);
  }

  CookieControlsBubbleCoordinator* coordinator() {
    return CookieControlsBubbleCoordinator::From(browser());
  }

  void TearDownOnMainThread() override {
    EXPECT_TRUE(https_server()->ShutdownAndWaitUntilComplete());

    // If the test did not close the bubble, close and wait for it here.
    WaitForBubbleClose();

    controller_ = nullptr;
    incognito_controller_ = nullptr;
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  void ShowBubble() {
    coordinator()->ShowBubble(BrowserView::GetBrowserViewForBrowser(browser())
                                  ->toolbar_button_provider(),
                              active_web_contents(), controller_.get());
  }

  void ShowIncognitoBubble() {
    coordinator()->ShowBubble(BrowserView::GetBrowserViewForBrowser(browser())
                                  ->toolbar_button_provider(),
                              active_web_contents(),
                              incognito_controller_.get());
  }

  void WaitForBubbleClose() {
    if (bubble_view()) {
      views::test::WidgetDestroyedWaiter waiter(bubble_view()->GetWidget());
      bubble_view()->GetWidget()->Close();
      waiter.Wait();
      EXPECT_EQ(coordinator()->GetBubble(), nullptr);
    }
  }

  void SimulateTogglePress(bool new_value) {
    view_controller()->OnToggleButtonPressed(new_value);
  }

  void CheckCookiesException(const GURL& first_party_url, bool should_exist) {
    content_settings::SettingInfo info;
    EXPECT_EQ(host_content_settings_map()->GetContentSetting(
                  GURL(), first_party_url, ContentSettingsType::COOKIES, &info),
              CONTENT_SETTING_ALLOW);
    EXPECT_TRUE(info.primary_pattern.MatchesAllHosts());
    // If an exception exists, it will have a targeted secondary pattern.
    // If it does not exist, it will fall through the default wildcard.
    if (should_exist) {
      EXPECT_EQ(info.secondary_pattern,
                ContentSettingsPattern::FromURLToSchemefulSitePattern(
                    first_party_url));
    } else {
      EXPECT_TRUE(info.secondary_pattern.MatchesAllHosts());
    }
  }

  net::EmbeddedTestServer* https_server() { return https_server_.get(); }
  GURL third_party_cookie_page_url() {
    return https_server()->GetURL("a.test",
                                  "/third_party_partitioned_cookies.html");
  }
  CookieControlsBubbleViewImpl* bubble_view() {
    return coordinator()->GetBubble();
  }
  CookieControlsBubbleViewController* view_controller() {
    return coordinator()->GetViewControllerForTesting();
  }
  HostContentSettingsMap* host_content_settings_map() {
    return HostContentSettingsMapFactory::GetForProfile(
        browser()->GetProfile());
  }
  content::WebContents* active_web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  Profile* incognito_profile() {
    return browser()->GetProfile()->GetPrimaryOTRProfile(true);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<net::EmbeddedTestServer> https_server_;
  std::unique_ptr<content_settings::CookieControlsController> controller_;
  std::unique_ptr<content_settings::CookieControlsController>
      incognito_controller_;
};

IN_PROC_BROWSER_TEST_F(CookieControlsBubbleViewBrowserTest,
                       ToggleCreatesCookiesException) {
  ShowBubble();
  CheckCookiesException(third_party_cookie_page_url(), /*should_exist=*/false);

  SimulateTogglePress(true);
  CheckCookiesException(third_party_cookie_page_url(), /*should_exist=*/true);

  SimulateTogglePress(false);
  CheckCookiesException(third_party_cookie_page_url(), /*should_exist=*/false);
}


IN_PROC_BROWSER_TEST_F(CookieControlsBubbleViewBrowserTest,
                       HidingControlsClosesBubble) {
  ShowBubble();
  views::test::WidgetDestroyedWaiter waiter(bubble_view()->GetWidget());
  view_controller()->OnStatusChanged(CookieControlsState::kHidden,
                                     CookieControlsEnforcement::kNoEnforcement,
                                     base::Time());
  waiter.Wait();
  EXPECT_EQ(bubble_view(), nullptr);
}

IN_PROC_BROWSER_TEST_F(CookieControlsBubbleViewBrowserTest, PageReload) {
  // Confirm that a navigation to the same page is triggered when the user
  // changes the cookie setting and the bubble is closed.
  ShowBubble();

  testing::NiceMock<content::MockWebContentsObserver> observer(
      active_web_contents());

  EXPECT_CALL(observer, DidStartNavigation(testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      observer,
      DidStartNavigation(
          testing::Truly([&](content::NavigationHandle* navigation_handle) {
            return navigation_handle->IsInPrimaryMainFrame() &&
                   navigation_handle->GetURL() == third_party_cookie_page_url();
          })));

  SimulateTogglePress(true);

  content::TestNavigationObserver navigation_observer(active_web_contents());
  bubble_view()->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kLostFocus);
  EXPECT_TRUE(bubble_view()->GetReloadingView()->GetVisible());

  navigation_observer.Wait();
  WaitForBubbleClose();
}

IN_PROC_BROWSER_TEST_F(CookieControlsBubbleViewBrowserTest,
                       PageReloadDeferredOnFocusLoss) {
  ShowBubble();
  ASSERT_NE(bubble_view(), nullptr);

  bool did_start_navigation = false;
  testing::NiceMock<content::MockWebContentsObserver> observer(
      active_web_contents());
  ON_CALL(observer, DidStartNavigation(testing::_))
      .WillByDefault([&](content::NavigationHandle* navigation_handle) {
        if (navigation_handle->IsInPrimaryMainFrame() &&
            navigation_handle->GetURL() == third_party_cookie_page_url()) {
          did_start_navigation = true;
        }
      });
  content::TestNavigationObserver reload_observer(active_web_contents());
  views::test::WidgetDestroyedWaiter bubble_closed_waiter(
      bubble_view()->GetWidget());

  SimulateTogglePress(true);

  bubble_view()->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kLostFocus);
  // Reload must be deferred out of synchronous widget deactivation handling,
  // while the reloading UI state becomes visible immediately.
  EXPECT_FALSE(did_start_navigation);
  EXPECT_TRUE(bubble_view()->GetReloadingView()->GetVisible());

  reload_observer.Wait();
  EXPECT_TRUE(did_start_navigation);
  EXPECT_TRUE(reload_observer.last_navigation_succeeded());
  EXPECT_EQ(active_web_contents()->GetLastCommittedURL(),
            third_party_cookie_page_url());
  CheckCookiesException(third_party_cookie_page_url(), /*should_exist=*/true);

  bubble_closed_waiter.Wait();
  EXPECT_EQ(coordinator()->GetBubble(), nullptr);
}

IN_PROC_BROWSER_TEST_F(CookieControlsBubbleViewBrowserTest,
                       PageReloadPersistsWhenBubbleClosedBeforeReloadTask) {
  ShowBubble();
  ASSERT_NE(bubble_view(), nullptr);

  bool did_start_navigation = false;
  testing::NiceMock<content::MockWebContentsObserver> observer(
      active_web_contents());
  ON_CALL(observer, DidStartNavigation(testing::_))
      .WillByDefault([&](content::NavigationHandle* navigation_handle) {
        if (navigation_handle->IsInPrimaryMainFrame() &&
            navigation_handle->GetURL() == third_party_cookie_page_url()) {
          did_start_navigation = true;
        }
      });
  content::TestNavigationObserver reload_observer(active_web_contents());
  views::test::WidgetDestroyedWaiter bubble_closed_waiter(
      bubble_view()->GetWidget());

  SimulateTogglePress(true);

  bubble_view()->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kLostFocus);
  EXPECT_FALSE(did_start_navigation);
  EXPECT_TRUE(bubble_view()->GetReloadingView()->GetVisible());

  // Closing the bubble synchronously in the same turn (e.g. during tab
  // deactivation) must not drop the pending reload for that WebContents.
  ASSERT_NE(view_controller(), nullptr);
  view_controller()->OnBubbleCloseTriggered();

  reload_observer.Wait();
  EXPECT_TRUE(did_start_navigation);
  EXPECT_TRUE(reload_observer.last_navigation_succeeded());

  bubble_closed_waiter.Wait();
  EXPECT_EQ(coordinator()->GetBubble(), nullptr);
}

IN_PROC_BROWSER_TEST_F(CookieControlsBubbleViewBrowserTest,
                       PageReloadSkippedWhenTabClosedBeforeReloadTask) {
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), third_party_cookie_page_url(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  ASSERT_EQ(browser()->GetTabStripModel()->count(), 2);

  ShowBubble();
  ASSERT_NE(bubble_view(), nullptr);

  testing::NiceMock<content::MockWebContentsObserver> observer(
      active_web_contents());
  EXPECT_CALL(observer, DidStartNavigation(testing::_)).Times(0);
  views::test::WidgetDestroyedWaiter bubble_closed_waiter(
      bubble_view()->GetWidget());

  SimulateTogglePress(true);

  bubble_view()->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kLostFocus);
  EXPECT_TRUE(bubble_view()->GetReloadingView()->GetVisible());

  browser()->GetTabStripModel()->CloseWebContentsAt(1,
                                                    TabCloseTypes::CLOSE_NONE);
  ASSERT_EQ(browser()->GetTabStripModel()->count(), 1);

  bubble_closed_waiter.Wait();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(coordinator()->GetBubble(), nullptr);
}

IN_PROC_BROWSER_TEST_F(CookieControlsBubbleViewBrowserTest,
                       PageReload_CloseView) {
  // Check that the user is able to close the reloading view.
  ShowBubble();

  // Manually show the reloading view to avoid any races with page refresh.
  bubble_view()->SwitchToReloadingView();

  bubble_view()->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  EXPECT_TRUE(bubble_view()->GetWidget()->IsClosed());
}

IN_PROC_BROWSER_TEST_F(CookieControlsBubbleViewBrowserTest,
                       NoPageReload_NoChange) {
  // Confirm that no navigation is triggered if no change to effective state is
  // made.
  ShowBubble();

  testing::NiceMock<content::MockWebContentsObserver> observer(
      active_web_contents());

  EXPECT_CALL(observer, DidStartNavigation(testing::_)).Times(0);

  SimulateTogglePress(true);
  SimulateTogglePress(false);

  bubble_view()->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kLostFocus);

  WaitForBubbleClose();
  base::RunLoop().RunUntilIdle();
}

IN_PROC_BROWSER_TEST_F(CookieControlsBubbleViewBrowserTest,
                       NoPageReload_NonUserClose) {
  // The page should only be reloaded if the close reason is related to a
  // user action, and not a direct call to close.
  ShowBubble();

  testing::NiceMock<content::MockWebContentsObserver> observer(
      active_web_contents());

  EXPECT_CALL(observer, DidStartNavigation(testing::_)).Times(0);

  SimulateTogglePress(true);

  bubble_view()->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kUnspecified);

  WaitForBubbleClose();
  base::RunLoop().RunUntilIdle();
}
