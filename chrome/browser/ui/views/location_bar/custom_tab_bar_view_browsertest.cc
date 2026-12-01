// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <utility>

#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/i18n/icubridge/default_icu_locale.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/preloading/scoped_prewarm_feature_list.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu_test_util.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/page_action/page_action_view_interface.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/omnibox/browser/location_bar_model.h"
#include "components/security_interstitials/content/security_interstitial_controller_client.h"
#include "components/security_interstitials/content/security_interstitial_page.h"
#include "components/security_interstitials/content/security_interstitial_tab_helper.h"
#include "components/security_interstitials/content/settings_page_helper.h"
#include "components/security_interstitials/core/metrics_helper.h"
#include "components/security_state/core/security_state.h"
#include "components/tabs/public/tab_interface.h"
#include "components/webapps/browser/installable/installable_evaluator.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/page_zoom.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_mock_cert_verifier.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "services/network/public/cpp/network_switches.h"
#include "third_party/blink/public/common/features.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/label.h"

namespace {

// Waits until the title of the tab for |contents| has the title |target_title|.
class TestTitleObserver {
 public:
  // Create a new TitleObserver for the tab of |contents|, waiting for
  // |target_title|.
  TestTitleObserver(content::WebContents* contents, std::u16string target_title)
      : contents_(contents), target_title_(target_title) {
    tabs::TabInterface* const tab =
        tabs::TabInterface::GetFromContents(contents_);
    BrowserView* const browser_view =
        BrowserView::GetBrowserViewForBrowser(tab->GetBrowserWindowInterface());
    custom_tab_bar_ = browser_view->toolbar()->custom_tab_bar();
    tab_ui_subscription_ =
        TabUIHelper::From(tab)->AddTabUIChangeCallback(base::BindRepeating(
            &TestTitleObserver::OnTabUIChanged, base::Unretained(this)));
  }

  // Run a loop, blocking until the tab has the title |target_title|.
  void Wait() {
    if (seen_target_title_) {
      return;
    }

    awaiter_.Run();
  }

 private:
  void OnTabUIChanged() {
    content::NavigationEntry* const entry =
        contents_->GetController().GetVisibleEntry();
    const std::u16string title = entry ? entry->GetTitle() : std::u16string();

    if (title != target_title_) {
      return;
    }

    if (custom_tab_bar_ && custom_tab_bar_->GetVisible() && entry &&
        custom_tab_bar_->title_for_testing() != entry->GetTitleForDisplay()) {
      return;
    }

    seen_target_title_ = true;
    awaiter_.Quit();
  }

  bool seen_target_title_ = false;

  raw_ptr<content::WebContents, AcrossTasksDanglingUntriaged> contents_;
  raw_ptr<CustomTabBarView, AcrossTasksDanglingUntriaged> custom_tab_bar_ =
      nullptr;
  std::u16string target_title_;
  base::CallbackListSubscription tab_ui_subscription_;
  base::RunLoop awaiter_;
};

// Opens a new popup window from |web_contents| on |target_url| and returns
// the Browser it opened in.
BrowserWindowInterface* OpenPopup(content::WebContents* web_contents,
                                  const GURL& target_url) {
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  content::TestNavigationObserver nav_observer(target_url);
  nav_observer.StartWatchingNewWebContents();

  std::string script = "window.open('" + target_url.spec() +
                       "', 'popup', 'width=400 height=400');";
  EXPECT_TRUE(content::ExecJs(web_contents, script));
  nav_observer.Wait();

  return browser_created_observer.Wait();
}

// Navigates to |target_url| and waits for navigation to complete.
void NavigateAndWait(content::WebContents* web_contents,
                     const GURL& target_url) {
  content::TestNavigationObserver nav_observer(web_contents);

  std::string script = "window.location = '" + target_url.spec() + "';";
  EXPECT_TRUE(content::ExecJs(web_contents, script));
  nav_observer.Wait();
}

// Navigates |web_contents| to |location|, waits for navigation to complete
// and then sets document.title to be |title| and waits for the change
// to propogate.
void SetTitleAndLocation(content::WebContents* web_contents,
                         const std::u16string title,
                         const GURL& location) {
  NavigateAndWait(web_contents, location);

  TestTitleObserver title_observer(web_contents, title);

  std::string script = "document.title = '" + base::UTF16ToASCII(title) + "';";
  EXPECT_TRUE(content::ExecJs(web_contents, script));

  title_observer.Wait();
}

// An interstitial page that requests URL hiding
class UrlHidingInterstitialPage
    : public security_interstitials::SecurityInterstitialPage {
 public:
  UrlHidingInterstitialPage(content::WebContents* web_contents,
                            const GURL& request_url)
      : security_interstitials::SecurityInterstitialPage(
            web_contents,
            request_url,
            std::make_unique<
                security_interstitials::SecurityInterstitialControllerClient>(
                web_contents,
                nullptr,
                nullptr,
                std::string(base::i18n::GetDefaultIcuLocale().tag_string()),
                GURL(),
                nullptr /* settings_page_helper */)) {}
  void OnInterstitialClosing() override {}
  bool ShouldDisplayURL() const override { return false; }

 protected:
  void PopulateInterstitialStrings(base::DictValue& load_time_data) override {}
};

// An observer that associates a URL-hiding interstitial when a page loads when
// |install_interstitial| is true.
class UrlHidingWebContentsObserver : public content::WebContentsObserver {
 public:
  explicit UrlHidingWebContentsObserver(content::WebContents* contents)
      : content::WebContentsObserver(contents) {}

  void DidFinishNavigation(content::NavigationHandle* handle) override {
    if (!install_interstitial_) {
      return;
    }

    security_interstitials::SecurityInterstitialTabHelper::
        AssociateBlockingPage(handle,
                              std::make_unique<UrlHidingInterstitialPage>(
                                  web_contents(), handle->GetURL()));
  }

  void StopBlocking() { install_interstitial_ = false; }

 private:
  bool install_interstitial_ = true;
};

// Runs the message loop until WebContents::DidChangeVisibleSecurityState fires
// at least once.
class SecurityStateWaiter : public content::WebContentsObserver {
 public:
  explicit SecurityStateWaiter(content::WebContents* contents)
      : content::WebContentsObserver(contents) {}
  void DidChangeVisibleSecurityState() override {
    fired_ = true;
    if (run_loop_.running()) {
      run_loop_.Quit();
    }
  }
  void Wait() {
    if (!fired_) {
      run_loop_.Run();
    }
  }

 private:
  bool fired_ = false;
  base::RunLoop run_loop_;
};

}  // namespace

class CustomTabBarViewBrowserTest : public web_app::WebAppBrowserTestBase {
 public:
  CustomTabBarViewBrowserTest() = default;

  CustomTabBarViewBrowserTest(const CustomTabBarViewBrowserTest&) = delete;
  CustomTabBarViewBrowserTest& operator=(const CustomTabBarViewBrowserTest&) =
      delete;

  ~CustomTabBarViewBrowserTest() override = default;

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    web_app::WebAppBrowserTestBase::SetUpCommandLine(command_line);
    // Browser will both run and display insecure content.
    command_line->AppendSwitch(switches::kAllowRunningInsecureContent);
  }

  void SetUp() override {
    feature_list_.InitWithFeatures(/*enabled_features=*/{}, DisabledFeatures());
    web_app::WebAppBrowserTestBase::SetUp();
  }

  // Features disabled for every test in this fixture. Subclasses may extend
  // the list; it is applied once, before the browser starts.
  virtual std::vector<base::test::FeatureRef> DisabledFeatures() const {
    return {blink::features::kMixedContentAutoupgrade};
  }

  void SetUpOnMainThread() override {
    web_app::WebAppBrowserTestBase::SetUpOnMainThread();

    browser_view_ = BrowserView::GetBrowserViewForBrowser(browser());

    location_bar_ = browser_view_->GetLocationBarView();
    custom_tab_bar_ = browser_view_->toolbar()->custom_tab_bar();
  }

  void InstallPWA(const GURL& start_url) {
    auto web_app_info =
        web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    web_app_info->scope = start_url.GetWithoutFilename();
    web_app_info->user_display_mode =
        web_app::mojom::UserDisplayMode::kStandalone;
    Install(std::move(web_app_info));
  }

  void InstallBookmark(const GURL& start_url) {
    auto web_app_info =
        web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    web_app_info->scope = start_url.DeprecatedGetOriginAsURL();
    web_app_info->user_display_mode =
        web_app::mojom::UserDisplayMode::kStandalone;
    Install(std::move(web_app_info));
  }

  raw_ptr<BrowserView, AcrossTasksDanglingUntriaged> browser_view_;
  raw_ptr<LocationBarView, AcrossTasksDanglingUntriaged> location_bar_;
  raw_ptr<CustomTabBarView, AcrossTasksDanglingUntriaged> custom_tab_bar_;
  raw_ptr<BrowserWindowInterface, AcrossTasksDanglingUntriaged> app_browser_ =
      nullptr;
  raw_ptr<web_app::AppBrowserController, AcrossTasksDanglingUntriaged>
      app_controller_ = nullptr;

 private:
  void Install(std::unique_ptr<web_app::WebAppInstallInfo> web_app_info) {
    const GURL start_url = web_app_info->start_url();
    webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

    ui_test_utils::UrlLoadObserver url_observer(start_url);
    app_browser_ = LaunchWebAppBrowser(app_id);
    url_observer.Wait();

    DCHECK(app_browser_);
    DCHECK(app_browser_ != browser());

    app_controller_ = web_app::AppBrowserController::From(app_browser_);
    DCHECK(app_controller_);
  }

  // TODO(https://crbug.com/423465927): Explore a better approach to make the
  // existing tests run with the prewarm feature enabled.
  test::ScopedPrewarmFeatureList prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::kDisabled};
  base::test::ScopedFeatureList feature_list_;
};

// Check the custom tab bar is not instantiated for a tabbed browser window.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       IsNotCreatedInTabbedBrowser) {
  EXPECT_EQ(browser()->GetType(), BrowserWindowInterface::Type::TYPE_NORMAL);
  EXPECT_TRUE(browser_view_->GetIsNormalType());
  EXPECT_FALSE(custom_tab_bar_);
}

IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest, IsNotCreatedInPopup) {
  BrowserWindowInterface* popup = OpenPopup(
      browser_view_->GetActiveWebContents(), GURL("http://example.com"));
  EXPECT_TRUE(popup);

  BrowserView* popup_view = BrowserView::GetBrowserViewForBrowser(popup);

  // The popup should be in a new window.
  EXPECT_NE(browser_view_, popup_view);

  // Popups are not the normal browser view.
  EXPECT_FALSE(popup_view->GetIsNormalType());
  EXPECT_EQ(popup->GetType(), BrowserWindowInterface::Type::TYPE_POPUP);
  // Popups should not have a custom tab bar view.
  EXPECT_FALSE(popup_view->toolbar()->custom_tab_bar());
}

IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       BackToAppButtonIsNotVisibleInOutOfScopePopups) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  const GURL out_of_scope_url = GURL("https://example.com");

  InstallBookmark(app_url);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);

  BrowserWindowInterface* popup_browser =
      OpenPopup(app_view->GetActiveWebContents(), out_of_scope_url);
  EXPECT_EQ(popup_browser->GetType(),
            BrowserWindowInterface::Type::TYPE_APP_POPUP);

  // Out of scope, so custom tab bar should be shown.
  EXPECT_TRUE(web_app::AppBrowserController::From(popup_browser)
                  ->ShouldShowCustomTabBar());

  // As the popup was opened out of scope the close button should not be shown.
  EXPECT_FALSE(BrowserView::GetBrowserViewForBrowser(popup_browser)
                   ->toolbar()
                   ->custom_tab_bar()
                   ->close_button_for_testing()
                   ->GetVisible());
}

// Check the custom tab will be used for a Desktop PWA.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest, IsUsedForDesktopPWA) {
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  InstallPWA(url);

  EXPECT_TRUE(app_browser_);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  EXPECT_NE(app_view, browser_view_);

  EXPECT_FALSE(app_view->GetIsNormalType());
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  // Custom tab bar should be created.
  EXPECT_TRUE(app_view->toolbar()->custom_tab_bar());
}

// Check the CustomTabBarView appears when a PWA window attempts to load
// insecure content.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest, ShowsWithMixedContent) {
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  InstallPWA(url);

  ASSERT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  CustomTabBarView* bar = BrowserView::GetBrowserViewForBrowser(app_browser_)
                              ->toolbar()
                              ->custom_tab_bar();
  EXPECT_FALSE(bar->GetVisible());
  EXPECT_TRUE(ExecJs(app_browser_->GetTabStripModel()->GetActiveWebContents(),
                     R"(
      let img = document.createElement('img');
      img.src = 'http://not-secure.com';
      document.body.appendChild(img);
    )"));
  EXPECT_TRUE(bar->GetVisible());
  EXPECT_EQ(bar->title_for_testing(), u"Google");
  EXPECT_EQ(bar->location_for_testing() + u"/",
            base::ASCIIToUTF16(embedded_https_test_server()
                                   .GetURL("app.com", "/ssl")
                                   .DeprecatedGetOriginAsURL()
                                   .spec()));
  EXPECT_FALSE(bar->close_button_for_testing()->GetVisible());
}

// The custom tab bar should update with the title and location of the current
// page.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest, TitleAndLocationUpdate) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");

  // This url is out of scope, because the CustomTabBar is not updated when it
  // is not shown.
  const GURL navigate_to =
      embedded_https_test_server().GetURL("app.com", "/simple.html");

  InstallPWA(app_url);

  EXPECT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  EXPECT_NE(app_view, browser_view_);

  SetTitleAndLocation(app_view->GetActiveWebContents(), u"FooBar", navigate_to);

  std::string expected_origin = navigate_to.DeprecatedGetOriginAsURL().spec();
  EXPECT_EQ(
      base::ASCIIToUTF16(expected_origin),
      app_view->toolbar()->custom_tab_bar()->location_for_testing() + u"/");
  EXPECT_EQ(u"FooBar",
            app_view->toolbar()->custom_tab_bar()->title_for_testing());
}

// If the page doesn't specify a title, we should use the origin.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       UsesLocationInsteadOfEmptyTitles) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  InstallPWA(app_url);

  EXPECT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  EXPECT_NE(app_view, browser_view_);

  // Empty title should use location.
  SetTitleAndLocation(app_view->GetActiveWebContents(), std::u16string(),
                      GURL("http://example.test/"));
  EXPECT_EQ(u"example.test",
            app_view->toolbar()->custom_tab_bar()->location_for_testing());
  EXPECT_EQ(u"example.test",
            app_view->toolbar()->custom_tab_bar()->title_for_testing());
}

// Closing the CCT should take you back to the last in scope url.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       OutOfScopeUrlShouldBeClosable) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  InstallPWA(app_url);

  EXPECT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  auto* web_contents = app_view->GetActiveWebContents();
  EXPECT_NE(app_view, browser_view_);

  // Perform an inscope navigation.
  const GURL other_app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/blank_page.html");
  NavigateAndWait(web_contents, other_app_url);
  EXPECT_FALSE(app_controller_->ShouldShowCustomTabBar());

  // Navigate out of scope.
  NavigateAndWait(web_contents, GURL("http://example.test/"));
  EXPECT_TRUE(app_controller_->ShouldShowCustomTabBar());

  // Simulate clicking the close button and wait for navigation to finish.
  content::TestNavigationObserver nav_observer(web_contents);
  app_view->toolbar()->custom_tab_bar()->GoBackToAppForTesting();
  nav_observer.Wait();

  // The app should be on the last in scope url we visited.
  EXPECT_EQ(other_app_url, web_contents->GetLastCommittedURL());
}

// Right-click menu on CustomTabBar should have Copy URL option.
// Disabled on Mac because Mac's native menu is synchronous.
#if !BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       RightClickMenuShowsCopyUrl) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  InstallPWA(app_url);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  auto* web_contents = app_view->GetActiveWebContents();

  // Navigate out of scope.
  NavigateAndWait(web_contents, GURL("http://example.test/"));
  EXPECT_TRUE(app_controller_->ShouldShowCustomTabBar());

  // Show the right-click context menu.
  app_view->toolbar()->custom_tab_bar()->ShowContextMenu(
      gfx::Point(), ui::mojom::MenuSourceType::kMouse);

  content::BrowserTestClipboardScope test_clipboard_scope;
  // Activate the first and only context menu item: IDC_COPY_URL.
  app_view->toolbar()
      ->custom_tab_bar()
      ->context_menu_for_testing()
      ->ActivatedAt(0);

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string result = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, /* data_dst = */ nullptr);
  EXPECT_EQ(result, u"http://example.test/");
}
#endif  // !BUILDFLAG(IS_MAC)

// Paths above the launch url should be out of scope and should be closable from
// the CustomTabBar.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       ScopeAboveLaunchURLShouldBeOutOfScopeAndClosable) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  InstallPWA(app_url);

  EXPECT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  auto* web_contents = app_view->GetActiveWebContents();
  EXPECT_NE(app_view, browser_view_);

  // Navigate to a different page in the app scope, so we have something to come
  // back to.
  const GURL other_app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/blank_page.html");
  NavigateAndWait(web_contents, other_app_url);
  EXPECT_FALSE(app_controller_->ShouldShowCustomTabBar());

  // Navigate above the scope of the app, on the same origin.
  NavigateAndWait(web_contents, embedded_https_test_server().GetURL(
                                    "app.com", "/accessibility_fail.html"));
  EXPECT_TRUE(app_controller_->ShouldShowCustomTabBar());

  // Simulate clicking the close button and wait for navigation to finish.
  content::TestNavigationObserver nav_observer(web_contents);
  app_view->toolbar()->custom_tab_bar()->GoBackToAppForTesting();
  nav_observer.Wait();

  // The app should be on the last in scope url we visited.
  EXPECT_EQ(other_app_url, web_contents->GetLastCommittedURL());
}

// When there are no in scope urls to navigate back to, closing the custom tab
// bar should navigate to the app's launch url.
IN_PROC_BROWSER_TEST_F(
    CustomTabBarViewBrowserTest,
    WhenNoHistoryIsInScopeCloseShouldNavigateToAppLaunchURL) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  InstallPWA(app_url);

  EXPECT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  auto* web_contents = app_view->GetActiveWebContents();
  EXPECT_NE(app_view, browser_view_);

  {
    // Do a state replacing navigation, so we don't have any in scope urls in
    // history.
    content::TestNavigationObserver nav_observer(web_contents);
    EXPECT_TRUE(content::ExecJs(
        web_contents, "window.location.replace('http://example.com');"));
    nav_observer.Wait();
    EXPECT_TRUE(app_controller_->ShouldShowCustomTabBar());
  }
  {
    // Simulate clicking the close button and wait for navigation to finish.
    content::TestNavigationObserver nav_observer(web_contents);
    app_view->toolbar()->custom_tab_bar()->GoBackToAppForTesting();
    nav_observer.Wait();
  }
  // The app should be on the last in scope url we visited.
  EXPECT_EQ(app_url, web_contents->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       OriginsWithEmojiArePunyCoded) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  const GURL navigate_to = GURL("https://🔒.example/ssl/blank_page.html");

  InstallPWA(app_url);

  EXPECT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  EXPECT_NE(app_view, browser_view_);

  SetTitleAndLocation(app_view->GetActiveWebContents(), u"FooBar", navigate_to);

  EXPECT_EQ(u"https://xn--lv8h.example",
            app_view->toolbar()->custom_tab_bar()->location_for_testing());
  EXPECT_EQ(u"FooBar",
            app_view->toolbar()->custom_tab_bar()->title_for_testing());
}

IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       OriginsWithNonASCIICharactersDisplayNormally) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  const GURL navigate_to = GURL("https://ΐ.example/ssl/blank_page.html");

  InstallPWA(app_url);

  EXPECT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  EXPECT_NE(app_view, browser_view_);

  SetTitleAndLocation(app_view->GetActiveWebContents(), u"FooBar", navigate_to);

  EXPECT_EQ(u"https://ΐ.example",
            app_view->toolbar()->custom_tab_bar()->location_for_testing());
  EXPECT_EQ(u"FooBar",
            app_view->toolbar()->custom_tab_bar()->title_for_testing());
}

IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       BackToAppButtonIsNotVisibleInScope) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // We install over http because it's the easiest way to get a custom tab bar
  // in scope. A PWA won't be installed over http in the real world (it'd make a
  // shortcut app instead).
  const GURL app_url =
      embedded_test_server()->GetURL("app.com", "/ssl/google.html");
  const GURL out_of_scope_url = GURL("https://example.com");

  InstallPWA(app_url);

  EXPECT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  EXPECT_NE(app_view, browser_view_);
  content::WebContents* web_contents = app_view->GetActiveWebContents();

  // Insecure site, so should show custom tab bar.
  EXPECT_TRUE(app_view->toolbar()->custom_tab_bar()->GetVisible());
  // In scope, so don't show close button.
  EXPECT_FALSE(app_view->toolbar()
                   ->custom_tab_bar()
                   ->close_button_for_testing()
                   ->GetVisible());

  NavigateAndWait(web_contents, out_of_scope_url);

  // Out of scope, show the custom tab bar.
  EXPECT_TRUE(app_view->toolbar()->custom_tab_bar()->GetVisible());
  // Out of scope, show the close button.
  EXPECT_TRUE(app_view->toolbar()
                  ->custom_tab_bar()
                  ->close_button_for_testing()
                  ->GetVisible());

  // Simulate clicking the close button and wait for navigation to finish.
  content::TestNavigationObserver nav_observer(web_contents);
  app_view->toolbar()->custom_tab_bar()->GoBackToAppForTesting();
  nav_observer.Wait();

  // Insecure site, show the custom tab bar.
  EXPECT_TRUE(app_view->toolbar()->custom_tab_bar()->GetVisible());
  // In scope, hide the close button.
  EXPECT_FALSE(app_view->toolbar()
                   ->custom_tab_bar()
                   ->close_button_for_testing()
                   ->GetVisible());
}

IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       BackToAppButtonIsNotVisibleInBookmarkAppOnOrigin) {
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL app_url =
      embedded_test_server()->GetURL("app.com", "/ssl/google.html");
  const GURL out_of_scope_url = GURL("https://example.com");

  InstallBookmark(app_url);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  EXPECT_NE(app_view, browser_view_);

  // Insecure site, so should show custom tab bar.
  EXPECT_TRUE(app_view->toolbar()->custom_tab_bar()->GetVisible());
  // On origin, so don't show close button.
  EXPECT_FALSE(app_view->toolbar()
                   ->custom_tab_bar()
                   ->close_button_for_testing()
                   ->GetVisible());

  NavigateAndWait(app_view->GetActiveWebContents(), out_of_scope_url);

  // Off origin, show the custom tab bar.
  EXPECT_TRUE(app_view->toolbar()->custom_tab_bar()->GetVisible());
  // Off origin, show the close button.
  EXPECT_TRUE(app_view->toolbar()
                  ->custom_tab_bar()
                  ->close_button_for_testing()
                  ->GetVisible());
}

// Verify that interstitials that hide origin have their preference respected.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest, InterstitialCanHideOrigin) {
  ASSERT_TRUE(embedded_test_server()->Start());

  InstallPWA(
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html"));
  EXPECT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  EXPECT_NE(app_view, browser_view_);

  content::WebContents* contents = app_view->GetActiveWebContents();

  // Verify origin is blanked on interstitial.
  UrlHidingWebContentsObserver blocker(contents);
  SetTitleAndLocation(contents, u"FooBar",
                      embedded_https_test_server().GetURL("/simple.html"));

  EXPECT_EQ(std::u16string(),
            app_view->toolbar()->custom_tab_bar()->location_for_testing());
  EXPECT_FALSE(
      app_view->toolbar()->custom_tab_bar()->IsShowingOriginForTesting());

  // Verify origin returns when interstitial is gone.
  blocker.StopBlocking();
  SetTitleAndLocation(contents, u"FooBar2",
                      embedded_https_test_server().GetURL("/title1.html"));

  EXPECT_NE(std::u16string(),
            app_view->toolbar()->custom_tab_bar()->location_for_testing());
  EXPECT_TRUE(
      app_view->toolbar()->custom_tab_bar()->IsShowingOriginForTesting());
}

// Verify that blob URLs are displayed in the location text.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest, BlobUrlLocation) {
  InstallPWA(embedded_https_test_server().GetURL("/simple.html"));
  EXPECT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);
  BrowserView* app_browser_view =
      BrowserView::GetBrowserViewForBrowser(app_browser_);
  EXPECT_NE(app_browser_view, browser_view_);
  content::WebContents* web_contents =
      app_browser_->GetTabStripModel()->GetActiveWebContents();

  content::TestNavigationObserver nav_observer(
      web_contents,
      /*expected_number_of_navigations=*/1);
  std::string script =
      "window.open("
      "    URL.createObjectURL("
      "        new Blob([], {type: 'text/html'})"
      "    ),"
      "    '_self');";
  EXPECT_TRUE(content::ExecJs(web_contents, script));
  nav_observer.Wait();

  EXPECT_EQ(
      app_browser_view->toolbar()->custom_tab_bar()->location_for_testing() +
          u"/",
      base::ASCIIToUTF16(embedded_https_test_server().GetURL("/").spec()));
  EXPECT_EQ(app_browser_view->toolbar()
                ->custom_tab_bar()
                ->GetLocationElideBehaviorForTesting(),
            gfx::ElideBehavior::ELIDE_HEAD);
}

// Verify that navigating to an opaque-origin URL (like about:blank with a
// crafted fragment) strips the fragment and uses tail elision rather than
// head elision, preventing origin spoofing.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       AboutBlankWithFragmentDoesNotSpoofOrigin) {
  InstallPWA(
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html"));
  ASSERT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  content::WebContents* web_contents = app_view->GetActiveWebContents();
  CustomTabBarView* bar = app_view->toolbar()->custom_tab_bar();

  NavigateAndWait(web_contents,
                  GURL("about:blank#////////////////https://victim.com/login"));

  EXPECT_TRUE(bar->GetVisible());
  EXPECT_EQ(bar->location_for_testing(), u"about:blank");
  EXPECT_EQ(bar->GetLocationElideBehaviorForTesting(),
            gfx::ElideBehavior::ELIDE_TAIL);

  // Navigating to a hierarchical HTTPS URL should use head elision.
  NavigateAndWait(web_contents, GURL("https://example.com/path"));
  EXPECT_TRUE(bar->GetVisible());
  EXPECT_EQ(bar->location_for_testing(), u"https://example.com");
  EXPECT_EQ(bar->GetLocationElideBehaviorForTesting(),
            gfx::ElideBehavior::ELIDE_HEAD);
}

// Check that the CustomTabBarView security chip updates when the visible
// security state changes while the bar is already visible, without breaking
// page action updates in the web app frame toolbar (b/517407917, b/565727775).
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       SecurityChipUpdatesOnVisibleSecurityStateChange) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  InstallPWA(app_url);
  ASSERT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  CustomTabBarView* bar = app_view->toolbar()->custom_tab_bar();
  ASSERT_TRUE(bar);
  content::WebContents* contents = app_view->GetActiveWebContents();

  // In-scope: custom tab bar is not shown.
  EXPECT_FALSE(app_controller_->ShouldShowCustomTabBar());
  EXPECT_FALSE(bar->GetVisible());

  // Navigate off-scope to a secure HTTPS page. Custom tab bar becomes visible.
  const GURL offscope_url = embedded_https_test_server().GetURL(
      "example.com", "/ssl/blank_page.html");
  NavigateAndWait(contents, offscope_url);

  EXPECT_TRUE(app_controller_->ShouldShowCustomTabBar());
  EXPECT_TRUE(bar->GetVisible());

  LocationIconView* icon = bar->location_icon_view();
  ASSERT_TRUE(icon);

  // Baseline: model says SECURE, and displayed chip is in sync.
  EXPECT_EQ(security_state::SECURE,
            bar->GetLocationBarModel()->GetSecurityLevel());
  EXPECT_FALSE(icon->HasSecurityStateChanged());
  EXPECT_TRUE(icon->GetText().empty());
  EXPECT_FALSE(icon->ShouldShowLabel());
  EXPECT_FALSE(app_view->UpdateToolbarSecurityState());

  // Trigger a visible security state change by loading mixed content.
  SecurityStateWaiter sec_waiter(contents);
  EXPECT_TRUE(content::ExecJs(contents, R"(
      let img = document.createElement('img');
      img.src = 'http://sample-image.test/img.png';
      document.body.appendChild(img);
    )"));
  sec_waiter.Wait();

  // The model now reports a non-SECURE security level.
  const security_state::SecurityLevel new_level =
      bar->GetLocationBarModel()->GetSecurityLevel();
  EXPECT_NE(security_state::SECURE, new_level);

  // The custom tab bar chip should update and remain in sync with the model.
  EXPECT_FALSE(icon->HasSecurityStateChanged());
  EXPECT_EQ(icon->GetShowText(), icon->ShouldShowLabel());
  EXPECT_FALSE(app_view->UpdateToolbarSecurityState());

  // Verify that the web app frame toolbar's page action icons (such as Zoom)
  // remain connected to the active tab's PageActionController (b/565727775).
  page_actions::PageActionViewInterface* zoom_action =
      app_view->toolbar_button_provider()->GetPageActionViewInterface(
          kActionShowZoomBubble);
  ASSERT_TRUE(zoom_action);
  views::View* zoom_view = zoom_action->GetBubbleAnchor().GetIfView();
  ASSERT_TRUE(zoom_view);
  EXPECT_FALSE(zoom_view->GetVisible());

  chrome::Zoom(app_browser_, content::PAGE_ZOOM_IN);
  EXPECT_TRUE(zoom_view->GetVisible());
}

// Verify that when a cross-origin frame inside an installed PWA window opens a
// popup or new app window and replaces its initial document via
// document.open() + document.write() (aborting the pending navigation so both
// visible_url and last_committed_url are empty), the CustomTabBarView is shown
// and displays the opener's committed origin rather than hiding the origin line
// or omitting the bar (b/580569850).
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       WindowOpenDocumentWriteCrossOriginShowsOriginBar) {
  // Install at the server root so that /hung is in scope. The opened URLs never
  // respond, so the navigation can never commit over the written document and
  // race the assertions below.
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/simple.html");
  const GURL in_scope_hung_url =
      embedded_https_test_server().GetURL("app.com", "/hung");
  const GURL out_of_scope_hung_url =
      embedded_https_test_server().GetURL("other.com", "/hung");
  const GURL cross_origin_frame_url = embedded_https_test_server().GetURL(
      "example.com", "/ssl/blank_page.html");

  InstallPWA(app_url);
  ASSERT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  content::WebContents* app_contents = app_view->GetActiveWebContents();
  EXPECT_FALSE(app_controller_->ShouldShowCustomTabBar());

  // Embed a cross-origin iframe inside the in-scope app window.
  content::TestNavigationObserver iframe_nav_observer(app_contents);
  ASSERT_TRUE(content::ExecJs(
      app_contents,
      content::JsReplace("const f = document.createElement('iframe');"
                         "f.src = $1;"
                         "document.body.appendChild(f);",
                         cross_origin_frame_url)));
  iframe_nav_observer.Wait();

  content::RenderFrameHost* cross_origin_rfh =
      content::ChildFrameAt(app_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(cross_origin_rfh);
  ASSERT_TRUE(cross_origin_rfh->GetLastCommittedOrigin().IsSameOriginWith(
      cross_origin_frame_url));

  const std::u16string expected_location =
      web_app::AppBrowserController::FormatUrlOrigin(
          cross_origin_frame_url, url_formatter::kFormatUrlOmitDefaults);
  const std::u16string spoofed_title = u"accounts.google.com";

  // Opens `target_url` from the cross-origin frame, writes into the new window
  // and verifies the custom tab bar reveals the opener's origin.
  auto open_write_and_check = [&](const GURL& target_url,
                                  std::string_view target_name,
                                  std::string_view features,
                                  BrowserWindowInterface::Type expected_type) {
    ui_test_utils::BrowserCreatedObserver browser_created_observer;
    EXPECT_TRUE(content::ExecJs(
        cross_origin_rfh,
        content::JsReplace("const w = window.open($1, $2, $3);"
                           "w.document.open();"
                           "w.document.write('<!doctype html><h1>Spoof</h1>');"
                           "w.document.close();"
                           "w.document.title = 'accounts.google.com';",
                           target_url, target_name, features)));
    BrowserWindowInterface* new_browser = browser_created_observer.Wait();
    EXPECT_EQ(new_browser->GetType(), expected_type);
    BrowserView* new_view = BrowserView::GetBrowserViewForBrowser(new_browser);
    content::WebContents* new_contents = new_view->GetActiveWebContents();
    CustomTabBarView* bar = new_view->toolbar()->custom_tab_bar();
    web_app::AppBrowserController* controller =
        web_app::AppBrowserController::From(new_browser);
    ASSERT_TRUE(controller);

    // Poll instead of observing: the title update may already have been
    // applied to the bar before an observer could be installed.
    EXPECT_TRUE(base::test::RunUntil(
        [&] { return bar->title_for_testing() == spoofed_title; }));

    EXPECT_TRUE(new_contents->GetLastCommittedURL().is_empty());
    EXPECT_TRUE(new_contents->GetVisibleURL().is_empty());
    EXPECT_TRUE(controller->ShouldShowCustomTabBar());
    EXPECT_TRUE(bar->GetVisible());
    EXPECT_TRUE(bar->IsShowingOriginForTesting());
    EXPECT_EQ(bar->location_for_testing(), expected_location);
    EXPECT_EQ(bar->title_for_testing(), spoofed_title);
    EXPECT_EQ(bar->GetLocationElideBehaviorForTesting(),
              gfx::ElideBehavior::ELIDE_HEAD);
    EXPECT_TRUE(bar->location_icon_view()->GetVisible());
  };

  {
    SCOPED_TRACE("popup, in-scope URL");
    open_write_and_check(in_scope_hung_url, "", "popup,width=400,height=400",
                         BrowserWindowInterface::Type::TYPE_APP_POPUP);
  }
  {
    SCOPED_TRACE("popup, out-of-scope URL");
    open_write_and_check(out_of_scope_hung_url, "",
                         "popup,width=400,height=400",
                         BrowserWindowInterface::Type::TYPE_APP_POPUP);
  }
  {
    SCOPED_TRACE("_blank, in-scope URL");
    open_write_and_check(in_scope_hung_url, "_blank", "",
                         BrowserWindowInterface::Type::TYPE_APP);
  }
}

// Verify that when an opaque-origin frame (such as a sandboxed iframe with
// allow-popups-to-escape-sandbox) opens a popup and writes into it via
// document.open() + document.write(), the CustomTabBarView is shown and falls
// back to displaying "about:blank" with tail elision. Covers both an aborted
// in-scope navigation and a javascript: URL that never reaches the browser,
// with the page severing window.opener afterwards.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       WindowOpenDocumentWriteOpaqueOriginShowsAboutBlank) {
  // Install at the server root so that /hung is in scope; see the cross-origin
  // test above for why the opened URL must never respond.
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/simple.html");
  const GURL in_scope_hung_url =
      embedded_https_test_server().GetURL("app.com", "/hung");

  InstallPWA(app_url);
  ASSERT_TRUE(app_browser_);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  content::WebContents* app_contents = app_view->GetActiveWebContents();

  // Create a sandboxed iframe (opaque origin) with
  // allow-popups-to-escape-sandbox so its popup inherits the iframe's opaque
  // origin on the initial empty document rather than minting a distinct
  // sandboxed opaque origin.
  ASSERT_TRUE(content::ExecJs(
      app_contents,
      "const f = document.createElement('iframe');"
      "f.sandbox = 'allow-scripts allow-popups allow-popups-to-escape-sandbox';"
      "f.srcdoc = '<body>sandbox</body>';"
      "document.body.appendChild(f);"));
  ASSERT_TRUE(content::WaitForLoadStop(app_contents));

  content::RenderFrameHost* sandbox_rfh =
      content::ChildFrameAt(app_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(sandbox_rfh);
  ASSERT_TRUE(sandbox_rfh->GetLastCommittedOrigin().opaque());

  auto open_write_and_check = [&](const std::string& open_url_literal) {
    ui_test_utils::BrowserCreatedObserver browser_created_observer;
    EXPECT_TRUE(content::ExecJs(
        sandbox_rfh,
        "const w = window.open(" + open_url_literal +
            ", '', 'popup,width=400,height=400');"
            "w.document.open();"
            "w.document.write('<!doctype html><title>accounts.google.com"
            "</title><h1>spoof</h1>');"
            "w.document.close();"
            // Sever the opener relationship after writing; the bar must not
            // depend on it.
            "w.opener = null;"));

    BrowserWindowInterface* popup_browser = browser_created_observer.Wait();
    BrowserView* popup_view =
        BrowserView::GetBrowserViewForBrowser(popup_browser);
    CustomTabBarView* popup_bar = popup_view->toolbar()->custom_tab_bar();
    content::WebContents* popup_contents = popup_view->GetActiveWebContents();
    web_app::AppBrowserController* popup_controller =
        web_app::AppBrowserController::From(popup_browser);
    ASSERT_TRUE(popup_controller);

    // Poll instead of observing: the title update may already have been
    // applied to the bar before an observer could be installed.
    EXPECT_TRUE(base::test::RunUntil([&] {
      return popup_bar->title_for_testing() == u"accounts.google.com";
    }));
    EXPECT_TRUE(
        base::test::RunUntil([&] { return !popup_contents->HasOpener(); }));

    EXPECT_TRUE(popup_contents->GetLastCommittedURL().is_empty());
    EXPECT_TRUE(popup_contents->GetVisibleURL().is_empty());
    EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()
                    ->GetLastCommittedOrigin()
                    .opaque());
    EXPECT_TRUE(popup_controller->ShouldShowCustomTabBar());
    EXPECT_TRUE(popup_bar->GetVisible());
    EXPECT_TRUE(popup_bar->IsShowingOriginForTesting());
    EXPECT_EQ(popup_bar->title_for_testing(), u"accounts.google.com");
    EXPECT_EQ(popup_bar->location_for_testing(), u"about:blank");
    EXPECT_EQ(popup_bar->GetLocationElideBehaviorForTesting(),
              gfx::ElideBehavior::ELIDE_TAIL);
    EXPECT_TRUE(popup_bar->location_icon_view()->GetVisible());
  };

  {
    SCOPED_TRACE("aborted in-scope navigation");
    open_write_and_check(content::JsReplace("$1", in_scope_hung_url));
  }
  {
    // A javascript: URL is handled entirely in the renderer, so no navigation
    // ever starts in the browser and initial_url() stays empty.
    SCOPED_TRACE("javascript: URL");
    open_write_and_check("'javascript:void(0)'");
  }
}

// Serves the app's http:// origin and the https:// version of it on the
// default ports (via host resolver port mapping), so that
// https://app.com/... is the http-to-https scope upgrade of http://app.com/...
// exactly as in production rather than a different-port origin.
//
// Tests verify that an app installed from a plain http:// origin (a DIY
// install, e.g. via "create shortcut") cannot hide the "Not secure" custom tab
// bar by opening a popup and writing into it. The app's own pages always show
// the bar, so documents its insecure origin writes must too
// (crbug.com/585162485).
class CustomTabBarViewHttpAppBrowserTest : public CustomTabBarViewBrowserTest {
 public:
  std::vector<base::test::FeatureRef> DisabledFeatures() const override {
    // The scenario is an http-only site: with the https:// origin reachable on
    // the default port, HTTPS Upgrades would otherwise silently move the app's
    // own navigation to https://, where the bar is correctly hidden.
    std::vector<base::test::FeatureRef> features =
        CustomTabBarViewBrowserTest::DisabledFeatures();
    features.push_back(features::kHttpsUpgrades);
    features.push_back(features::kHttpsFirstBalancedMode);
    return features;
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    CustomTabBarViewBrowserTest::SetUpCommandLine(command_line);
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    ASSERT_TRUE(embedded_https_test_server().InitializeAndListen());
    // Set via the command line so out-of-process network services receive the
    // mapping at startup.
    command_line->AppendSwitchASCII(
        network::switches::kHostResolverRules,
        base::StringPrintf("MAP app.com:80 127.0.0.1:%d,"
                           "MAP app.com:443 127.0.0.1:%d",
                           embedded_test_server()->port(),
                           embedded_https_test_server().port()));
  }

  void SetUpOnMainThread() override {
    CustomTabBarViewBrowserTest::SetUpOnMainThread();
    embedded_test_server()->StartAcceptingConnections();
    embedded_https_test_server().StartAcceptingConnections();
  }

 protected:
  // A non-localhost http:// host, so the origin is not considered secure.
  const GURL app_url_{"http://app.com/simple.html"};

  // Installs and launches the http:// app.
  void InstallHttpApp() {
    InstallPWA(app_url_);
    ASSERT_TRUE(app_browser_);
    ASSERT_FALSE(
        webapps::InstallableEvaluator::IsOriginConsideredSecure(app_url_));
    // The app's own in-scope page shows the bar because it is not secure.
    ASSERT_TRUE(app_controller_->ShouldShowCustomTabBar());
  }

  // Has the launched app's in-scope page open a popup with `open_url_literal`
  // (a JS expression) and write into it. Verifies the popup ends up with
  // `expected_committed_url` as both its last committed and visible URL (empty
  // when no navigation ever committed, which pins the empty-URL branch of
  // ShouldShowCustomTabBar()), and shows the custom tab bar with
  // `expected_location`: the committed about:blank URL, or the inherited
  // origin when no URL ever committed.
  void OpenPopupWriteAndExpectBar(const std::string& open_url_literal,
                                  const GURL& expected_committed_url,
                                  const std::u16string& expected_location) {
    content::WebContents* app_contents =
        BrowserView::GetBrowserViewForBrowser(app_browser_)
            ->GetActiveWebContents();
    const std::u16string spoofed_title = u"accounts.google.com";

    ui_test_utils::BrowserCreatedObserver browser_created_observer;
    EXPECT_TRUE(content::ExecJs(
        app_contents,
        "const w = window.open(" + open_url_literal +
            ", '', 'popup,width=400,height=400');"
            "w.document.open();"
            "w.document.write('<!doctype html><title>accounts.google.com"
            "</title><h1>spoof</h1>');"
            "w.document.close();"));

    BrowserWindowInterface* popup_browser = browser_created_observer.Wait();
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_APP_POPUP);
    BrowserView* popup_view =
        BrowserView::GetBrowserViewForBrowser(popup_browser);
    CustomTabBarView* popup_bar = popup_view->toolbar()->custom_tab_bar();
    content::WebContents* popup_contents = popup_view->GetActiveWebContents();
    web_app::AppBrowserController* popup_controller =
        web_app::AppBrowserController::From(popup_browser);
    ASSERT_TRUE(popup_controller);

    // Poll instead of observing: the title update may already have been
    // applied to the bar before an observer could be installed.
    EXPECT_TRUE(base::test::RunUntil(
        [&] { return popup_bar->title_for_testing() == spoofed_title; }));

    EXPECT_EQ(popup_contents->GetLastCommittedURL(), expected_committed_url);
    EXPECT_EQ(popup_contents->GetVisibleURL(), expected_committed_url);
    EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()
                    ->GetLastCommittedOrigin()
                    .IsSameOriginWith(app_url_));
    EXPECT_TRUE(popup_controller->ShouldShowCustomTabBar());
    EXPECT_TRUE(popup_bar->GetVisible());
    EXPECT_TRUE(popup_bar->IsShowingOriginForTesting());
    EXPECT_EQ(popup_bar->title_for_testing(), spoofed_title);
    EXPECT_EQ(popup_bar->location_for_testing(), expected_location);
    EXPECT_TRUE(popup_bar->location_icon_view()->GetVisible());
  }

  std::u16string app_origin_location() const {
    return web_app::AppBrowserController::FormatUrlOrigin(
        app_url_, url_formatter::kFormatUrlOmitDefaults);
  }
};

// about:blank: covered by the allowed-origin about:blank exemption.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewHttpAppBrowserTest,
                       DocumentWriteIntoAboutBlankPopupShowsBar) {
  InstallHttpApp();
  OpenPopupWriteAndExpectBar("'about:blank'", GURL(url::kAboutBlankURL),
                             u"about:blank");
}

// javascript: URL: no navigation is reported to the browser, so both URLs
// and initial_url() stay empty.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewHttpAppBrowserTest,
                       DocumentWriteIntoJavaScriptUrlPopupShowsBar) {
  InstallHttpApp();
  OpenPopupWriteAndExpectBar("'javascript:void(0)'", GURL(),
                             app_origin_location());
}

// The https:// version of an in-scope URL: passes the scheme check and the
// http-to-https scope upgrade. It must never respond, so the navigation can
// never commit over the written document.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewHttpAppBrowserTest,
                       DocumentWriteIntoHttpsUpgradePopupShowsBar) {
  const GURL https_in_scope_hung_url("https://app.com/hung");
  InstallHttpApp();
  ASSERT_TRUE(app_controller_->IsUrlInAppScope(https_in_scope_hung_url));
  OpenPopupWriteAndExpectBar(content::JsReplace("$1", https_in_scope_hung_url),
                             GURL(), app_origin_location());
}

// Verify that an in-scope document opening an app popup to an in-scope URL and
// writing to it via document.open() + document.write() continues to omit the
// custom tab bar, matching about:blank popup behavior for allowed origins.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       WindowOpenDocumentWriteSameOriginInScopeHidesOriginBar) {
  // Install at the server root so that /hung is in scope; see the cross-origin
  // test above for why the opened URL must never respond.
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/simple.html");
  const GURL in_scope_hung_url =
      embedded_https_test_server().GetURL("app.com", "/hung");

  InstallPWA(app_url);
  ASSERT_TRUE(app_browser_);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  content::WebContents* app_contents = app_view->GetActiveWebContents();

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  EXPECT_TRUE(content::ExecJs(
      app_contents,
      content::JsReplace(
          "const w = window.open($1, '', 'popup,width=400,height=400');"
          "w.document.open();"
          "w.document.write('<!doctype html><title>In-scope popup</title>');"
          "w.document.close();",
          in_scope_hung_url)));

  BrowserWindowInterface* popup_browser = browser_created_observer.Wait();
  EXPECT_EQ(popup_browser->GetType(),
            BrowserWindowInterface::Type::TYPE_APP_POPUP);
  BrowserView* popup_view =
      BrowserView::GetBrowserViewForBrowser(popup_browser);
  content::WebContents* popup_contents = popup_view->GetActiveWebContents();
  CustomTabBarView* popup_bar = popup_view->toolbar()->custom_tab_bar();
  web_app::AppBrowserController* popup_controller =
      web_app::AppBrowserController::From(popup_browser);

  // Wait for the written document's title to prove document.write() ran, then
  // verify the navigation was aborted rather than committed.
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return popup_contents->GetTitle() == u"In-scope popup"; }));
  EXPECT_TRUE(popup_contents->GetLastCommittedURL().is_empty());
  EXPECT_TRUE(popup_contents->GetVisibleURL().is_empty());
  EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .IsSameOriginWith(app_url));
  EXPECT_FALSE(popup_controller->ShouldShowCustomTabBar());
  EXPECT_FALSE(popup_bar->GetVisible());
}

// Verifies that synchronously closing all tabs in the app browser from within a
// kTextChanged accessibility event callback during
// CustomTabBarView::UpdateContents() completes cleanly without dereferencing
// the destroyed WebContents.
IN_PROC_BROWSER_TEST_F(CustomTabBarViewBrowserTest,
                       UpdateContentsHandlesSynchronousTabCloseOnTextChange) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  const GURL out_of_scope_url = embedded_https_test_server().GetURL(
      "example.com", "/ssl/blank_page.html");

  InstallPWA(app_url);
  ASSERT_TRUE(app_browser_);
  EXPECT_EQ(app_browser_->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  BrowserView* app_view = BrowserView::GetBrowserViewForBrowser(app_browser_);
  ASSERT_TRUE(app_view);
  CustomTabBarView* bar = app_view->toolbar()->custom_tab_bar();
  ASSERT_TRUE(bar);

  content::WebContents* web_contents = app_view->GetActiveWebContents();
  ASSERT_TRUE(web_contents);

  NavigateAndWait(web_contents, out_of_scope_url);
  EXPECT_TRUE(app_controller_->ShouldShowCustomTabBar());
  EXPECT_TRUE(bar->GetVisible());
  EXPECT_TRUE(bar->close_button_for_testing()->GetVisible());

  views::Label* title_label = bar->title_label_for_testing();
  ASSERT_TRUE(title_label);

  BrowserWindowInterface* app_browser = std::exchange(app_browser_, nullptr);
  app_controller_ = nullptr;
  ui_test_utils::BrowserDestroyedObserver destroyed_observer(app_browser);

  TabStripModel* tab_strip_model = app_browser->GetTabStripModel();
  web_contents->GetController().GetVisibleEntry()->SetTitle(u"Updated Title");

  bool callback_invoked = false;
  title_label->GetViewAccessibility().set_accessibility_events_callback(
      base::BindRepeating(
          [](TabStripModel* model, bool* invoked,
             const ui::AXPlatformNodeDelegate*, ax::mojom::Event event) {
            if (event == ax::mojom::Event::kTextChanged && !*invoked) {
              *invoked = true;
              model->CloseAllTabs();
              EXPECT_TRUE(model->empty());
            }
          },
          tab_strip_model, &callback_invoked));

  app_view->toolbar()->Update(/*tab=*/nullptr);
  destroyed_observer.Wait();

  EXPECT_TRUE(callback_invoked);
}
