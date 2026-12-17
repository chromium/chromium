// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/navigator/browser_navigator_browsertest.h"

#include <memory>
#include <optional>

#include "base/compiler_specific.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/file_system_access/file_system_access_features.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager_uma_helper.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_init_state.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/navigator/browser_navigator_params_utils.h"
#include "chrome/browser/ui/navigator/browser_navigator_tab_modal.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/page_info/chrome_page_info_delegate.h"
#include "chrome/browser/ui/search/ntp_test_utils.h"
#include "chrome/browser/ui/singleton_tabs.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/user_education/show_promo_in_page.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/picture_in_picture_browser_frame_view.h"
#include "chrome/browser/ui/window_feature_controller/window_feature_controller.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/blocked_content/popup_blocker_tab_helper.h"
#include "components/captive_portal/core/buildflags.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/features.h"
#include "components/omnibox/browser/tab_matcher.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/bindings_policy.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/test_frame_navigation_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "net/base/features.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/request_handler_util.h"
#include "net/test/scoped_mutually_exclusive_feature_list.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/display/screen_base.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/controls/label.h"

#if BUILDFLAG(ENABLE_CAPTIVE_PORTAL_DETECTION)
#include "components/captive_portal/content/captive_portal_tab_helper.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/shell.h"
#include "ui/display/test/display_manager_test_api.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "components/viz/common/resources/shared_image_format.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/display_color_spaces.h"
#endif  // BUILDFLAG(IS_WIN)

using content::WebContents;

namespace {

const char kExpectedTitle[] = "PASSED!";
const char16_t kExpectedTitle16[] = u"PASSED!";
const char kEchoTitleCommand[] = "/echotitle";

GURL GetGoogleURL() {
  return GURL("http://www.google.com/");
}

GURL GetSettingsURL() {
  return GURL(chrome::kChromeUISettingsURL);
}

GURL GetContentSettingsURL() {
  return GetSettingsURL().Resolve(chrome::kContentSettingsSubPage);
}

GURL GetClearBrowsingDataURL() {
  return GetSettingsURL().Resolve(chrome::kClearBrowserDataSubPage);
}

void ShowSettings(BrowserWindowInterface* browser) {
  // chrome::ShowSettings just calls ShowSettingsSubPageInTabbedBrowser on
  // non chromeos, but we want to test tab navigation here so call
  // ShowSettingsSubPageInTabbedBrowser directly.
  chrome::ShowSettingsSubPageInTabbedBrowser(browser, std::string());
}

}  // namespace

BrowserNavigatorTest::BrowserNavigatorTest() {
  scoped_feature_list_.InitWithFeatures(
      /*enabled_features*/ {features::kFileSystemAccessPersistentPermissions,
                            omnibox::internal::kWebUIOmniboxPopup,
                            omnibox::internal::kWebUIOmniboxAimPopup},
      /*disabled_features*/ {});
}

void BrowserNavigatorTest::SetUpOnMainThread() {
  InteractiveBrowserTest::SetUpOnMainThread();
  host_resolver()->AddRule("*", "127.0.0.1");
}

NavigateParams BrowserNavigatorTest::MakeNavigateParams() const {
  return MakeNavigateParams(browser());
}

NavigateParams BrowserNavigatorTest::MakeNavigateParams(
    BrowserWindowInterface* browser) const {
  NavigateParams params(browser, GetGoogleURL(), ui::PAGE_TRANSITION_LINK);
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  return params;
}

bool BrowserNavigatorTest::OpenPOSTURLInNewForegroundTabAndGetTitle(
    const GURL& url,
    const std::string& post_data,
    bool is_browser_initiated,
    std::u16string* title) {
  NavigateParams param(MakeNavigateParams());
  param.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  param.url = url;
  param.initiator_origin = url::Origin();
  param.is_renderer_initiated = !is_browser_initiated;
  param.post_data = network::ResourceRequestBody::CreateFromCopyOfBytes(
      base::as_byte_span(post_data));

  ui_test_utils::NavigateToURL(&param);
  if (!param.navigated_or_inserted_contents) {
    return false;
  }

  // Navigate() should have opened the contents in new foreground tab in the
  // current Browser.
  EXPECT_EQ(browser(), param.browser);
  EXPECT_EQ(browser()->GetTabStripModel()->GetActiveWebContents(),
            param.navigated_or_inserted_contents);
  // We should have one window, with one tab.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());

  *title = param.navigated_or_inserted_contents->GetTitle();
  return true;
}

BrowserWindowInterface* BrowserNavigatorTest::CreateEmptyBrowserForType(
    BrowserWindowInterface::Type type,
    Profile* profile) {
  BrowserWindowInterface* browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(type, profile, /*from_user_gesture=*/true));
  chrome::AddTabAt(browser, GURL(), -1, true);
  return browser;
}

BrowserWindowInterface* BrowserNavigatorTest::CreateEmptyBrowserForApp(
    Profile* profile) {
  BrowserWindowInterface* browser =
      CreateBrowserWindow(BrowserWindowCreateParams::CreateForApp(
          "Test", /*trusted_source=*/false, gfx::Rect(), profile,
          /*user_gesture=*/true));
  chrome::AddTabAt(browser, GURL(), -1, true);
  return browser;
}

std::unique_ptr<WebContents> BrowserNavigatorTest::CreateWebContents(
    bool initialize_renderer) {
  WebContents::CreateParams create_params(browser()->GetProfile());
  create_params.desired_renderer_state =
      initialize_renderer
          ? WebContents::CreateParams::kInitializeAndWarmupRendererProcess
          : WebContents::CreateParams::kOkayToHaveRendererProcess;
  return WebContents::Create(create_params);
}

void BrowserNavigatorTest::RunSuppressTest(
    ui::mojom::WindowOpenDisposition disposition) {
  GURL old_url =
      browser()->GetTabStripModel()->GetActiveWebContents()->GetURL();
  NavigateParams params(MakeNavigateParams());
  params.disposition = disposition;
  Navigate(&params);

  // Nothing should have happened as a result of Navigate();
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(old_url,
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

void BrowserNavigatorTest::RunUseNonIncognitoWindowTest(
    const GURL& url,
    const ui::PageTransition& page_transition) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();

  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, incognito_browser->GetTabStripModel()->count());

  // Navigate to the page.
  NavigateParams params(MakeNavigateParams(incognito_browser));
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  params.url = url;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.transition = page_transition;
  Navigate(&params);

  // This page should be opened in browser() window.
  EXPECT_NE(incognito_browser, params.browser);
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(url,
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

void BrowserNavigatorTest::RunDoNothingIfIncognitoIsForcedTest(
    const GURL& url) {
  BrowserWindowInterface* browser = CreateIncognitoBrowser();

  // Set kIncognitoModeAvailability to FORCED.
  PrefService* prefs1 = browser->GetProfile()->GetPrefs();
  prefs1->SetInteger(
      policy::policy_prefs::kIncognitoModeAvailability,
      static_cast<int>(policy::IncognitoModeAvailability::kForced));
  PrefService* prefs2 = browser->GetProfile()->GetOriginalProfile()->GetPrefs();
  prefs2->SetInteger(
      policy::policy_prefs::kIncognitoModeAvailability,
      static_cast<int>(policy::IncognitoModeAvailability::kForced));

  // Navigate to the page.
  NavigateParams params(MakeNavigateParams(browser));
  params.disposition = ui::mojom::WindowOpenDisposition::kOffTheRecord;
  params.url = url;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  Navigate(&params);

  // The page should not be opened.
  EXPECT_EQ(browser, params.browser);
  EXPECT_EQ(1, browser->tab_strip_model()->count());
  EXPECT_EQ(GURL(url::kAboutBlankURL),
            browser->tab_strip_model()->GetActiveWebContents()->GetURL());
}

// Subclass of TestNavigationObserver that saves ChromeNavigationUIData.
class TestNavigationUIDataObserver : public content::TestNavigationObserver {
 public:
  // Creates an observer that watches navigations to |target_url| on
  // existing and newly added WebContents.
  explicit TestNavigationUIDataObserver(const GURL& target_url)
      : content::TestNavigationObserver(target_url) {
    WatchExistingWebContents();
    StartWatchingNewWebContents();
  }

  const ChromeNavigationUIData* last_navigation_ui_data() const {
    return static_cast<ChromeNavigationUIData*>(last_navigation_ui_data_.get());
  }

 private:
  void OnDidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    last_navigation_ui_data_ =
        navigation_handle->GetNavigationUIData()->Clone();
    content::TestNavigationObserver::OnDidFinishNavigation(navigation_handle);
  }

  std::unique_ptr<content::NavigationUIData> last_navigation_ui_data_;
};

BrowserWindowInterface* BrowserNavigatorTest::NavigateHelper(
    const GURL& url,
    BrowserWindowInterface* browser,
    ui::mojom::WindowOpenDisposition disposition,
    bool wait_for_navigation,
    WebContents* expected_contents) {
  // If this should navigate the current tab, than assume that the WebContents
  // will be the same one.  This is a convenience for the common case.
  if (disposition == ui::mojom::WindowOpenDisposition::kCurrentTab) {
    EXPECT_FALSE(expected_contents);
    expected_contents = browser->GetTabStripModel()->GetActiveWebContents();
  }
  std::optional<ui_test_utils::AllBrowserTabAddedWaiter> new_tab_observer;
  std::optional<content::LoadStopObserver> load_stop_observer;
  if (wait_for_navigation) {
    if (expected_contents) {
      load_stop_observer.emplace(expected_contents);
    } else {
      new_tab_observer.emplace(1);
    }
  }

  NavigateParams params(MakeNavigateParams(browser));
  params.disposition = disposition;
  params.url = url;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  Navigate(&params);

  if (load_stop_observer) {
    load_stop_observer->Wait();
  }
  if (new_tab_observer) {
    new_tab_observer->Wait();
  }

  return params.browser;
}

namespace {

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       ChromePagesRejectDisallowedWindowCreation) {
  Profile* profile = browser()->GetProfile();
  Profile* incognito_profile = profile->GetPrimaryOTRProfile(
      /*create_if_needed=*/true);
  IncognitoModePrefs::SetAvailability(
      profile->GetPrefs(), policy::IncognitoModeAvailability::kDisabled);
  ASSERT_EQ(BrowserWindowInterface::CreationStatus::kErrorProfileUnsuitable,
            GetBrowserWindowCreationStatusForProfile(*incognito_profile));
  const size_t browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();

  chrome::ShowSettingsSubPageForProfile(incognito_profile, std::string());
  chrome::ShowPageWithPromoForProfile(incognito_profile,
                                      ShowPromoInPage::Params());
  chrome::ShowSharedTabGroupActivity(incognito_profile);
  ShowSingletonTab(incognito_profile, GetSettingsURL());
  ShowSingletonTabOverwritingNTP(incognito_profile, GetSettingsURL());

  EXPECT_EQ(browser_count, GlobalBrowserCollection::GetInstance()->GetSize());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       RejectedNormalWindowDoesNotNavigateIncognito) {
  Profile* profile = browser()->GetProfile();
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  CloseBrowserSynchronously(browser());
  MarkProfileDirectoryForDeletion(profile->GetPath());
  ASSERT_EQ(BrowserWindowInterface::CreationStatus::kErrorProfileUnsuitable,
            GetBrowserWindowCreationStatusForProfile(*profile));
  content::WebContents* contents =
      incognito_browser->GetTabStripModel()->GetActiveWebContents();
  const GURL original_url = contents->GetLastCommittedURL();

  NavigateParams params(MakeNavigateParams(incognito_browser));
  params.url = GetSettingsURL();
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  EXPECT_FALSE(Navigate(&params));

  EXPECT_EQ(nullptr, params.browser);
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, incognito_browser->GetTabStripModel()->count());
  EXPECT_EQ(original_url, contents->GetLastCommittedURL());
}

// This test verifies that when a navigation occurs within a tab, the tab count
// of the Browser remains the same and the current tab bears the loaded URL.
// Note that network URLs are not actually loaded in tests, so this also tests
// that error pages leave the intended URL in the address bar.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_CurrentTab) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetGoogleURL()));
  EXPECT_EQ(GetGoogleURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
  // We should have one window with one tab.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
}

// This test verifies that a singleton tab is refocused if one is already opened
// in another or an existing window, or added if it is not.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_SingletonTabExisting) {
  const GURL singleton_url1("http://maps.google.com/");

  chrome::AddSelectedTabWithURL(browser(), singleton_url1,
                                ui::PAGE_TRANSITION_LINK);
  chrome::AddSelectedTabWithURL(browser(), GetGoogleURL(),
                                ui::PAGE_TRANSITION_LINK);

  // We should have one browser with 3 tabs, the 3rd selected.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(3, browser()->GetTabStripModel()->count());
  EXPECT_EQ(2, browser()->GetTabStripModel()->active_index());

  // Navigate to singleton_url1.
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  params.url = singleton_url1;
  Navigate(&params);

  // The middle tab should now be selected.
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(1, browser()->GetTabStripModel()->active_index());

  // No tab contents should have been created
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(3, browser()->GetTabStripModel()->count());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_SingletonTabNoneExisting) {
  const GURL singleton_url1("http://maps.google.com/");

  // We should have one browser with 1 tab.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(0, browser()->GetTabStripModel()->active_index());

  // Navigate to singleton_url1.
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  params.url = singleton_url1;
  Navigate(&params);

  // We should now have 2 tabs, the 2nd one selected.
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, browser()->GetTabStripModel()->active_index());
}

// This test verifies that when a navigation results in a foreground tab, the
// tab count of the Browser increases and the selected tab shifts to the new
// foreground tab.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_NewForegroundTab) {
  WebContents* old_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);
  EXPECT_NE(old_contents,
            browser()->GetTabStripModel()->GetActiveWebContents());
  EXPECT_EQ(browser()->GetTabStripModel()->GetActiveWebContents(),
            params.navigated_or_inserted_contents);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
}

// This test verifies that when a navigation results in a background tab, the
// tab count of the Browser increases but the selected tab remains the same.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_NewBackgroundTab) {
  WebContents* old_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  Navigate(&params);
  WebContents* new_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  // The selected tab should have remained unchanged, since the new tab was
  // opened in the background.
  EXPECT_EQ(old_contents, new_contents);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
}

// This test verifies that when a navigation requiring a new foreground tab
// occurs in a Browser that cannot host multiple tabs, the new foreground tab
// is created in an existing compatible Browser.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_IncompatibleWindow_Existing) {
  // Open a foreground tab in a window that cannot open popups when there is an
  // existing compatible window somewhere else that they can be opened within.
  BrowserWindowInterface* popup = CreateEmptyBrowserForType(
      BrowserWindowInterface::TYPE_POPUP, browser()->GetProfile());
  NavigateParams params(MakeNavigateParams(popup));
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);

  // Navigate() should have opened the tab in a different browser since the
  // one we supplied didn't support additional tabs.
  EXPECT_NE(popup, params.browser);

  // Since browser() is an existing compatible tabbed browser, it should have
  // opened the tab there.
  EXPECT_EQ(browser(), params.browser);

  // We should be left with 2 windows, the popup with one tab and the browser()
  // provided by the framework with two.
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, popup->GetTabStripModel()->count());
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
}

// This test verifies that when a navigation requiring a new foreground tab
// occurs in a Browser that cannot host multiple tabs and no compatible Browser
// that can is open, a compatible Browser is created.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_IncompatibleWindow_NoExisting) {
  // We want to simulate not being able to find an existing window compatible
  // with our non-tabbed browser window so Navigate() is forced to create a
  // new compatible window. Because browser() supplied by the in-process
  // browser testing framework is compatible with browser()->GetProfile(), we
  // need a different profile, and creating a popup window with an incognito
  // profile is a quick and dirty way of achieving this.
  BrowserWindowInterface* popup = CreateEmptyBrowserForType(
      BrowserWindowInterface::TYPE_POPUP,
      browser()->GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true));
  NavigateParams params(MakeNavigateParams(popup));
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);

  // Navigate() should have opened the tab in a different browser since the
  // one we supplied didn't support additional tabs.
  EXPECT_NE(popup, params.browser);

  // This time, browser() is _not_ compatible with popup since it is not an
  // incognito window.
  EXPECT_NE(browser(), params.browser);

  // We should have three windows, each with one tab:
  // 1. the browser() provided by the framework (unchanged in this test)
  // 2. the incognito popup we created originally
  // 3. the new incognito tabbed browser that was created by Navigate().
  EXPECT_EQ(3u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, popup->GetTabStripModel()->count());
  EXPECT_EQ(1, params.browser->GetTabStripModel()->count());
  EXPECT_EQ(params.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_NORMAL);
  EXPECT_TRUE(BrowserWindow::FromBrowser(params.browser)->IsToolbarVisible());
}

// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kNewPopup` from a normal Browser results
// in a new Browser with TYPE_POPUP.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_NewPopup) {
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  params.window_features.bounds = gfx::Rect(0, 0, 200, 200);
  // Wait for new popup to to load and gain focus.
  ui_test_utils::NavigateToURL(&params);

  // Navigate() should have opened a new, focused popup window, with a toolbar.
  EXPECT_NE(browser(), params.browser);
#if 0
  // TODO(stevenjb): Enable this test. See: crbug.com/41360906
  EXPECT_TRUE(browser->GetWindow()->IsActive());
#endif
  EXPECT_EQ(params.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_POPUP);
  EXPECT_TRUE(BrowserWindow::FromBrowser(params.browser)->IsToolbarVisible());

  // We should have two windows, the browser() provided by the framework and the
  // new popup window.
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, params.browser->GetTabStripModel()->count());
}

// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kNewPopup` from a (kind of app) Browser
// results in a new Browser with TYPE_APP_POPUP.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_NewPopup_ExtensionId) {
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  params.app_id = "extensionappid";
  params.window_features.bounds = gfx::Rect(0, 0, 200, 200);
  // Wait for new popup to to load and gain focus.
  ui_test_utils::NavigateToURL(&params);

  // Navigate() should have opened a new, focused TYPE_APP_POPUP window with no
  // toolbar.
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(params.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_APP_POPUP);
  EXPECT_FALSE(BrowserWindow::FromBrowser(params.browser)->IsToolbarVisible());

  // We should have two windows, the browser() provided by the framework and the
  // new popup window.
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, params.browser->GetTabStripModel()->count());
}

// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kNewPopup` from a normal popup results in
// a new Browser with TYPE_POPUP.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_NewPopupFromPopup) {
  // Open a popup.
  NavigateParams params1(MakeNavigateParams());
  params1.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  params1.window_features.bounds = gfx::Rect(0, 0, 200, 200);
  Navigate(&params1);
  // Open another popup.
  NavigateParams params2(MakeNavigateParams(params1.browser));
  params2.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  params2.window_features.bounds = gfx::Rect(0, 0, 200, 200);
  Navigate(&params2);

  // Navigate() should have opened a new normal popup window.
  EXPECT_NE(params1.browser, params2.browser);
  EXPECT_EQ(params2.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_POPUP);
  EXPECT_TRUE(BrowserWindow::FromBrowser(params2.browser)->IsToolbarVisible());

  // We should have three windows, the browser() provided by the framework,
  // the first popup window, and the second popup window.
  EXPECT_EQ(3u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, params1.browser->GetTabStripModel()->count());
  EXPECT_EQ(1, params2.browser->GetTabStripModel()->count());
}

// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kNewPopup` from an app frame results in a
// new Browser with TYPE_APP_POPUP.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_NewPopupFromAppWindow) {
  BrowserWindowInterface* app_browser =
      CreateEmptyBrowserForApp(browser()->GetProfile());
  NavigateParams params(MakeNavigateParams(app_browser));
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  params.window_features.bounds = gfx::Rect(0, 0, 200, 200);
  Navigate(&params);

  // Navigate() should have opened a new TYPE_APP_POPUP window with no toolbar.
  EXPECT_NE(app_browser, params.browser);
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(params.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_APP_POPUP);
  EXPECT_FALSE(BrowserWindow::FromBrowser(params.browser)->IsToolbarVisible());

  // We should now have three windows, the app window, the app popup it created,
  // and the original browser() provided by the framework.
  EXPECT_EQ(3u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, app_browser->GetTabStripModel()->count());
  EXPECT_EQ(1, params.browser->GetTabStripModel()->count());
}

// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kNewPopup` from an app popup results in a
// new Browser also of TYPE_APP_POPUP.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_NewPopupFromAppPopup) {
  BrowserWindowInterface* app_browser =
      CreateEmptyBrowserForApp(browser()->GetProfile());
  // Open an app popup.
  NavigateParams params1(MakeNavigateParams(app_browser));
  params1.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  params1.window_features.bounds = gfx::Rect(0, 0, 200, 200);
  Navigate(&params1);
  // Now open another app popup.
  NavigateParams params2(MakeNavigateParams(params1.browser));
  params2.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  params2.window_features.bounds = gfx::Rect(0, 0, 200, 200);
  Navigate(&params2);

  // Navigate() should have opened a new popup app window.
  EXPECT_NE(browser(), params1.browser);
  EXPECT_NE(params1.browser, params2.browser);
  EXPECT_EQ(params2.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_APP_POPUP);
  EXPECT_FALSE(BrowserWindow::FromBrowser(params2.browser)->IsToolbarVisible());

  // We should now have four windows, the app window, the first app popup,
  // the second app popup, and the original browser() provided by the framework.
  EXPECT_EQ(4u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, app_browser->GetTabStripModel()->count());
  EXPECT_EQ(1, params1.browser->GetTabStripModel()->count());
  EXPECT_EQ(1, params2.browser->GetTabStripModel()->count());
}

// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kNewPopup` from an extension app tab
// results in a new Browser with TYPE_APP_POPUP.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_NewPopupFromExtensionApp) {
  // TODO(beng): TBD.
}

// This test verifies that navigating with window_action = SHOW_WINDOW_INACTIVE
// does not focus a new new popup window.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_NewPopupUnfocused) {
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  params.window_features.bounds = gfx::Rect(0, 0, 200, 200);
  params.window_action = NavigateParams::WindowAction::kShowWindowInactive;
  // Wait for new popup to load (and gain focus if the test fails).
  ui_test_utils::NavigateToURL(&params);

  // Navigate() should have opened a new, unfocused, popup window.
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(params.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_POPUP);
  EXPECT_TRUE(BrowserWindow::FromBrowser(params.browser)->IsToolbarVisible());
#if 0
// TODO(stevenjb): Enable this test. See: crbug.com/41360906
  EXPECT_FALSE(p.browser->GetWindow()->IsActive());
#endif
}

// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kNewPopup` and trusted_source = true
// results in a new Browser where is_trusted_source() is true.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_NewPopupTrusted) {
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  params.trusted_source = true;
  params.window_features.bounds = gfx::Rect(0, 0, 200, 200);
  // Wait for new popup to to load and gain focus.
  ui_test_utils::NavigateToURL(&params);

  // Navigate() should have opened a new popup window of TYPE_POPUP with no
  // toolbar.
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(params.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_POPUP);
  EXPECT_TRUE(WindowFeatureController::From(params.browser)->IsTrustedSource());
  EXPECT_FALSE(BrowserWindow::FromBrowser(params.browser)->IsToolbarVisible());
}

#if BUILDFLAG(ENABLE_CAPTIVE_PORTAL_DETECTION)
// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kNewPopup` and
// NavigateParams::CaptivePortalWindowType::kPopup results in a new WebContents
// where is_captive_portal_window() is true.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_NewPopupCaptivePortal) {
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  params.captive_portal_window_type =
      captive_portal::CaptivePortalWindowType::kPopup;
  params.window_features.bounds = gfx::Rect(0, 0, 200, 200);
  // Wait for new popup to to load and gain focus.
  ui_test_utils::NavigateToURL(&params);

  // Navigate() should have opened a new popup window of TYPE_POPUP with a
  // toolbar.
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(params.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_POPUP);
  EXPECT_TRUE(BrowserWindow::FromBrowser(params.browser)->IsToolbarVisible());
  EXPECT_TRUE(captive_portal::CaptivePortalTabHelper::FromWebContents(
                  params.navigated_or_inserted_contents)
                  ->is_captive_portal_window());
}
#endif

// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kNewPopup` and
// is_tab_modal_popup_deprecated = true results in a new WebContents that is a
// popup and behaves like a tab modal.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_NewPopupTabModal) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kPopupPage);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondPage);
  BrowserWindowInterface* popup = nullptr;
  RunTestSequence(
      InstrumentNextTab(kPopupPage, AnyBrowser()), Do([this, &popup] {
        auto handle = BrowserNavigatorTabModal::ShowForTesting(
            GetGoogleURL(), *browser()->GetActiveTabInterface()->GetContents(),
            gfx::Size(200, 200));
        ASSERT_TRUE(handle);
        content::WebContents* const contents = handle->GetWebContents();
        ASSERT_NE(nullptr, contents);
        popup = tabs::TabModel::GetFromContents(contents)
                    ->GetBrowserWindowInterface();
      }),
      WaitForWebContentsReady(kPopupPage),
      InSameContextAs(
          kPopupPage, WaitForShow(kBrowserViewElementId),
          Check([&popup] { return popup->IsTabModalPopup(); },
                "Popup is a tab modal popup."),
          CheckResult([&popup] { return popup; }, testing::Ne(browser()),
                      "Popup contents is not in main browser.")),

      // Add a second tab and switch back and forth. The popup should go away
      // when the original tab isn't active.
      AddInstrumentedTab(kSecondPage, GURL("about:blank")),
      SelectTab(kBrowserViewElementId, 1),
      InSameContextAs(kPopupPage, WaitForHide(kBrowserViewElementId)),
      SelectTab(kBrowserViewElementId, 0),
      InSameContextAs(kPopupPage, WaitForShow(kBrowserViewElementId),
                      Check([&popup] { return popup->IsTabModalPopup(); },
                            "Popup is still a tab modal popup.")));
}

// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kNewWindow` always opens a new window.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_NewWindow) {
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
  Navigate(&params);

  // Navigate() should have opened a new toplevel window.
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(params.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_NORMAL);
  EXPECT_TRUE(BrowserWindow::FromBrowser(params.browser)->IsToolbarVisible());

  // We should now have two windows, the browser() provided by the framework and
  // the new normal window.
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, params.browser->GetTabStripModel()->count());
}

// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kNewWindow` preserves the opener when
// `source_contents` is provided.
IN_PROC_BROWSER_TEST_F(
    BrowserNavigatorTest,
    Disposition_NewWindow_OpenerPreserved_ViaSourceContents) {
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
  params.source_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  Navigate(&params);

  // Navigate() should have opened a new toplevel window.
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Verify the opener is set on the new tab.
  TabStripModel* new_tab_strip = params.browser->GetTabStripModel();
  EXPECT_EQ(1, new_tab_strip->count());
  EXPECT_EQ(browser()->GetTabStripModel()->GetTabAtIndex(0),
            new_tab_strip->GetOpenerOfTabAt(0));
}

// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kNewWindow` preserves the opener when
// `opener` (RenderFrameHost) is provided.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_NewWindow_OpenerPreserved_ViaOpener) {
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
  params.opener = browser()
                      ->GetTabStripModel()
                      ->GetActiveWebContents()
                      ->GetPrimaryMainFrame();
  Navigate(&params);

  // Navigate() should have opened a new toplevel window.
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Verify the opener is set on the new tab.
  TabStripModel* new_tab_strip = params.browser->GetTabStripModel();
  EXPECT_EQ(1, new_tab_strip->count());
  EXPECT_EQ(browser()->GetTabStripModel()->GetTabAtIndex(0),
            new_tab_strip->GetOpenerOfTabAt(0));
}

// This test verifies that a source tab to the left of the target tab can
// be switched away from and closed. It verifies that if we close the
// earlier tab, that we don't use a stale index, and select the wrong tab.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, OutOfOrderTabSwitchTest) {
  const GURL singleton_url("http://maps.google.com/");

  NavigateHelper(singleton_url, browser(),
                 ui::mojom::WindowOpenDisposition::kNewForegroundTab, true);
  WebContents* new_tab = browser()->GetTabStripModel()->GetActiveWebContents();

  browser()->GetTabStripModel()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  NavigateHelper(singleton_url, browser(),
                 ui::mojom::WindowOpenDisposition::kSwitchToTab, false,
                 new_tab);
}

// This test verifies the two cases of attempting to switch to a tab that no
// longer exists: if NTP, load in current tab, otherwise load in new
// foreground tab.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, NavigateOnTabSwitchLostTest) {
  const GURL singleton_url("chrome://dino");

  WebContents* tab = browser()->GetTabStripModel()->GetActiveWebContents();
  NavigateHelper(singleton_url, browser(),
                 ui::mojom::WindowOpenDisposition::kSwitchToTab, true, tab);
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());

  NavigateHelper(GURL("chrome://about"), browser(),
                 ui::mojom::WindowOpenDisposition::kNewForegroundTab, true);
  int previous_tab_count = browser()->GetTabStripModel()->count();
  browser()->GetTabStripModel()->CloseWebContentsAt(0,
                                                    TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(previous_tab_count - 1, browser()->GetTabStripModel()->count());
  // This expects a new WebContents, since we just closed the tab.
  NavigateHelper(singleton_url, browser(),
                 ui::mojom::WindowOpenDisposition::kSwitchToTab, true,
                 nullptr /* expected_contents */);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
}

// This test verifies that `kSwitchToTab` will switch to a tab even if the
// scheme mismatches, as long as the rest of the URL does.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, SchemeMismatchTabSwitchTest) {
  GURL navigate_url("https://www.chromium.org/");
  GURL search_url("http://www.chromium.org/");
  GURL dino_url("chrome://dino");

  NavigateHelper(navigate_url, browser(),
                 ui::mojom::WindowOpenDisposition::kCurrentTab, true);
  NavigateHelper(dino_url, browser(),
                 ui::mojom::WindowOpenDisposition::kNewForegroundTab, true);

  // We must be on another tab than the target for it to be found and
  // switched to. To meet that requirement, ensure the dino tab is currently
  // active.
  EXPECT_EQ(1, browser()->GetTabStripModel()->active_index());

  NavigateHelper(search_url, browser(),
                 ui::mojom::WindowOpenDisposition::kSwitchToTab, false);
  EXPECT_EQ(0, browser()->GetTabStripModel()->active_index());
}

// Make sure that switching tabs preserves the post-focus state (of the
// content area) of the previous tab.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, SaveAfterFocusTabSwitchTest) {
  GURL first_url("chrome://dino/");
  GURL second_url("chrome://history/");

  NavigateHelper(first_url, browser(),
                 ui::mojom::WindowOpenDisposition::kCurrentTab, true);

  // Generate history so the tab isn't closed.
  NavigateHelper(second_url, browser(),
                 ui::mojom::WindowOpenDisposition::kNewForegroundTab, true);

  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  location_bar->FocusLocation(/*is_user_initiated=*/true,
                              /*clear_focus_if_failed=*/false);

  NavigateHelper(first_url, browser(),
                 ui::mojom::WindowOpenDisposition::kSwitchToTab, false);

  browser()->GetTabStripModel()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  EXPECT_EQ(location_bar->GetOmniboxController()->edit_model()->focus_state(),
            OmniboxFocusState::OMNIBOX_FOCUS_NONE);
}

// This test verifies that we're picking the correct browser and tab to
// switch to. It verifies that we don't recommend the active tab, and that,
// when switching, we don't mistakenly pick the current browser. Note that this
// test checks which window the new tab was created in, but does not check
// whether the target window was activated - that would require a much slower
// interactive UI test, since we'd have to wait for the async window activation
// to complete to avoid flakes.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, SwitchToTabCorrectWindow) {
  const GURL url1("http://example1.chromium.org");
  const GURL url2("http://example2.chromium.org");

  // Make singleton tab.
  BrowserWindowInterface* browser1 = NavigateHelper(
      url1, browser(), ui::mojom::WindowOpenDisposition::kCurrentTab, true);

  // Make a new window with different URL.
  BrowserWindowInterface* browser2 = NavigateHelper(
      url2, browser1, ui::mojom::WindowOpenDisposition::kNewWindow, true);
  EXPECT_NE(browser1, browser2);

  EXPECT_EQ(
      browser1,
      NavigateHelper(url1, browser2,
                     ui::mojom::WindowOpenDisposition::kSwitchToTab, false));
  EXPECT_EQ(
      browser2,
      NavigateHelper(url2, browser1,
                     ui::mojom::WindowOpenDisposition::kSwitchToTab, false));
}

// TODO(crbug.com/40806044): Reactivate the test.
// This test verifies that "switch to tab" prefers the latest used browser,
// if multiple exist.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, DISABLED_SwitchToTabLatestWindow) {
  // Navigate to a site.
  NavigateHelper(GURL("http://maps.google.com/"), browser(),
                 ui::mojom::WindowOpenDisposition::kCurrentTab, true);

  // Navigate to a new window.
  BrowserWindowInterface* browser1 =
      NavigateHelper(GURL("http://maps.google.com/"), browser(),
                     ui::mojom::WindowOpenDisposition::kNewWindow, true);

  // Make yet another window.
  BrowserWindowInterface* browser2 =
      NavigateHelper(GURL("http://maps.google.com/"), browser(),
                     ui::mojom::WindowOpenDisposition::kNewWindow, true);

  // Navigate to the latest copy of the URL, in spite of specifying
  // the previous browser.
  BrowserWindowInterface* test_browser =
      NavigateHelper(GURL("http://maps.google.com/"), browser1,
                     ui::mojom::WindowOpenDisposition::kSwitchToTab, false);

  EXPECT_EQ(browser2, test_browser);
}

// Tests that a disposition of SINGLETON_TAB cannot see outside its
// window.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, SingletonWindowLeak) {
  // Navigate to a site.
  NavigateHelper(GURL("chrome://dino"), browser(),
                 ui::mojom::WindowOpenDisposition::kCurrentTab, true);

  // Navigate to a new window.
  BrowserWindowInterface* browser2 =
      NavigateHelper(GURL("chrome://about"), browser(),
                     ui::mojom::WindowOpenDisposition::kNewWindow, true);

  // Make sure we open non-special URL here.
  BrowserWindowInterface* test_browser =
      NavigateHelper(GURL("chrome://dino"), browser2,
                     ui::mojom::WindowOpenDisposition::kNewForegroundTab, true);
  EXPECT_EQ(browser2, test_browser);
}

// Tests that a disposition of SINGLETON_TAB cannot see across anonymity,
// except for certain non-incognito affinity URLs (e.g. settings).
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, SingletonIncognitoLeak) {
  BrowserWindowInterface* orig_browser;

  // Navigate to a site.
  orig_browser =
      NavigateHelper(GURL(chrome::kChromeUIVersionURL), browser(),
                     ui::mojom::WindowOpenDisposition::kCurrentTab, true);

  // Open about for (not) finding later.
  NavigateHelper(GURL(chrome::kChromeUIAboutURL), orig_browser,
                 ui::mojom::WindowOpenDisposition::kNewForegroundTab, true);

  // Also open settings for finding later.
  NavigateHelper(GURL(chrome::kChromeUISettingsURL), orig_browser,
                 ui::mojom::WindowOpenDisposition::kNewForegroundTab, false);

  EXPECT_EQ(3, browser()->GetTabStripModel()->count());

  BrowserWindowInterface* test_browser;

  {
    BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();

    test_browser =
        NavigateHelper(GURL(chrome::kChromeUIDownloadsURL), incognito_browser,
                       ui::mojom::WindowOpenDisposition::kOffTheRecord, true);
    // Sanity check where OTR tab landed.
    EXPECT_EQ(incognito_browser, test_browser);

    // Sanity check that browser() always returns original.
    EXPECT_EQ(orig_browser, browser());

    // Open about singleton. Should not find in regular browser and
    // open locally.
    test_browser =
        NavigateHelper(GURL(chrome::kChromeUIAboutURL), incognito_browser,
                       ui::mojom::WindowOpenDisposition::kSingletonTab, true);
    EXPECT_NE(orig_browser, test_browser);

    // Open settings. Should switch to non-incognito profile to do so.
    test_browser =
        NavigateHelper(GURL(chrome::kChromeUISettingsURL), incognito_browser,
                       ui::mojom::WindowOpenDisposition::kSingletonTab, false);
    EXPECT_EQ(orig_browser, test_browser);
  }

  // Open downloads singleton. Should not search OTR browser and
  // should open in regular browser.
  test_browser =
      NavigateHelper(GURL(chrome::kChromeUIDownloadsURL), orig_browser,
                     ui::mojom::WindowOpenDisposition::kSingletonTab, true);
  EXPECT_EQ(browser(), test_browser);
}

// Tests that a disposition of SWITCH_TAB cannot see across anonymity,
// except for certain non-incognito affinity URLs (e.g. settings).
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, SwitchToTabIncognitoLeak) {
  BrowserWindowInterface* orig_browser;

  // Navigate to a site.
  orig_browser =
      NavigateHelper(GURL(chrome::kChromeUIVersionURL), browser(),
                     ui::mojom::WindowOpenDisposition::kCurrentTab, true);

  // Also open settings for finding later.
  NavigateHelper(GURL(chrome::kChromeUISettingsURL), orig_browser,
                 ui::mojom::WindowOpenDisposition::kNewForegroundTab, false);

  // Also open about for searching too.
  NavigateHelper(GURL(chrome::kChromeUIAboutURL), orig_browser,
                 ui::mojom::WindowOpenDisposition::kNewForegroundTab, true);

  EXPECT_EQ(3, browser()->GetTabStripModel()->count());

  BrowserWindowInterface* test_browser;

  {
    BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();

    test_browser =
        NavigateHelper(GURL(chrome::kChromeUIDownloadsURL), incognito_browser,
                       ui::mojom::WindowOpenDisposition::kOffTheRecord, true);
    // Sanity check where OTR tab landed.
    EXPECT_EQ(incognito_browser, test_browser);

    // Sanity check that browser() always returns original.
    EXPECT_EQ(orig_browser, browser());

    // Try to open the original chrome://about via switch-to-tab. Should not
    // find copy in regular browser, and open new tab in incognito.
    test_browser =
        NavigateHelper(GURL(chrome::kChromeUIAboutURL), incognito_browser,
                       ui::mojom::WindowOpenDisposition::kSwitchToTab, true);
    EXPECT_EQ(incognito_browser, test_browser);

    // Open settings. Should switch to non-incognito profile to do so.
    test_browser =
        NavigateHelper(GURL(chrome::kChromeUISettingsURL), incognito_browser,
                       ui::mojom::WindowOpenDisposition::kSwitchToTab, false);
    EXPECT_EQ(orig_browser, test_browser);
  }

  // Switch-to-tab shouldn't find the incognito tab, and open new one in
  // current browser.
  test_browser =
      NavigateHelper(GURL(chrome::kChromeUIDownloadsURL), orig_browser,
                     ui::mojom::WindowOpenDisposition::kSwitchToTab, true);
  EXPECT_EQ(browser(), test_browser);
}

#if BUILDFLAG(IS_MAC) && defined(ADDRESS_SANITIZER)
// Flaky on ASAN on Mac. See https://crbug.com/40498261.
#define MAYBE_Disposition_Incognito DISABLED_Disposition_Incognito
#else
#define MAYBE_Disposition_Incognito Disposition_Incognito
#endif
// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kOffTheRecord` opens a new incognito
// window if no existing incognito window is present.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, MAYBE_Disposition_Incognito) {
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kOffTheRecord;
  Navigate(&params);

  // Navigate() should have opened a new toplevel incognito window.
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(
      browser()->GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true),
      params.browser->GetProfile());

  // |source_contents| should be set to NULL because the profile for the new
  // page is different from the originating page.
  EXPECT_FALSE(params.source_contents);

  // We should now have two windows, the browser() provided by the framework and
  // the new incognito window.
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, params.browser->GetTabStripModel()->count());
}

// This test verifies that navigating with
// `ui::mojom::WindowOpenDisposition::kOffTheRecord` reuses an existing
// incognito window when possible.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_IncognitoRefocus) {
  BrowserWindowInterface* incognito_browser = CreateEmptyBrowserForType(
      BrowserWindowInterface::TYPE_NORMAL,
      browser()->GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true));
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kOffTheRecord;
  Navigate(&params);

  // Navigate() should have opened a new tab in the existing incognito window.
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(params.browser, incognito_browser);

  // We should now have two windows, the browser() provided by the framework and
  // the incognito window we opened earlier.
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(2, incognito_browser->GetTabStripModel()->count());
}

// This test verifies that no navigation action occurs when
// `ui::mojom::WindowOpenDisposition::kSaveToDisk`.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_SaveToDisk) {
  RunSuppressTest(ui::mojom::WindowOpenDisposition::kSaveToDisk);
}

// This test verifies that no navigation action occurs when
// `ui::mojom::WindowOpenDisposition::kIgnoreAction`.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_IgnoreAction) {
  RunSuppressTest(ui::mojom::WindowOpenDisposition::kIgnoreAction);
}

// This tests adding a foreground tab with a predefined WebContents.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, TargetContents_ForegroundTab) {
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.contents_to_insert = CreateWebContents(false);
  Navigate(&params);

  // Navigate() should have opened the contents in a new foreground tab in the
  // current Browser.
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(browser()->GetTabStripModel()->GetActiveWebContents(),
            params.navigated_or_inserted_contents);

  // We should have one window, with two tabs.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
}

#if BUILDFLAG(IS_WIN)
// This tests adding a popup with a predefined WebContents.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, DISABLED_TargetContents_Popup) {
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  params.contents_to_insert = CreateWebContents(false);
  params.window_features.bounds = gfx::Rect(10, 10, 500, 500);
  Navigate(&params);

  // Navigate() should have opened a new popup window.
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(params.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_POPUP);
  EXPECT_TRUE(BrowserWindow::FromBrowser(params.browser)->IsToolbarVisible());

  // The web platform is weird. The window bounds specified in
  // `params.window_features.bounds` are used as follows:
  // - the origin is used to position the window
  // - the size is used to size the WebContents of the window.
  // As such the position of the resulting window will always match
  // `params.window_features.bounds.origin()`, but its size will not. We need to
  // match the size against the selected tab's view's container size.
  // Only Windows positions the window according to
  // `params.window_features.bounds.origin()` - on Mac the window is offset from
  // the opener and on Linux it always opens at 0,0.
  EXPECT_EQ(params.window_features.bounds.origin(),
            params.browser->GetWindow()->GetRestoredBounds().origin());
  // All platforms should respect size however provided width > 400 (Mac has a
  // minimum window width of 400).
  EXPECT_EQ(params.window_features.bounds.size(),
            params.navigated_or_inserted_contents->GetContainerBounds().size());

  // We should have two windows, the new popup and the browser() provided by the
  // framework.
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, params.browser->GetTabStripModel()->count());
}
#endif

// This test checks that we can create WebContents with renderer process and
// RenderFrame without navigating it.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       CreateWebContentsWithRendererProcess) {
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.contents_to_insert = CreateWebContents(true);
  ASSERT_TRUE(params.contents_to_insert);

  // There is no navigation (to about:blank or something like that).
  EXPECT_FALSE(params.contents_to_insert->IsLoading());

  ASSERT_TRUE(params.contents_to_insert->GetPrimaryMainFrame());
  EXPECT_TRUE(
      params.contents_to_insert->GetPrimaryMainFrame()->IsRenderFrameLive());
  EXPECT_TRUE(
      params.contents_to_insert->GetController().IsInitialBlankNavigation());
  int renderer_id = params.contents_to_insert->GetPrimaryMainFrame()
                        ->GetProcess()
                        ->GetDeprecatedID();

  // We should have one window, with one tab of WebContents differ from
  // params.target_contents.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_NE(browser()->GetTabStripModel()->GetActiveWebContents(),
            params.contents_to_insert.get());

  Navigate(&params);

  // Navigate() should have opened the contents in a new foreground tab in the
  // current Browser, without changing the renderer process of target_contents.
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(browser()->GetTabStripModel()->GetActiveWebContents(),
            params.navigated_or_inserted_contents);
  EXPECT_EQ(renderer_id,
            params.navigated_or_inserted_contents->GetPrimaryMainFrame()
                ->GetProcess()
                ->GetDeprecatedID());

  // We should have one window, with two tabs.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
}

// This tests adding a tab at a specific index.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Tabstrip_InsertAtIndex) {
  // This is not meant to be a comprehensive test of whether or not the tab
  // implementation of the browser observes the insertion index. That is
  // covered by the unit tests for TabStripModel. This merely verifies that
  // insertion index preference is reflected in common cases.
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.tabstrip_index = 0;
  params.tabstrip_add_types = AddTabTypes::ADD_FORCE_INDEX;
  Navigate(&params);

  // Navigate() should have inserted a new tab at slot 0 in the tabstrip.
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(0, browser()->GetTabStripModel()->GetIndexOfWebContents(
                   static_cast<const WebContents*>(
                       params.navigated_or_inserted_contents)));

  // We should have one window - the browser() provided by the framework.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
}

// This test verifies that constructing params with disposition = SINGLETON_TAB
// and IGNORE_AND_NAVIGATE opens a new tab navigated to the specified URL if
// no previous tab with that URL (minus the path) exists.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_SingletonTabNew_IgnorePath) {
  chrome::AddSelectedTabWithURL(browser(), GetGoogleURL(),
                                ui::PAGE_TRANSITION_LINK);

  // We should have one browser with 2 tabs, the 2nd selected.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, browser()->GetTabStripModel()->active_index());

  // Navigate to a new singleton tab with a sub-page.
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  params.url = GetContentSettingsURL();
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;
  Navigate(&params);

  // The last tab should now be selected and navigated to the sub-page of the
  // URL.
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(3, browser()->GetTabStripModel()->count());
  EXPECT_EQ(2, browser()->GetTabStripModel()->active_index());
  EXPECT_EQ(GetContentSettingsURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// This test verifies that constructing params with disposition = SINGLETON_TAB
// and IGNORE_AND_NAVIGATE opens an existing tab with the matching URL (minus
// the path) which is navigated to the specified URL.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_SingletonTabExisting_IgnorePath) {
  const GURL singleton_url(GetSettingsURL());
  chrome::AddSelectedTabWithURL(browser(), singleton_url,
                                ui::PAGE_TRANSITION_LINK);
  chrome::AddSelectedTabWithURL(browser(), GetGoogleURL(),
                                ui::PAGE_TRANSITION_LINK);

  // We should have one browser with 3 tabs, the 3rd selected.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(3, browser()->GetTabStripModel()->count());
  EXPECT_EQ(2, browser()->GetTabStripModel()->active_index());

  // Navigate to |singleton_url|.
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  params.url = GetContentSettingsURL();
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;
  Navigate(&params);

  // The middle tab should now be selected and navigated to the sub-page of the
  // URL.
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(3, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, browser()->GetTabStripModel()->active_index());
  EXPECT_EQ(GetContentSettingsURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// This test verifies that constructing params with disposition = SINGLETON_TAB
// and IGNORE_AND_NAVIGATE opens an existing tab with the matching URL (minus
// the path) which is navigated to the specified URL.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_SingletonTabExistingSubPath_IgnorePath) {
  const GURL singleton_url(GetContentSettingsURL());
  chrome::AddSelectedTabWithURL(browser(), singleton_url,
                                ui::PAGE_TRANSITION_LINK);
  chrome::AddSelectedTabWithURL(browser(), GetGoogleURL(),
                                ui::PAGE_TRANSITION_LINK);

  // We should have one browser with 3 tabs, the 3rd selected.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(3, browser()->GetTabStripModel()->count());
  EXPECT_EQ(2, browser()->GetTabStripModel()->active_index());

  // Navigate to |singleton_url|.
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  params.url = GetClearBrowsingDataURL();
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;
  Navigate(&params);

  // The middle tab should now be selected and navigated to the sub-page of the
  // URL.
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(3, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, browser()->GetTabStripModel()->active_index());
  EXPECT_EQ(GetClearBrowsingDataURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// This test verifies that constructing params with disposition = SINGLETON_TAB
// and IGNORE_AND_NAVIGATE will update the current tab's URL if the currently
// selected tab is a match but has a different path.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_SingletonTabFocused_IgnorePath) {
  const GURL singleton_url_current(GetContentSettingsURL());
  chrome::AddSelectedTabWithURL(browser(), singleton_url_current,
                                ui::PAGE_TRANSITION_LINK);

  // We should have one browser with 2 tabs, the 2nd selected.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, browser()->GetTabStripModel()->active_index());

  // Navigate to a different settings path.
  const GURL singleton_url_target(GetClearBrowsingDataURL());
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  params.url = singleton_url_target;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;
  Navigate(&params);

  // The second tab should still be selected, but navigated to the new path.
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, browser()->GetTabStripModel()->active_index());
  EXPECT_EQ(singleton_url_target,
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// This test verifies that constructing params with disposition = SINGLETON_TAB
// and IGNORE_AND_NAVIGATE will open an existing matching tab with a different
// query.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_SingletonTabExisting_IgnoreQuery) {
  int initial_tab_count = browser()->GetTabStripModel()->count();
  const GURL singleton_url_current(GetContentSettingsURL());
  chrome::AddSelectedTabWithURL(browser(), singleton_url_current,
                                ui::PAGE_TRANSITION_LINK);

  EXPECT_EQ(initial_tab_count + 1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->active_index());

  // Navigate to a different settings path.
  const GURL singleton_url_target(GetClearBrowsingDataURL());
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  params.url = singleton_url_target;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;
  Navigate(&params);

  // Last tab should still be selected.
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(initial_tab_count + 1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(initial_tab_count, browser()->GetTabStripModel()->active_index());
}

// This test verifies that the settings page isn't opened in the incognito
// window.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_Settings_UseNonIncognitoWindow) {
  RunUseNonIncognitoWindowTest(
      GetSettingsURL(), ui::PageTransition::PAGE_TRANSITION_AUTO_BOOKMARK);
}

// This test verifies that the view-source settings page isn't opened in the
// incognito window.
IN_PROC_BROWSER_TEST_F(
    BrowserNavigatorTest,
    Disposition_ViewSource_Settings_DoNothingIfIncognitoForced) {
  std::string view_source(content::kViewSourceScheme);
  view_source.append(":");
  view_source.append(chrome::kChromeUISettingsURL);
  RunDoNothingIfIncognitoIsForcedTest(GURL(view_source));
}

// This test verifies that the view-source settings page isn't opened in the
// incognito window even if incognito mode is forced (does nothing in that
// case).
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_ViewSource_Settings_UseNonIncognitoWindow) {
  std::string view_source(content::kViewSourceScheme);
  view_source.append(":");
  view_source.append(chrome::kChromeUISettingsURL);
  RunUseNonIncognitoWindowTest(
      GURL(view_source), ui::PageTransition::PAGE_TRANSITION_AUTO_BOOKMARK);
}

// This test verifies that the settings page isn't opened in the incognito
// window from a non-incognito window (bookmark open-in-incognito trigger).
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_Settings_UseNonIncognitoWindowForBookmark) {
  NavigateParams params(browser(), GetSettingsURL(),
                        ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  params.disposition = ui::mojom::WindowOpenDisposition::kOffTheRecord;
  {
    ui_test_utils::AllBrowserTabAddedWaiter observer(1);
    Navigate(&params);
    content::WaitForLoadStopWithoutSuccessCheck(observer.Wait());
  }

  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(GetSettingsURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// Settings page is expected to always open in normal mode regardless
// of whether the user is trying to open it in incognito mode or not.
// This test verifies that if incognito mode is forced (by policy), settings
// page doesn't open at all.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_Settings_DoNothingIfIncognitoIsForced) {
  RunDoNothingIfIncognitoIsForcedTest(GetSettingsURL());
}

// This test verifies that the bookmarks page can open in incognito windows.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_Bookmarks_UseIncognitoWindow) {
  BrowserWindowInterface* const incognito_browser = CreateIncognitoBrowser();
  TabStripModel* const incognito_tab_strip_model =
      incognito_browser->GetTabStripModel();

  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, incognito_tab_strip_model->count());

  // Navigate to the page.
  const GURL bookmarks_page = GURL(chrome::kChromeUIBookmarksURL);
  NavigateParams params(MakeNavigateParams(incognito_browser));
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  params.url = bookmarks_page;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.transition = ui::PageTransition::PAGE_TRANSITION_AUTO_BOOKMARK;
  Navigate(&params);

  // This page should be opened in browser() window.
  EXPECT_EQ(incognito_browser, params.browser);
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(2, incognito_tab_strip_model->count());
  EXPECT_EQ(bookmarks_page,
            incognito_tab_strip_model->GetActiveWebContents()->GetURL());
}

// This test makes sure a crashed singleton tab reloads from a new navigation.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, NavigateToCrashedSingletonTab) {
  const GURL singleton_url(GetContentSettingsURL());
  WebContents* web_contents = chrome::AddSelectedTabWithURL(
      browser(), singleton_url, ui::PAGE_TRANSITION_LINK);
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));

  // We should have one browser with 2 tabs, the 2nd selected.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, browser()->GetTabStripModel()->active_index());

  // Kill the singleton tab.
  {
    content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
    content::CrashTab(web_contents);
  }
  EXPECT_TRUE(web_contents->IsCrashed());

  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  params.url = singleton_url;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;
  ui_test_utils::NavigateToURL(&params);

  // The tab should not be sad anymore.
  EXPECT_FALSE(web_contents->IsCrashed());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       NavigateFromDefaultToOptionsInSameTab) {
  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    ShowSettings(browser());
    observer.Wait();
  }
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GetSettingsURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// TODO(crbug.com/40107334): Timing out on linux-chromeos-dbg.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_NavigateFromBlankToOptionsInSameTab \
  DISABLED_NavigateFromBlankToOptionsInSameTab
#else
#define MAYBE_NavigateFromBlankToOptionsInSameTab \
  NavigateFromBlankToOptionsInSameTab
#endif
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       MAYBE_NavigateFromBlankToOptionsInSameTab) {
  NavigateParams params(MakeNavigateParams());
  params.url = GURL(url::kAboutBlankURL);
  ui_test_utils::NavigateToURL(&params);

  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    ShowSettings(browser());
    observer.Wait();
  }
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GetSettingsURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// TODO(crbug.com/40107334): Timing out on linux-chromeos-dbg.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_NavigateFromNTPToOptionsInSameTab \
  DISABLED_NavigateFromNTPToOptionsInSameTab
#else
#define MAYBE_NavigateFromNTPToOptionsInSameTab \
  NavigateFromNTPToOptionsInSameTab
#endif
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       MAYBE_NavigateFromNTPToOptionsInSameTab) {
  NavigateParams params(MakeNavigateParams());
  params.url = chrome::ChromeUINewTabURLAsGURL();
  ui_test_utils::NavigateToURL(&params);
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(ntp_test_utils::GetFinalNtpUrl(browser()->GetProfile()),
            browser()
                ->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetLastCommittedURL());

  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    ShowSettings(browser());
    observer.Wait();
  }
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GetSettingsURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       NavigateFromPageToOptionsInNewTab) {
  NavigateParams params(MakeNavigateParams());
  ui_test_utils::NavigateToURL(&params);
  EXPECT_EQ(GetGoogleURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());

  {
    ui_test_utils::AllBrowserTabAddedWaiter observer(1);
    ShowSettings(browser());
    content::WaitForLoadStopWithoutSuccessCheck(observer.Wait());
  }
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GetSettingsURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       NavigateFromNTPToOptionsSingleton) {
  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    ShowSettings(browser());
    observer.Wait();
  }
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());

  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());

  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    ShowSettings(browser());
    observer.Wait();
  }
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GetSettingsURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// TODO(crbug.com/40166082): This is disabled for Mac OS due to flakiness.
// TODO(crbug.com/40107334): Timing out on linux-chromeos-dbg.
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC)
#define MAYBE_NavigateFromNTPToOptionsPageInSameTab \
  DISABLED_NavigateFromNTPToOptionsPageInSameTab
#else
#define MAYBE_NavigateFromNTPToOptionsPageInSameTab \
  NavigateFromNTPToOptionsPageInSameTab
#endif
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       MAYBE_NavigateFromNTPToOptionsPageInSameTab) {
  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    chrome::ShowSettingsSubPageInTabbedBrowser(
        browser(), chrome::kClearBrowserDataSubPage);
    observer.Wait();
  }
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GetClearBrowsingDataURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());

  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());

  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    chrome::ShowSettingsSubPageInTabbedBrowser(
        browser(), chrome::kClearBrowserDataSubPage);
    observer.Wait();
  }
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GetClearBrowsingDataURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       NavigateFromPageInfoToSiteSettingsInNewTab) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ChromePageInfoDelegate delegate(web_contents);
  delegate.ShowSiteSettings(web_contents->GetVisibleURL());
  content::LoadStopObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());
  observer.Wait();

  // Site settings opens in a new tab.
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(chrome::GetSettingsUrl(chrome::kContentSettingsSubPage),
            browser()
                ->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       NavigateFromPageInfoToSiteSettingsFileSystemInNewTab) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ChromePageInfoDelegate delegate(web_contents);
  delegate.OpenContentSettingsExceptions(
      ContentSettingsType::FILE_SYSTEM_WRITE_GUARD);
  content::LoadStopObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents());
  observer.Wait();

  // File system site settings opens in a new tab.
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(chrome::GetSettingsUrl(chrome::kFileSystemSettingsSubpage),
            browser()
                ->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetLastCommittedURL());
}
#endif

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       NavigateFromOtherTabToSingletonOptions) {
  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    ShowSettings(browser());
    observer.Wait();
  }
  {
    ui_test_utils::AllBrowserTabAddedWaiter observer(1);
    chrome::AddSelectedTabWithURL(browser(), GetGoogleURL(),
                                  ui::PAGE_TRANSITION_LINK);
    content::WaitForLoadStopWithoutSuccessCheck(observer.Wait());
  }

  // This load should simply cause a tab switch.
  ShowSettings(browser());

  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GetSettingsURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       NavigateFromNoTabStripWindowToOptions) {
  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    ShowSettings(browser());
    observer.Wait();
  }
  {
    ui_test_utils::AllBrowserTabAddedWaiter observer(1);
    chrome::AddSelectedTabWithURL(browser(), GetGoogleURL(),
                                  ui::PAGE_TRANSITION_LINK);
    content::WaitForLoadStopWithoutSuccessCheck(observer.Wait());
  }
  BrowserWindowInterface* app_browser =
      CreateBrowserForApp("TestApp", browser()->GetProfile());

  // This load should cause a window and tab switch.
  ShowSingletonTab(app_browser, GetSettingsURL());

  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GetSettingsURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// TODO(crbug.com/40107334): Timing out on linux-chromeos-dbg.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_CloseSingletonTab DISABLED_CloseSingletonTab
#else
#define MAYBE_CloseSingletonTab CloseSingletonTab
#endif
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, MAYBE_CloseSingletonTab) {
  for (int i = 0; i < 2; ++i) {
    ui_test_utils::AllBrowserTabAddedWaiter observer(1);
    chrome::AddSelectedTabWithURL(browser(), GetGoogleURL(),
                                  ui::PAGE_TRANSITION_TYPED);
    content::WaitForLoadStopWithoutSuccessCheck(observer.Wait());
  }

  browser()->GetTabStripModel()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    ShowSettings(browser());
    observer.Wait();
  }

  int previous_tab_count = browser()->GetTabStripModel()->count();
  browser()->GetTabStripModel()->CloseWebContentsAt(
      2, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_EQ(previous_tab_count - 1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(0, browser()->GetTabStripModel()->active_index());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       NavigateFromDefaultToHistoryInSameTab) {
  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    chrome::ShowHistory(browser());
    observer.Wait();
  }
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GURL(chrome::kChromeUIHistoryURL),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       NavigateFromDefaultToTabsFromOtherDevicesInSameTab) {
  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    chrome::ShowHistorySubPage(browser(), chrome::kChromeUIHistorySyncedTabs);
    observer.Wait();
  }
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GURL(chrome::kChromeUIHistoryURL)
                .Resolve(chrome::kChromeUIHistorySyncedTabs),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       NavigateFromDefaultToBookmarksInSameTab) {
  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    chrome::ShowBookmarkManager(browser());
    observer.Wait();
  }
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_TRUE(base::StartsWith(
      browser()->GetTabStripModel()->GetActiveWebContents()->GetURL().spec(),
      chrome::kChromeUIBookmarksURL, base::CompareCase::SENSITIVE));
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       NavigateFromDefaultToDownloadsInSameTab) {
  {
    content::LoadStopObserver observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    chrome::ShowDownloads(browser());
    observer.Wait();
  }
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GURL(chrome::kChromeUIDownloadsURL),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, NavigateWithoutBrowser) {
  // First navigate using the profile of the existing browser window, and
  // check that the window is reused.
  NavigateParams params(browser()->GetProfile(), GetGoogleURL(),
                        ui::PAGE_TRANSITION_LINK);
  ui_test_utils::NavigateToURL(&params);
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Now navigate using the incognito profile and check that a new window
  // is created.
  NavigateParams params_incognito(
      browser()->GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true),
      GetGoogleURL(), ui::PAGE_TRANSITION_LINK);
  ui_test_utils::NavigateToURL(&params_incognito);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, ViewSourceIsntSingleton) {
  const std::string viewsource_ntp_url =
      std::string(content::kViewSourceScheme) + ":" +
      chrome::kChromeUIVersionURL;

  NavigateParams viewsource_params(browser(), GURL(viewsource_ntp_url),
                                   ui::PAGE_TRANSITION_LINK);
  ui_test_utils::NavigateToURL(&viewsource_params);

  NavigateParams singleton_params(browser(), GURL(chrome::kChromeUIVersionURL),
                                  ui::PAGE_TRANSITION_LINK);
  singleton_params.disposition =
      ui::mojom::WindowOpenDisposition::kSingletonTab;
  EXPECT_EQ(-1, GetIndexOfExistingTabMatchingURL(browser(), singleton_params));
}

// Ensure that an incognito window invoking |view-source:| on a url forbidden in
// incognito loads the correct url in the non-incognito window.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, ViewSourceUrlMatching) {
  // Open chrome://settings in the main window.
  NavigateParams settings_params(browser(), GURL(chrome::kChromeUISettingsURL),
                                 ui::PAGE_TRANSITION_LINK);
  ui_test_utils::NavigateToURL(&settings_params);

  // Create a new incognito window.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, incognito_browser->GetTabStripModel()->count());

  // In the Incognito window, start a navigation to the view-source page.
  const std::string viewsource_settings_url =
      std::string(content::kViewSourceScheme) + ":" +
      chrome::kChromeUISettingsURL;
  NavigateParams params(MakeNavigateParams(incognito_browser));
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  params.url = GURL(viewsource_settings_url);
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.transition = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
  Navigate(&params);

  // The view-source page should be opened as a new tab in the non-incognito
  // browser window.
  EXPECT_NE(incognito_browser, params.browser);
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(viewsource_settings_url,
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

class BrowserNavigatorSplitHttpCacheEnabledTest : public BrowserNavigatorTest {
 protected:
  BrowserNavigatorSplitHttpCacheEnabledTest() {
    split_cache_enabled_feature_list_.InitAndEnableFeature(
        net::features::kSplitCacheByNetworkIsolationKey);
  }

 private:
  base::test::ScopedFeatureList split_cache_enabled_feature_list_;
};

// This test verifies that browser initiated navigations can send requests
// using POST.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorSplitHttpCacheEnabledTest,
                       SendBrowserInitiatedRequestUsingPOST) {
  // Uses a test sever to verify POST request.
  ASSERT_TRUE(embedded_test_server()->Start());

  // Open a browser initiated POST request in new foreground tab.
  std::u16string expected_title(kExpectedTitle16);
  std::string post_data = kExpectedTitle;
  std::u16string title;
  ASSERT_TRUE(OpenPOSTURLInNewForegroundTabAndGetTitle(
      embedded_test_server()->GetURL(kEchoTitleCommand), post_data, true,
      &title));
  EXPECT_EQ(expected_title, title);
}

// This test verifies that renderer initiated navigations can also send requests
// using POST.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorSplitHttpCacheEnabledTest,
                       SendRendererInitiatedRequestUsingPOST) {
  // Uses a test sever to verify POST request.
  ASSERT_TRUE(embedded_test_server()->Start());

  // Open a renderer initiated POST request in new foreground tab.
  std::u16string expected_title(kExpectedTitle16);
  std::string post_data = kExpectedTitle;
  std::u16string title;
  ASSERT_TRUE(OpenPOSTURLInNewForegroundTabAndGetTitle(
      embedded_test_server()->GetURL(kEchoTitleCommand), post_data, false,
      &title));
  EXPECT_EQ(expected_title, title);
}

// This test navigates to a data URL that contains BiDi control
// characters. For security reasons, BiDi control chars should always be
// escaped in the URL but they should be unescaped in the loaded HTML.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       NavigateToDataURLWithBiDiControlChars) {
  // Text in Arabic.
  std::string text = "\xD8\xA7\xD8\xAE\xD8\xAA\xD8\xA8\xD8\xA7\xD8\xB1";
  // Page title starts with RTL mark.
  std::string unescaped_title = "\xE2\x80\x8F" + text;
  std::string data_url = "data:text/html;charset=utf-8,<html><title>" +
                         unescaped_title + "</title></html>";
  // BiDi control chars in URLs are always escaped, so the expected URL should
  // have the title with the escaped RTL mark.
  std::string escaped_title = "%E2%80%8F" + text;
  std::string expected_url = "data:text/html;charset=utf-8,<html><title>" +
                             escaped_title + "</title></html>";

  // Navigate to the page.
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.url = GURL(data_url);
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  ui_test_utils::NavigateToURL(&params);

  std::u16string expected_title(base::UTF8ToUTF16(unescaped_title));
  EXPECT_TRUE(params.navigated_or_inserted_contents);
  EXPECT_EQ(expected_title, params.navigated_or_inserted_contents->GetTitle());
  // GURL always keeps non-ASCII characters escaped, but check them anyways.
  EXPECT_EQ(GURL(expected_url).spec(),
            params.navigated_or_inserted_contents->GetURL().spec());
  // Check the omnibox text. It should have escaped RTL with unescaped text.
  LocationBar* location_bar =
      BrowserWindow::FromBrowser(browser())->GetLocationBar();
  OmniboxView* omnibox_view = location_bar->GetOmniboxView();
  EXPECT_EQ(base::UTF8ToUTF16(expected_url), omnibox_view->GetText());
}

using DocumentPipCreateResult =
    PictureInPictureWindowManagerUmaHelper::DocumentPipCreateResult;

void ExpectCreateResult(const base::HistogramTester& histogram_tester,
                        DocumentPipCreateResult result) {
  histogram_tester.ExpectBucketCount(
      "Media.DocumentPictureInPicture.CreateResult",
      DocumentPipCreateResult::kAttempt, 1);
  histogram_tester.ExpectBucketCount(
      "Media.DocumentPictureInPicture.CreateResult", result, 1);
  histogram_tester.ExpectTotalCount(
      "Media.DocumentPictureInPicture.CreateResult", 2);
}

// Dual-mode fixture for the Document Picture-in-Picture creation tests. The
// bool parameter toggles `kDocumentPipStandaloneWindow`, so each test runs
// against both the legacy Browser-backed path (param == false) and the
// standalone `DocumentPipHost` path (param == true). See
// chrome/browser/ui/views/picture_in_picture for the standalone host.
class BrowserNavigatorPictureInPictureTest
    : public BrowserNavigatorTest,
      public testing::WithParamInterface<bool> {
 public:
  BrowserNavigatorPictureInPictureTest() {
    pip_feature_list_.InitWithFeatureState(
        features::kDocumentPipStandaloneWindow, standalone_enabled());
  }

 protected:
  bool standalone_enabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList pip_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserNavigatorPictureInPictureTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Standalone" : "BrowserBacked";
                         });

IN_PROC_BROWSER_TEST_P(BrowserNavigatorPictureInPictureTest,
                       Disposition_PictureInPicture_Open) {
  // Create the params for the PiP request.
  auto pip_options = blink::mojom::PictureInPictureWindowOptions::New();

  // The WebContents holds the parameters from the PiP request.
  WebContents::CreateParams web_contents_params(browser()->GetProfile());
  web_contents_params.picture_in_picture_options = *pip_options;

  // Opening a picture in picture window should create a new browser.
  NavigateParams params = MakeNavigateParams(browser());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;

  // Navigate to https:// page
  // TODO: Extract the navigation logic to a helper function?
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  ASSERT_TRUE(https_server.Start());
  WebContents* tab = browser()->GetTabStripModel()->GetActiveWebContents();
  const GURL url = https_server.GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  params.source_contents = tab;
  params.contents_to_insert = WebContents::Create(web_contents_params);
  Navigate(&params);

  if (standalone_enabled()) {
    // Standalone path: no Browser is created. The window is hosted by a
    // DocumentPipHost and driven through the PictureInPictureWindowManager, so
    // Navigate() returns without a Browser. Assert via the manager's public
    // API to avoid depending on the views/picture_in_picture target.
    EXPECT_EQ(nullptr, params.browser);
    auto* manager = PictureInPictureWindowManager::GetInstance();
    ASSERT_NE(nullptr, manager->GetChildWebContents());
    EXPECT_NE(tab, manager->GetChildWebContents());
    EXPECT_TRUE(PictureInPictureWindowManager::IsChildWebContents(
        manager->GetChildWebContents()));
    return;
  }

  // Should not reuse the browser.
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(params.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_FLOATING);
  EXPECT_EQ(BrowserInitState::From(params.browser)->create_params().app_name,
            std::string());

  // The window should have respected the initial aspect ratio.
  const gfx::Rect override_bounds =
      BrowserInitState::From(params.browser)->override_bounds();
  const double aspect_ratio = static_cast<double>(override_bounds.width()) /
                              static_cast<double>(override_bounds.height());
  EXPECT_DOUBLE_EQ(1.0, aspect_ratio);
}

IN_PROC_BROWSER_TEST_P(BrowserNavigatorPictureInPictureTest,
                       Disposition_PictureInPicture_OpenWithWidthAndHeight) {
  // Set width/height with equivalent aspect ratio of 1.0.
  auto pip_options = blink::mojom::PictureInPictureWindowOptions::New();
  pip_options->width = 500;
  pip_options->height = 500;
  WebContents::CreateParams web_contents_params(browser()->GetProfile());
  web_contents_params.picture_in_picture_options = *pip_options;

  // Opening a picture in picture window should create a new browser.
  NavigateParams params = MakeNavigateParams(browser());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;

  // Navigate to https:// page
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  ASSERT_TRUE(https_server.Start());
  WebContents* tab = browser()->GetTabStripModel()->GetActiveWebContents();
  const GURL url = https_server.GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  params.source_contents = tab;
  params.contents_to_insert = WebContents::Create(web_contents_params);
  Navigate(&params);

  // The bounds may have small adjustments for window decorations, since the
  // requested size is the inner size.  We can't get the inner size easily here,
  // so just verify that the aspect ratio is closer to 1.0 than 0.5.
  gfx::Rect bounds;
  if (standalone_enabled()) {
    // Standalone path: the aspect-ratio logic lives on the DocumentPipHost, so
    // validate the PiP window's outer bounds via the manager. These include
    // platform decorations, hence the same loose tolerance as the Browser path.
    std::optional<gfx::Rect> pip_bounds =
        PictureInPictureWindowManager::GetInstance()
            ->GetPictureInPictureWindowBoundsInScreen();
    ASSERT_TRUE(pip_bounds.has_value());
    bounds = *pip_bounds;
  } else {
    bounds = BrowserInitState::From(params.browser)->override_bounds();
  }
  const float expected_aspect_ratio =
      static_cast<float>(bounds.width()) / bounds.height();
  EXPECT_NEAR(expected_aspect_ratio, 1.0f, 0.2);
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_PictureInPicture_CantFromAnotherPip) {
  base::HistogramTester histogram_tester;
  // Make sure that attempting to open a picture in picture window from a
  // picture in picture window fails.
  BrowserWindowInterface* pip = CreateEmptyBrowserForType(
      BrowserWindowInterface::TYPE_FLOATING, browser()->GetProfile());
  NavigateParams params = MakeNavigateParams(pip);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;

  // Navigate to https:// page
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  ASSERT_TRUE(https_server.Start());
  WebContents* tab = browser()->GetTabStripModel()->GetActiveWebContents();
  const GURL url = https_server.GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  params.source_contents = tab;
  Navigate(&params);

  EXPECT_EQ(params.browser, nullptr);
  ExpectCreateResult(histogram_tester, DocumentPipCreateResult::kInvalidOpener);
}

IN_PROC_BROWSER_TEST_P(
    BrowserNavigatorPictureInPictureTest,
    Disposition_PictureInPicture_CantFromPipChildInNormalBrowser) {
  auto pip_options = blink::mojom::PictureInPictureWindowOptions::New();
  WebContents::CreateParams web_contents_params(browser()->GetProfile());
  web_contents_params.picture_in_picture_options = *pip_options;

  ASSERT_TRUE(embedded_test_server()->Start());
  WebContents* tab = browser()->GetTabStripModel()->GetActiveWebContents();
  const GURL url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Create `pip_child` and navigate it to a supported URL before setting its
  // PiP options or entering Document PiP (since
  // `DocumentPictureInPictureNavigationThrottle` cancels cross-document
  // navigations on any WebContents with `GetPictureInPictureOptions()`). This
  // simulates a compromised renderer spoofing a supported URL via
  // same-document replaceState on an active Document PiP child.
  std::unique_ptr<WebContents> owned_pip_child =
      WebContents::Create(WebContents::CreateParams(browser()->GetProfile()));
  WebContents* pip_child = owned_pip_child.get();
  ASSERT_TRUE(content::NavigateToURL(pip_child, url));

  auto* manager = PictureInPictureWindowManager::GetInstance();
  manager->EnterDocumentPictureInPicture(tab, pip_child);
  ASSERT_EQ(pip_child, manager->GetChildWebContents());
  ASSERT_TRUE(PictureInPictureWindowManager::IsChildWebContents(pip_child));

  // Attempt to open another Document PiP window with `browser()` (a TYPE_NORMAL
  // window) as `params.browser` and `pip_child` as `params.source_contents`.
  NavigateParams second_params = MakeNavigateParams(browser());
  second_params.disposition =
      ui::mojom::WindowOpenDisposition::kNewPictureInPicture;
  second_params.source_contents = pip_child;
  second_params.contents_to_insert = WebContents::Create(web_contents_params);
  base::HistogramTester histogram_tester;
  EXPECT_EQ(nullptr, Navigate(&second_params));
  EXPECT_EQ(nullptr, second_params.browser);
  EXPECT_EQ(pip_child, manager->GetChildWebContents());
  ExpectCreateResult(histogram_tester, DocumentPipCreateResult::kInvalidOpener);

  manager->ExitPictureInPicture();
}

IN_PROC_BROWSER_TEST_F(
    BrowserNavigatorTest,
    Disposition_PictureInPicture_CantWithoutASourceContents) {
  base::HistogramTester histogram_tester;
  // Opening a picture-in-picture window without a source contents should fail.
  BrowserWindowInterface* pip = CreateEmptyBrowserForType(
      BrowserWindowInterface::TYPE_FLOATING, browser()->GetProfile());
  NavigateParams params = MakeNavigateParams(pip);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;
  params.source_contents = nullptr;

  EXPECT_EQ(nullptr, Navigate(&params));
  ExpectCreateResult(histogram_tester, DocumentPipCreateResult::kInvalidOpener);
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_PictureInPicture_CantFromAboutBlank) {
  base::HistogramTester histogram_tester;
  // Disallow document PiP windows from opening from a window with about:blank
  // in the omnibox
  BrowserWindowInterface* pip = CreateEmptyBrowserForType(
      BrowserWindowInterface::TYPE_FLOATING, browser()->GetProfile());
  NavigateParams params = MakeNavigateParams(pip);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;

  WebContents* tab = browser()->GetTabStripModel()->GetActiveWebContents();
  EXPECT_TRUE(tab->GetLastCommittedURL().IsAboutBlank());
  params.source_contents = tab;
  EXPECT_EQ(nullptr, Navigate(&params));
  ExpectCreateResult(histogram_tester,
                     DocumentPipCreateResult::kUnsupportedOpenerUrl);
}

IN_PROC_BROWSER_TEST_P(BrowserNavigatorPictureInPictureTest,
                       Disposition_PictureInPicture_MissingOptions) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  WebContents* opener = browser()->GetTabStripModel()->GetActiveWebContents();
  base::HistogramTester histogram_tester;
  NavigateParams params(
      browser(),
      WebContents::Create(WebContents::CreateParams(browser()->GetProfile())));
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;
  params.source_contents = opener;
  EXPECT_EQ(nullptr, Navigate(&params));
  EXPECT_EQ(nullptr, params.browser);
  ExpectCreateResult(histogram_tester,
                     DocumentPipCreateResult::kMissingPipOptions);
  auto* manager = PictureInPictureWindowManager::GetInstance();
  EXPECT_EQ(nullptr, manager->GetWebContents());
  EXPECT_EQ(nullptr, manager->GetChildWebContents());
}

IN_PROC_BROWSER_TEST_P(BrowserNavigatorPictureInPictureTest,
                       NonPipNavigationDoesNotRecordCreateResult) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));
  histogram_tester.ExpectTotalCount(
      "Media.DocumentPictureInPicture.CreateResult", 0);
}

class BrowserNavigatorStandalonePictureInPictureTest
    : public BrowserNavigatorTest {
 public:
  BrowserNavigatorStandalonePictureInPictureTest() {
    pip_feature_list_.InitAndEnableFeature(
        features::kDocumentPipStandaloneWindow);
  }

 protected:
  NavigateParams MakeStandalonePipNavigateParams() {
    WebContents::CreateParams contents_params(browser()->GetProfile());
    contents_params.picture_in_picture_options =
        blink::mojom::PictureInPictureWindowOptions();
    NavigateParams params(browser(), WebContents::Create(contents_params));
    params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;
    params.window_action = NavigateParams::WindowAction::kShowWindow;
    return params;
  }

  void ExpectStandalonePipWindow(WebContents* child) {
    auto* manager = PictureInPictureWindowManager::GetInstance();
    ASSERT_EQ(child, manager->GetChildWebContents());
    EXPECT_TRUE(PictureInPictureWindowManager::IsChildWebContents(child));
    EXPECT_TRUE(manager->GetPictureInPictureWindowBoundsInScreen().has_value());
    EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  }

 private:
  base::test::ScopedFeatureList pip_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    BrowserNavigatorStandalonePictureInPictureTest,
    Disposition_PictureInPicture_CantWithoutASourceContents) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  base::HistogramTester histogram_tester;
  NavigateParams params = MakeStandalonePipNavigateParams();
  WebContents* child = params.contents_to_insert.get();
  params.source_contents = nullptr;

  EXPECT_EQ(nullptr, Navigate(&params));
  ExpectCreateResult(histogram_tester, DocumentPipCreateResult::kInvalidOpener);
  EXPECT_EQ(nullptr, params.source_contents);
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(nullptr, params.navigated_or_inserted_contents);
  ASSERT_EQ(child, params.contents_to_insert.get());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(
      nullptr,
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents());

  // Supplying the source must make this same request open a standalone window.
  params.source_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  Navigate(&params);
  EXPECT_EQ(nullptr, params.browser);
  EXPECT_EQ(nullptr, params.contents_to_insert);
  ExpectStandalonePipWindow(child);
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorStandalonePictureInPictureTest,
                       Disposition_PictureInPicture_CantFromAboutBlank) {
  WebContents* opener = browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(opener->GetLastCommittedURL().IsAboutBlank());
  base::HistogramTester histogram_tester;
  NavigateParams params = MakeStandalonePipNavigateParams();
  WebContents* child = params.contents_to_insert.get();
  params.source_contents = opener;

  EXPECT_EQ(nullptr, Navigate(&params));
  ExpectCreateResult(histogram_tester,
                     DocumentPipCreateResult::kUnsupportedOpenerUrl);
  EXPECT_EQ(opener, params.source_contents);
  EXPECT_EQ(browser(), params.browser);
  EXPECT_EQ(nullptr, params.navigated_or_inserted_contents);
  ASSERT_EQ(child, params.contents_to_insert.get());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(
      nullptr,
      PictureInPictureWindowManager::GetInstance()->GetChildWebContents());

  // Changing only the source URL must allow standalone window creation.
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  Navigate(&params);
  EXPECT_EQ(nullptr, params.browser);
  EXPECT_EQ(nullptr, params.contents_to_insert);
  ExpectStandalonePipWindow(child);
}

IN_PROC_BROWSER_TEST_P(BrowserNavigatorPictureInPictureTest,
                       Disposition_PictureInPicture_OpenFromWebApp) {
  // Create the params for the PiP request that looks like it's from an app.
  auto pip_options = blink::mojom::PictureInPictureWindowOptions::New();

  // The WebContents holds the parameters from the PiP request.
  WebContents::CreateParams web_contents_params(browser()->GetProfile());
  web_contents_params.picture_in_picture_options = *pip_options;

  NavigateParams params = MakeNavigateParams(browser());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;
  params.app_id = "extensionappid";

  // Navigate to https:// page
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  ASSERT_TRUE(https_server.Start());
  WebContents* tab = browser()->GetTabStripModel()->GetActiveWebContents();
  const GURL url = https_server.GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  params.source_contents = tab;
  params.contents_to_insert = WebContents::Create(web_contents_params);
  WebContents* child = params.contents_to_insert.get();
  const size_t browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  Navigate(&params);

  auto* manager = PictureInPictureWindowManager::GetInstance();
  EXPECT_EQ(nullptr, params.contents_to_insert);
  EXPECT_EQ(child, params.navigated_or_inserted_contents);
  EXPECT_EQ(tab, manager->GetWebContents());
  ASSERT_EQ(child, manager->GetChildWebContents());
  EXPECT_TRUE(PictureInPictureWindowManager::IsChildWebContents(child));
  EXPECT_TRUE(manager->GetPictureInPictureWindowBoundsInScreen().has_value());

  if (standalone_enabled()) {
    // Standalone PiP belongs to the opener, without a separate Browser or its
    // app-name metadata.
    EXPECT_EQ(nullptr, params.browser);
    EXPECT_EQ(browser_count, GlobalBrowserCollection::GetInstance()->GetSize());
    return;
  }

  // Should be PiP, with an app name.
  ASSERT_NE(nullptr, params.browser);
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(browser_count + 1,
            GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(params.browser->GetType(),
            BrowserWindowInterface::Type::TYPE_FLOATING);
  EXPECT_TRUE(DesktopBrowserWindowCapabilities::IsDocumentPictureInPicture(
      params.browser));
  EXPECT_NE(BrowserInitState::From(params.browser)->create_params().app_name,
            std::string());
}

IN_PROC_BROWSER_TEST_P(
    BrowserNavigatorPictureInPictureTest,
    Disposition_PictureInPicture_DisallowedWhenIncognitoForced) {
  auto pip_options = blink::mojom::PictureInPictureWindowOptions::New();
  WebContents::CreateParams web_contents_params(browser()->GetProfile());
  web_contents_params.picture_in_picture_options = *pip_options;

  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  ASSERT_TRUE(https_server.Start());
  WebContents* tab = browser()->GetTabStripModel()->GetActiveWebContents();
  const GURL url = https_server.GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  IncognitoModePrefs::SetAvailability(
      browser()->GetProfile()->GetPrefs(),
      policy::IncognitoModeAvailability::kForced);

  base::HistogramTester histogram_tester;
  NavigateParams params = MakeNavigateParams(browser());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;
  params.source_contents = tab;
  params.contents_to_insert = WebContents::Create(web_contents_params);
  WebContents* child = params.contents_to_insert.get();
  const size_t browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();

  EXPECT_EQ(nullptr, Navigate(&params));
  EXPECT_EQ(nullptr, params.browser);
  EXPECT_EQ(nullptr, params.navigated_or_inserted_contents);
  EXPECT_EQ(child, params.contents_to_insert.get());
  EXPECT_EQ(browser_count, GlobalBrowserCollection::GetInstance()->GetSize());
  ExpectCreateResult(histogram_tester, DocumentPipCreateResult::kInvalidOpener);
  auto* manager = PictureInPictureWindowManager::GetInstance();
  EXPECT_EQ(nullptr, manager->GetWebContents());
  EXPECT_EQ(nullptr, manager->GetChildWebContents());
}

#if !BUILDFLAG(IS_CHROMEOS)
// This class extends the basic logic in display::ScreenBase to allow us to mock
// the call to `GetDisplayNearestWindow`. This provides a way to ensure that the
// opener window is on a specific display, since the display::ScreenBase
// implementation only ever returns the primary display. This is not needed on
// Ash since Ash uses DisplayManagerTestApi.
class MockScreen : public display::ScreenBase {
 public:
  MockScreen() = default;
  MockScreen(const MockScreen&) = delete;
  const MockScreen& operator=(const MockScreen&) = delete;
  ~MockScreen() override { display::Screen::SetScreenInstance(nullptr); }

  void Init() { display::Screen::SetScreenInstance(this); }

  // display::ScreenBase:
  display::Display GetDisplayNearestWindow(
      gfx::NativeWindow window) const override {
    return display_nearest_window_.value_or(
        display::ScreenBase::GetDisplayNearestWindow(window));
  }

  void set_display_nearest_window(display::Display display) {
    display_nearest_window_ = display;
  }

 private:
  std::optional<display::Display> display_nearest_window_;
};
#endif  // !BUILDFLAG(IS_CHROMEOS)

class BrowserNavigatorTestWithMockScreen
    : public BrowserNavigatorPictureInPictureTest {
 public:
  void SetScreenInstance() override {
#if BUILDFLAG(IS_CHROMEOS)
    // Use the default. See `SetUpOnMainThread`.
    BrowserNavigatorTest::SetScreenInstance();
#else
    mock_screen_.Init();
    display::Display display1(1, gfx::Rect(0, 0, 800, 700));
    display::Display display2(2, gfx::Rect(800, 0, 800, 700));
#if BUILDFLAG(IS_WIN)
    // Windows swap chains are BGRA, which is what ScreenWin reports for real
    // displays. With the default RGBA output format the GPU process crashes
    // and restarts, so the test times out or runs very slowly.
    gfx::DisplayColorSpaces color_spaces(gfx::ColorSpace::CreateSRGB());
    color_spaces.SetOutputFormats(viz::SinglePlaneFormat::kBGRA_8888,
                                  viz::SinglePlaneFormat::kBGRA_8888);
    display1.SetColorSpaces(color_spaces);
    display2.SetColorSpaces(color_spaces);
#endif  // BUILDFLAG(IS_WIN)
    mock_screen_.display_list().AddDisplay(display1,
                                           display::DisplayList::Type::PRIMARY);
    mock_screen_.display_list().AddDisplay(
        display2, display::DisplayList::Type::NOT_PRIMARY);
    ASSERT_EQ(2, display::Screen::Get()->GetNumDisplays());
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

  void SetUpOnMainThread() override {
#if BUILDFLAG(IS_CHROMEOS)
    // This has to happen later than `SetScreenInstance` as the Ash shell does
    // not exist yet.
    display::test::DisplayManagerTestApi(ash::Shell::Get()->display_manager())
        .UpdateDisplay("0+0-800x700,800+0-800x700");
    ASSERT_EQ(2, display::Screen::Get()->GetNumDisplays());
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

#if !BUILDFLAG(IS_CHROMEOS)
 protected:
  MockScreen& mock_screen() { return mock_screen_; }

 private:
  MockScreen mock_screen_;
#endif  // !BUILDFLAG(IS_CHROMEOS)
};

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserNavigatorTestWithMockScreen,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Standalone" : "BrowserBacked";
                         });

IN_PROC_BROWSER_TEST_P(BrowserNavigatorTestWithMockScreen,
                       Disposition_PictureInPicture_OpensInSameDisplay) {
  // Create the params for the PiP request.
  auto pip_options = blink::mojom::PictureInPictureWindowOptions::New();
  pip_options->width = 500;
  pip_options->height = 400;
  WebContents::CreateParams web_contents_params(browser()->GetProfile());
  web_contents_params.picture_in_picture_options = *pip_options;

  // Ensure we have the two displays.
  ASSERT_EQ(2, display::Screen::Get()->GetNumDisplays());
  auto display1 = display::Screen::Get()->GetAllDisplays()[0];
  auto display2 = display::Screen::Get()->GetAllDisplays()[1];
  ASSERT_NE(display2.id(), display::Screen::Get()->GetPrimaryDisplay().id());

  {
#if BUILDFLAG(IS_CHROMEOS)
    // Put the opener on display 1.
    browser()->GetWindow()->SetBounds(display1.work_area());
#else
    // Make the MockScreen report the opener as being on display 1.
    mock_screen().set_display_nearest_window(display1);
#endif  // BUILDFLAG(IS_CHROMEOS)

    // Ensure that the opener is on display 1.
    const auto opener_display = display::Screen::Get()->GetDisplayNearestWindow(
        browser()->GetWindow()->GetNativeWindow());
    ASSERT_EQ(display1.id(), opener_display.id());

    // Open the PiP window.
    NavigateParams params = MakeNavigateParams(browser());
    params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;

    // Navigate to https:// page
    net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
    ASSERT_TRUE(https_server.Start());
    WebContents* tab = browser()->GetTabStripModel()->GetActiveWebContents();
    const GURL url = https_server.GetURL("/simple.html");
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

    params.source_contents = tab;
    params.contents_to_insert = WebContents::Create(web_contents_params);
    WebContents* child = params.contents_to_insert.get();
    Navigate(&params);

    auto* manager = PictureInPictureWindowManager::GetInstance();
    EXPECT_EQ(tab, manager->GetWebContents());
    ASSERT_EQ(child, manager->GetChildWebContents());
    if (standalone_enabled()) {
      EXPECT_EQ(nullptr, params.browser);
    } else {
      ASSERT_NE(nullptr, params.browser);
      EXPECT_EQ(params.browser->GetType(),
                BrowserWindowInterface::Type::TYPE_FLOATING);
    }

    // The PiP window should also be on display 1.
    const auto pip_bounds = manager->GetPictureInPictureWindowBoundsInScreen();
    ASSERT_TRUE(pip_bounds.has_value());
    EXPECT_TRUE(display1.work_area().Contains(*pip_bounds));
  }

  {
#if BUILDFLAG(IS_CHROMEOS)
    // Put the opener on display 2.
    browser()->GetWindow()->SetBounds(display2.work_area());
#else
    // Make the MockScreen report the opener as being on display 2.
    mock_screen().set_display_nearest_window(display2);
#endif  // BUILDFLAG(IS_CHROMEOS)

    // Ensure that the opener is on display 2.
    const auto opener_display = display::Screen::Get()->GetDisplayNearestWindow(
        browser()->GetWindow()->GetNativeWindow());
    ASSERT_EQ(display2.id(), opener_display.id());

    // Open the PiP window.
    NavigateParams params = MakeNavigateParams(browser());
    params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;

    // Navigate to https:// page
    net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
    ASSERT_TRUE(https_server.Start());
    WebContents* tab = browser()->GetTabStripModel()->GetActiveWebContents();
    const GURL url = https_server.GetURL("/simple.html");
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

    params.source_contents = tab;
    params.contents_to_insert = WebContents::Create(web_contents_params);
    WebContents* child = params.contents_to_insert.get();
    Navigate(&params);

    auto* manager = PictureInPictureWindowManager::GetInstance();
    EXPECT_EQ(tab, manager->GetWebContents());
    ASSERT_EQ(child, manager->GetChildWebContents());
    if (standalone_enabled()) {
      EXPECT_EQ(nullptr, params.browser);
    } else {
      ASSERT_NE(nullptr, params.browser);
      EXPECT_EQ(params.browser->GetType(),
                BrowserWindowInterface::Type::TYPE_FLOATING);
    }

    // The PiP window should also be on display 2.
#if BUILDFLAG(IS_OZONE)
    if (!ui::OzonePlatform::GetInstance()
             ->GetPlatformProperties()
             .supports_global_screen_coordinates) {
      // Since we cannot get the global coordinates of the window, check
      // if the window is in the correct display without relying on bounds.
      const auto pip_window_display =
          display::Screen::Get()->GetDisplayNearestWindow(
              child->GetTopLevelNativeWindow());
      ASSERT_EQ(display2.id(), pip_window_display.id());
      return;
    }
#endif
    const auto pip_bounds = manager->GetPictureInPictureWindowBoundsInScreen();
    ASSERT_TRUE(pip_bounds.has_value());
    EXPECT_TRUE(display2.work_area().Contains(*pip_bounds));
  }
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, NavigateWithCallback) {
  // Set up navigation parameters.
  NavigateParams params = MakeNavigateParams();  // Uses GetGoogleURL()
  params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;

  // Set up an observer to wait for the navigation to complete.
  content::TestNavigationObserver navigation_observer(
      browser()->GetTabStripModel()->GetActiveWebContents());

  // Call the new Navigate function overload.
  base::test::TestFuture<base::WeakPtr<content::NavigationHandle>> future;
  Navigate(&params, future.GetCallback());

  // Wait for the NavigationHandle
  base::WeakPtr<content::NavigationHandle> navigation_handle = future.Get();

  // Verify the handle from the callback matches the completed navigation.
  ASSERT_TRUE(navigation_handle);
  EXPECT_EQ(GetGoogleURL(), navigation_handle->GetURL());

  // Wait for "async". Observer checks NavigationHandle properties.
  navigation_observer.Wait();

  // Verify the navigation completed successfully.
  EXPECT_EQ(GetGoogleURL(),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
}

// Verifies the omnibox shows the pending URL when a new tab is opened via
// target="_blank" and the navigation is slow, until the opener accesses the
// new tab's document. See: https://crbug.com/487556346
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, VisibleUrlInNewTab) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL opener_url(embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), opener_url));

  GURL slow_url(embedded_test_server()->GetURL("/hung"));

  content::WebContentsAddedObserver new_contents_observer;
  ASSERT_TRUE(
      content::ExecJs(browser()->GetTabStripModel()->GetActiveWebContents(),
                      content::JsReplace("var a = document.createElement('a');"
                                         "a.href = $1;"
                                         "a.target = 'my_tab';"
                                         "a.rel = 'opener';"
                                         "document.body.appendChild(a);"
                                         "a.click();",
                                         slow_url)));

  content::WebContents* new_contents = new_contents_observer.GetWebContents();

  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(new_contents,
            browser()->GetTabStripModel()->GetActiveWebContents());

  EXPECT_EQ(slow_url, new_contents->GetVisibleURL());

  {
    std::u16string omnibox_text = BrowserWindow::FromBrowser(browser())
                                      ->GetLocationBar()
                                      ->GetOmniboxView()
                                      ->GetText();
    EXPECT_NE(url::kAboutBlankURL16, omnibox_text);
    EXPECT_TRUE(omnibox_text.find(base::UTF8ToUTF16(slow_url.host())) !=
                std::u16string::npos);
  }

  // Have the opener access the new tab's document.
  ASSERT_TRUE(
      content::ExecJs(browser()->GetTabStripModel()->GetWebContentsAt(0),
                      "var other_tab = window.open('', 'my_tab');"
                      "var dummy = other_tab.document.body;"));

  // The visible URL and omnibox should now revert to `about:blank`.
  EXPECT_EQ(GURL(), new_contents->GetVisibleURL());
  EXPECT_EQ(url::kAboutBlankURL16, BrowserWindow::FromBrowser(browser())
                                       ->GetLocationBar()
                                       ->GetOmniboxView()
                                       ->GetText());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest, Disposition_NewSplitView) {
  WebContents* old_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewSplitView;
  Navigate(&params);

  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_NE(old_contents, params.navigated_or_inserted_contents);

  tabs::TabInterface* old_tab =
      tabs::TabInterface::MaybeGetFromContents(old_contents);
  tabs::TabInterface* new_tab = tabs::TabInterface::MaybeGetFromContents(
      params.navigated_or_inserted_contents);
  ASSERT_TRUE(old_tab);
  ASSERT_TRUE(new_tab);
  EXPECT_TRUE(old_tab->IsSplit());
  EXPECT_TRUE(new_tab->IsSplit());
  EXPECT_EQ(old_tab->GetSplit().value(), new_tab->GetSplit().value());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_NewSplitView_CtrlAltClick) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url1(embedded_test_server()->GetURL("/title1.html"));
  const GURL url2(embedded_test_server()->GetURL("/title2.html"));
  ASSERT_TRUE(content::NavigateToURL(
      browser()->GetTabStripModel()->GetActiveWebContents(), url1));

  WebContents* old_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  ASSERT_TRUE(content::ExecJs(
      old_contents, content::JsReplace("const a = document.createElement('a');"
                                       "a.id = 'split_link';"
                                       "a.href = $1;"
                                       "a.textContent = 'Split Link';"
                                       "document.body.appendChild(a);",
                                       url2)));

  gfx::Point center = gfx::ToFlooredPoint(
      content::GetCenterCoordinatesOfElementWithId(old_contents, "split_link"));

#if BUILDFLAG(IS_MAC)
  int modifiers = blink::WebInputEvent::Modifiers::kMetaKey |
                  blink::WebInputEvent::Modifiers::kAltKey;
#else
  int modifiers = blink::WebInputEvent::Modifiers::kControlKey |
                  blink::WebInputEvent::Modifiers::kAltKey;
#endif

  // The renderer drops input while it defers commits or main frame updates
  // (e.g. paint holding until first contentful paint). Wait for a frame to be
  // submitted so the click below is not dropped.
  content::WaitForCopyableViewInWebContents(old_contents);

  content::WebContentsAddedObserver new_contents_observer;
  content::SimulateMouseClickAt(old_contents, modifiers,
                                blink::WebMouseEvent::Button::kLeft, center);

  content::WebContents* new_contents = new_contents_observer.GetWebContents();
  ASSERT_TRUE(new_contents);
  EXPECT_TRUE(content::WaitForLoadStop(new_contents));

  EXPECT_TRUE(old_contents->GetPrimaryMainFrame()->IsRenderFrameLive());
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_NE(old_contents, new_contents);

  tabs::TabInterface* old_tab =
      tabs::TabInterface::MaybeGetFromContents(old_contents);
  tabs::TabInterface* new_tab =
      tabs::TabInterface::MaybeGetFromContents(new_contents);
  ASSERT_TRUE(old_tab);
  ASSERT_TRUE(new_tab);
  EXPECT_TRUE(old_tab->IsSplit());
  EXPECT_TRUE(new_tab->IsSplit());
  EXPECT_EQ(old_tab->GetSplit().value(), new_tab->GetSplit().value());
  EXPECT_EQ(url2, new_contents->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_NewSplitView_NoUserGesture) {
  WebContents* old_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewSplitView;
  params.user_gesture = false;
  Navigate(&params);

  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_NE(old_contents, params.navigated_or_inserted_contents);

  tabs::TabInterface* old_tab =
      tabs::TabInterface::MaybeGetFromContents(old_contents);
  tabs::TabInterface* new_tab = tabs::TabInterface::MaybeGetFromContents(
      params.navigated_or_inserted_contents);
  ASSERT_TRUE(old_tab);
  ASSERT_TRUE(new_tab);
  EXPECT_FALSE(old_tab->IsSplit());
  EXPECT_FALSE(new_tab->IsSplit());
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            params.disposition);
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_NewSplitView_AddNewContents_NoUserGesture) {
  WebContents* old_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  std::unique_ptr<WebContents> new_contents =
      WebContents::Create(WebContents::CreateParams(browser()->GetProfile()));
  WebContents* raw_new_contents = new_contents.get();

  WebContents* returned_contents = old_contents->GetDelegate()->AddNewContents(
      old_contents, std::move(new_contents), GetGoogleURL(),
      ui::mojom::WindowOpenDisposition::kNewSplitView,
      blink::mojom::WindowFeatures(),
      /*user_gesture=*/false,
      /*was_blocked=*/nullptr);

  EXPECT_EQ(raw_new_contents, returned_contents);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());

  tabs::TabInterface* old_tab =
      tabs::TabInterface::MaybeGetFromContents(old_contents);
  tabs::TabInterface* new_tab =
      tabs::TabInterface::MaybeGetFromContents(returned_contents);
  ASSERT_TRUE(old_tab);
  ASSERT_TRUE(new_tab);
  EXPECT_FALSE(old_tab->IsSplit());
  EXPECT_FALSE(new_tab->IsSplit());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_NewSplitView_AlreadySplit) {
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1, true);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());
  browser()->GetTabStripModel()->ActivateTabAt(0);

  browser()->GetTabStripModel()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  WebContents* source_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(0);
  content::OpenURLParams open_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GetGoogleURL(), ui::mojom::WindowOpenDisposition::kNewSplitView,
          ui::PAGE_TRANSITION_LINK);
  WebContents* returned_contents = source_contents->OpenURL(open_params, {});

  // Returning |source_contents| avoids DidOpenRequestedURL notifications,
  // which are only intended for newly created tabs.
  EXPECT_EQ(source_contents, returned_contents);
  // No new tab should have been created; the other pane was navigated.
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_NewSplitView_AlreadySplit_PopupBlocked) {
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1, true);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());
  browser()->GetTabStripModel()->ActivateTabAt(0);

  browser()->GetTabStripModel()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  WebContents* source_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(0);
  WebContents* other_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(1);

  content::OpenURLParams open_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GetGoogleURL(), ui::mojom::WindowOpenDisposition::kNewSplitView,
          ui::PAGE_TRANSITION_LINK);
  open_params.user_gesture = false;
  WebContents* returned_contents = source_contents->OpenURL(open_params, {});

  EXPECT_EQ(nullptr, returned_contents);
  // No new tab should have been created; the other pane was not navigated.
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GURL(url::kAboutBlankURL), other_contents->GetVisibleURL());
}

IN_PROC_BROWSER_TEST_F(
    BrowserNavigatorTest,
    Disposition_NewSplitView_AlreadySplit_PopupBlocked_ThenUnblocked) {
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1, true);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());
  browser()->GetTabStripModel()->ActivateTabAt(0);

  browser()->GetTabStripModel()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  WebContents* source_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(0);
  WebContents* other_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(1);

  content::OpenURLParams open_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GetGoogleURL(), ui::mojom::WindowOpenDisposition::kNewSplitView,
          ui::PAGE_TRANSITION_LINK);
  open_params.user_gesture = false;
  WebContents* returned_contents = source_contents->OpenURL(open_params, {});

  EXPECT_EQ(nullptr, returned_contents);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GURL(url::kAboutBlankURL), other_contents->GetVisibleURL());

  auto* popup_blocker =
      blocked_content::PopupBlockerTabHelper::FromWebContents(source_contents);
  ASSERT_TRUE(popup_blocker);
  EXPECT_EQ(1u, popup_blocker->GetBlockedPopupsCount());
  auto blocked_requests = popup_blocker->GetBlockedPopupRequests();
  ASSERT_EQ(1u, blocked_requests.size());

  // Simulate user unblocking the popup.
  popup_blocker->ShowBlockedPopup(
      blocked_requests.begin()->first,
      ui::mojom::WindowOpenDisposition::kCurrentTab);

  // Since there was no user gesture, the disposition was normalized to
  // `kNewForegroundTab` before being blocked. Unblocking the popup opens a
  // third tab rather than navigating the partner pane.
  EXPECT_EQ(3, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GURL(url::kAboutBlankURL), other_contents->GetVisibleURL());
  EXPECT_EQ(
      GetGoogleURL(),
      browser()->GetTabStripModel()->GetWebContentsAt(2)->GetVisibleURL());
}

IN_PROC_BROWSER_TEST_F(
    BrowserNavigatorTest,
    Disposition_NewSplitView_AlreadySplit_PopupAllowed_NoUserGesture) {
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1, true);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());
  browser()->GetTabStripModel()->ActivateTabAt(0);

  browser()->GetTabStripModel()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  WebContents* source_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(0);
  WebContents* other_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(1);

  // Allow popups.
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetDefaultContentSetting(ContentSettingsType::POPUPS,
                                 CONTENT_SETTING_ALLOW);

  content::OpenURLParams open_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GetGoogleURL(), ui::mojom::WindowOpenDisposition::kNewSplitView,
          ui::PAGE_TRANSITION_LINK);
  open_params.user_gesture = false;
  WebContents* returned_contents = source_contents->OpenURL(open_params, {});

  // Since there is no user gesture, the disposition is normalized to
  // `kNewForegroundTab`. The partner pane in the split tab should not be
  // navigated; instead, a new foreground tab should be opened.
  EXPECT_NE(nullptr, returned_contents);
  EXPECT_NE(source_contents, returned_contents);
  EXPECT_NE(other_contents, returned_contents);
  EXPECT_EQ(3, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GURL(url::kAboutBlankURL), other_contents->GetVisibleURL());
  EXPECT_EQ(GetGoogleURL(), returned_contents->GetVisibleURL());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       Disposition_NewSplitView_ActiveTabInGroup) {
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                   /*foreground=*/false);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());
  browser()->GetTabStripModel()->AddToNewGroup({0, 1});

  browser()->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_EQ(0, browser()->GetTabStripModel()->active_index());

  NavigateParams params(MakeNavigateParams());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewSplitView;
  Navigate(&params);

  // The newly added split tab should be the active tab.
  ASSERT_TRUE(params.navigated_or_inserted_contents);
  EXPECT_EQ(params.navigated_or_inserted_contents,
            browser()->GetTabStripModel()->GetActiveWebContents());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTest,
                       DispositionNewSplitViewActiveTabPinned) {
  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1,
                   /*foreground=*/false);
  ASSERT_EQ(2, tab_strip_model->count());
  tab_strip_model->SetTabPinned(0, true);
  tab_strip_model->SetTabPinned(1, true);
  tab_strip_model->ActivateTabAt(0);
  ASSERT_EQ(0, tab_strip_model->active_index());

  WebContents* const source_contents = tab_strip_model->GetWebContentsAt(0);
  WebContents* const other_pinned_contents =
      tab_strip_model->GetWebContentsAt(1);

  content::OpenURLParams open_params =
      content::OpenURLParams::CreateBrowserInitiated(
          GetGoogleURL(), ui::mojom::WindowOpenDisposition::kNewSplitView,
          ui::PAGE_TRANSITION_LINK);
  WebContents* const new_contents = source_contents->OpenURL(open_params, {});
  ASSERT_TRUE(new_contents);
  ASSERT_EQ(3, tab_strip_model->count());

  // The new tab is placed directly after the source tab, pushing the other
  // pinned tab to the right of the split.
  ASSERT_EQ(source_contents, tab_strip_model->GetWebContentsAt(0));
  ASSERT_EQ(new_contents, tab_strip_model->GetWebContentsAt(1));
  ASSERT_EQ(other_pinned_contents, tab_strip_model->GetWebContentsAt(2));

  tabs::TabInterface* const source_tab =
      tabs::TabInterface::MaybeGetFromContents(source_contents);
  tabs::TabInterface* const new_tab =
      tabs::TabInterface::MaybeGetFromContents(new_contents);
  tabs::TabInterface* const other_pinned_tab =
      tabs::TabInterface::MaybeGetFromContents(other_pinned_contents);
  ASSERT_TRUE(source_tab);
  ASSERT_TRUE(new_tab);
  ASSERT_TRUE(other_pinned_tab);

  // Only the source tab and the new tab are split, and the new tab inherits
  // the source tab's pinned state.
  ASSERT_TRUE(source_tab->IsSplit());
  ASSERT_TRUE(new_tab->IsSplit());
  EXPECT_EQ(source_tab->GetSplit().value(), new_tab->GetSplit().value());
  EXPECT_FALSE(other_pinned_tab->IsSplit());
  EXPECT_TRUE(new_tab->IsPinned());
  EXPECT_TRUE(other_pinned_tab->IsPinned());

  // Focus stays inside the split: the new tab is active, the source tab is
  // selected alongside it, and the other pinned tab is neither.
  EXPECT_EQ(new_contents, tab_strip_model->GetActiveWebContents());
  EXPECT_TRUE(tab_strip_model->IsTabSelected(0));
  EXPECT_TRUE(tab_strip_model->IsTabSelected(1));
  EXPECT_FALSE(tab_strip_model->IsTabSelected(2));
}

// Verifies that re-issuing an in-flight main-frame navigation via
// `OpenURLParams::FromNavigationHandle()` and `WebContents::OpenURL()` (which
// populates an explicit primary main frame `FrameTreeNodeId` and routes
// through `Navigate()` -> `LoadURLParamsFromNavigateParams()`) preserves
// carried `ChromeNavigationUIData` fields while resetting single-attempt
// caller-supplied fields.
IN_PROC_BROWSER_TEST_F(
    BrowserNavigatorTest,
    ReissuedMainFrameNavigationPreservesCarriedNavigationUIData) {
  constexpr int64_t kBookmarkId = 42;
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL initial_url = embedded_test_server()->GetURL("/title1.html");
  const GURL reissued_url = embedded_test_server()->GetURL("/title2.html");

  content::WebContents* active_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_NE(nullptr, active_contents);

  content::TestNavigationManager initial_navigation(active_contents,
                                                    initial_url);
  NavigateParams initial_params(MakeNavigateParams());
  initial_params.url = initial_url;
  initial_params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
  initial_params.navigation_ui_data = std::make_unique<ChromeNavigationUIData>(
      /*navigation_initiator=*/std::nullopt);
  initial_params.navigation_ui_data->set_bookmark_id(kBookmarkId);
  initial_params.navigation_ui_data->set_force_no_https_upgrade(true);
#if !BUILDFLAG(IS_ANDROID)
  initial_params.navigation_ui_data->set_navigation_initiated_from_sync(true);
#endif
  Navigate(&initial_params);

  ASSERT_TRUE(initial_navigation.WaitForRequestStart());
  content::NavigationHandle* initial_handle =
      initial_navigation.GetNavigationHandle();
  ASSERT_NE(nullptr, initial_handle);
  const auto* initial_ui_data = static_cast<const ChromeNavigationUIData*>(
      initial_handle->GetNavigationUIData());
  ASSERT_NE(nullptr, initial_ui_data);
  EXPECT_EQ(kBookmarkId, initial_ui_data->bookmark_id());
  EXPECT_FALSE(initial_ui_data->is_using_https_as_default_scheme());
  EXPECT_TRUE(initial_ui_data->force_no_https_upgrade());
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(initial_ui_data->navigation_initiated_from_sync());
#endif

  content::OpenURLParams reissued_open_url_params =
      content::OpenURLParams::FromNavigationHandle(initial_handle);
  reissued_open_url_params.url = reissued_url;
  EXPECT_EQ(active_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId(),
            reissued_open_url_params.frame_tree_node_id);

  ASSERT_TRUE(initial_navigation.WaitForNavigationFinished());

  TestNavigationUIDataObserver reissued_observer(reissued_url);
  active_contents->OpenURL(reissued_open_url_params,
                           /*navigation_handle_callback=*/{});
  reissued_observer.Wait();
  EXPECT_TRUE(reissued_observer.last_navigation_succeeded());

  const ChromeNavigationUIData* reissued_ui_data =
      reissued_observer.last_navigation_ui_data();
  ASSERT_NE(nullptr, reissued_ui_data);
  EXPECT_EQ(std::nullopt, reissued_ui_data->bookmark_id());
  EXPECT_FALSE(reissued_ui_data->is_using_https_as_default_scheme());
  EXPECT_FALSE(reissued_ui_data->force_no_https_upgrade());
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(reissued_ui_data->navigation_initiated_from_sync());
#endif
}

class BrowserNavigatorTestAlwaysOnTop : public BrowserNavigatorTest {
 public:
  BrowserNavigatorTestAlwaysOnTop() {
    scoped_feature_list_.InitAndEnableFeature(
        blink::features::kWindowOpenAlwaysOnTop);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTestAlwaysOnTop,
                       AlwaysOnTopPopupAttribute) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
  https_server.AddDefaultHandlers(GetChromeTestDataDir());
  ASSERT_TRUE(https_server.Start());
  GURL opener_url(https_server.GetURL("a.test", "/title1.html"));
  GURL cross_origin_url(https_server.GetURL("b.test", "/title2.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), opener_url));

  // 1. Without permission, window.alwaysOnTopPopup should return false (both
  // with an opener and with noopener).
  {
    ui_test_utils::BrowserCreatedObserver observer;
    EXPECT_EQ(false,
              content::EvalJs(
                  browser()->tab_strip_model()->GetActiveWebContents(),
                  "window.open('about:blank', 'popup1', 'alwaysontop=true')"
                  ".alwaysOnTopPopup;"));
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_POPUP);
    EXPECT_FALSE(DesktopBrowserWindowCapabilities::IsDocumentPictureInPicture(
        popup_browser));
    content::WebContents* new_contents =
        popup_browser->GetActiveTabInterface()->GetContents();
    ASSERT_TRUE(new_contents);
    EXPECT_EQ(false, content::EvalJs(new_contents, "window.alwaysOnTopPopup"));
  }
  {
    ui_test_utils::BrowserCreatedObserver observer;
    ASSERT_TRUE(content::ExecJs(
        browser()->tab_strip_model()->GetActiveWebContents(),
        content::JsReplace(
            "window.open($1, '_blank', 'popup,noopener,alwaysontop=true');",
            opener_url)));
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_POPUP);
    content::WebContents* new_contents =
        popup_browser->GetActiveTabInterface()->GetContents();
    ASSERT_TRUE(new_contents);
    ASSERT_TRUE(content::WaitForLoadStop(new_contents));
    EXPECT_EQ(false, content::EvalJs(new_contents, "window.alwaysOnTopPopup"));
  }

  // 2. With permission granted to both a.com and b.com, main-frame popups
  // (including noopener) should open as TYPE_FLOATING with alwaysOnTopPopup
  // true.
  auto* settings_map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  settings_map->SetContentSettingDefaultScope(
      opener_url, opener_url, ContentSettingsType::WINDOW_MANAGEMENT,
      CONTENT_SETTING_ALLOW);
  settings_map->SetContentSettingDefaultScope(
      cross_origin_url, cross_origin_url,
      ContentSettingsType::WINDOW_MANAGEMENT, CONTENT_SETTING_ALLOW);

  {
    ui_test_utils::BrowserCreatedObserver observer;
    EXPECT_EQ(true,
              content::EvalJs(
                  browser()->tab_strip_model()->GetActiveWebContents(),
                  "window.open('about:blank', 'popup2', 'alwaysontop=true')"
                  ".alwaysOnTopPopup;"));
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_FLOATING);
    EXPECT_FALSE(DesktopBrowserWindowCapabilities::IsDocumentPictureInPicture(
        popup_browser));
    const auto* init_state = BrowserInitState::From(popup_browser);
    EXPECT_FALSE(init_state->create_params().can_maximize);
    EXPECT_FALSE(init_state->create_params().can_fullscreen);
    EXPECT_TRUE(init_state->create_params().omit_from_session_restore);
    EXPECT_TRUE(init_state->omit_from_session_restore());
    content::WebContents* new_contents =
        popup_browser->GetActiveTabInterface()->GetContents();
    ASSERT_TRUE(new_contents);
    EXPECT_EQ(true, content::EvalJs(new_contents, "window.alwaysOnTopPopup"));
  }
  {
    ui_test_utils::BrowserCreatedObserver observer;
    ASSERT_TRUE(content::ExecJs(
        browser()->tab_strip_model()->GetActiveWebContents(),
        content::JsReplace(
            "window.open($1, '_blank', 'popup,noopener,alwaysontop=true');",
            opener_url)));
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_FLOATING);
    content::WebContents* new_contents =
        popup_browser->GetActiveTabInterface()->GetContents();
    ASSERT_TRUE(new_contents);
    ASSERT_TRUE(content::WaitForLoadStop(new_contents));
    EXPECT_EQ(true, content::EvalJs(new_contents, "window.alwaysOnTopPopup"));
  }

  // 3. Same-origin subframe with window-management permissions policy disabled
  // cannot open an always-on-top popup.
  content::WebContents* opener_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  {
    ASSERT_TRUE(
        content::ExecJs(opener_contents,
                        "const iframe = document.createElement('iframe');"
                        "iframe.allow = \"window-management 'none'\";"
                        "iframe.src = '/title2.html';"
                        "document.body.appendChild(iframe);"));
    ASSERT_TRUE(content::WaitForLoadStop(opener_contents));
    content::RenderFrameHost* subframe =
        content::ChildFrameAt(opener_contents->GetPrimaryMainFrame(), 0);
    ASSERT_TRUE(subframe);

    ui_test_utils::BrowserCreatedObserver observer;
    EXPECT_EQ(false,
              content::EvalJs(
                  subframe,
                  "window.open('about:blank', 'popup3', 'alwaysontop=true')"
                  ".alwaysOnTopPopup;"));
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_POPUP);
    content::WebContents* new_contents =
        popup_browser->GetActiveTabInterface()->GetContents();
    ASSERT_TRUE(new_contents);
    EXPECT_EQ(false, content::EvalJs(new_contents, "window.alwaysOnTopPopup"));
  }

  // 4. Cross-origin OOPIF a.com(b.com) without allow="window-management" (and
  // nested a.com(b.com(a.com)) beneath it) cannot open an always-on-top popup,
  // whereas a.com(b.com) with allow="window-management" succeeds.
  {
    ASSERT_TRUE(content::ExecJs(
        opener_contents,
        content::JsReplace("const oopif = document.createElement('iframe');"
                           "oopif.src = $1;"
                           "document.body.appendChild(oopif);",
                           cross_origin_url)));
    ASSERT_TRUE(content::WaitForLoadStop(opener_contents));
    content::RenderFrameHost* oopif_denied =
        content::ChildFrameAt(opener_contents->GetPrimaryMainFrame(), 1);
    ASSERT_TRUE(oopif_denied);

    ui_test_utils::BrowserCreatedObserver denied_observer;
    EXPECT_EQ(false,
              content::EvalJs(
                  oopif_denied,
                  "window.open('about:blank', 'popup4', 'alwaysontop=true')"
                  ".alwaysOnTopPopup;"));
    BrowserWindowInterface* denied_browser = denied_observer.Wait();
    ASSERT_TRUE(denied_browser);
    EXPECT_EQ(denied_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_POPUP);

    // Nested a.com inside un-delegated b.com must also be denied.
    ASSERT_TRUE(content::ExecJs(
        oopif_denied,
        content::JsReplace("const nested = document.createElement('iframe');"
                           "nested.allow = 'window-management';"
                           "nested.src = $1;"
                           "document.body.appendChild(nested);",
                           opener_url)));
    ASSERT_TRUE(content::WaitForLoadStop(opener_contents));
    content::RenderFrameHost* nested_a = content::ChildFrameAt(oopif_denied, 0);
    ASSERT_TRUE(nested_a);

    ui_test_utils::BrowserCreatedObserver nested_observer;
    EXPECT_EQ(false,
              content::EvalJs(
                  nested_a,
                  "window.open('about:blank', 'popup5', 'alwaysontop=true')"
                  ".alwaysOnTopPopup;"));
    BrowserWindowInterface* nested_browser = nested_observer.Wait();
    ASSERT_TRUE(nested_browser);
    EXPECT_EQ(nested_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_POPUP);

    // Delegating allow="window-management" to cross-origin b.com succeeds.
    ASSERT_TRUE(content::ExecJs(
        opener_contents,
        content::JsReplace("const allowed = document.createElement('iframe');"
                           "allowed.allow = 'window-management';"
                           "allowed.src = $1;"
                           "document.body.appendChild(allowed);",
                           cross_origin_url)));
    ASSERT_TRUE(content::WaitForLoadStop(opener_contents));
    content::RenderFrameHost* oopif_allowed =
        content::ChildFrameAt(opener_contents->GetPrimaryMainFrame(), 2);
    ASSERT_TRUE(oopif_allowed);

    ui_test_utils::BrowserCreatedObserver allowed_observer;
    EXPECT_EQ(true,
              content::EvalJs(
                  oopif_allowed,
                  "window.open('about:blank', 'popup6', 'alwaysontop=true')"
                  ".alwaysOnTopPopup;"));
    BrowserWindowInterface* allowed_browser = allowed_observer.Wait();
    ASSERT_TRUE(allowed_browser);
    EXPECT_EQ(allowed_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_FLOATING);
  }
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTestAlwaysOnTop,
                       BlockedAlwaysOnTopPopupEnforcesPermission) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
  https_server.AddDefaultHandlers(GetChromeTestDataDir());
  ASSERT_TRUE(https_server.Start());
  GURL opener_url(https_server.GetURL("a.test", "/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), opener_url));

  content::WebContents* opener_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto* popup_blocker =
      blocked_content::PopupBlockerTabHelper::FromWebContents(opener_contents);
  ASSERT_TRUE(popup_blocker);
  auto* settings_map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());

  // 1. Blocked popup requested without window-management permission opens as a
  // normal TYPE_POPUP when the user clicks through in the omnibox UI.
  content::ExecuteScriptAsyncWithoutUserGesture(
      opener_contents,
      "window.open('about:blank', 'blocked1', 'popup,alwaysontop=true');");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return popup_blocker->GetBlockedPopupsCount() == 1u; }));
  {
    ui_test_utils::BrowserCreatedObserver observer;
    popup_blocker->ShowBlockedPopup(
        popup_blocker->GetBlockedPopupRequests().begin()->first,
        ui::mojom::WindowOpenDisposition::kCurrentTab);
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_POPUP);
  }

  // 2. Blocked popup requested while window-management was granted, then
  // revoked before clicking through, must also fall back to TYPE_POPUP.
  settings_map->SetContentSettingDefaultScope(
      opener_url, opener_url, ContentSettingsType::WINDOW_MANAGEMENT,
      CONTENT_SETTING_ALLOW);
  content::ExecuteScriptAsyncWithoutUserGesture(
      opener_contents,
      "window.open('about:blank', 'blocked2', 'popup,alwaysontop=true');");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return popup_blocker->GetBlockedPopupsCount() == 1u; }));
  settings_map->SetContentSettingDefaultScope(
      opener_url, opener_url, ContentSettingsType::WINDOW_MANAGEMENT,
      CONTENT_SETTING_BLOCK);
  {
    ui_test_utils::BrowserCreatedObserver observer;
    popup_blocker->ShowBlockedPopup(
        popup_blocker->GetBlockedPopupRequests().begin()->first,
        ui::mojom::WindowOpenDisposition::kCurrentTab);
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_POPUP);
  }

  // 3. Blocked popup requested and clicked through while window-management
  // remains granted opens as TYPE_FLOATING.
  settings_map->SetContentSettingDefaultScope(
      opener_url, opener_url, ContentSettingsType::WINDOW_MANAGEMENT,
      CONTENT_SETTING_ALLOW);
  content::ExecuteScriptAsyncWithoutUserGesture(
      opener_contents,
      "window.open('about:blank', 'blocked3', 'popup,alwaysontop=true');");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return popup_blocker->GetBlockedPopupsCount() == 1u; }));
  {
    ui_test_utils::BrowserCreatedObserver observer;
    popup_blocker->ShowBlockedPopup(
        popup_blocker->GetBlockedPopupRequests().begin()->first,
        ui::mojom::WindowOpenDisposition::kCurrentTab);
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_FLOATING);
  }
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTestAlwaysOnTop,
                       AlwaysOnTopFromAppWindow) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL opener_url(embedded_test_server()->GetURL("/title1.html"));

  BrowserWindowInterface* app_browser =
      CreateEmptyBrowserForApp(browser()->GetProfile());
  ASSERT_TRUE(app_browser);
  const std::string app_name =
      BrowserInitState::From(app_browser)->create_params().app_name;
  ASSERT_FALSE(app_name.empty());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(app_browser, opener_url));
  content::WebContents* app_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(app_contents);

  // 1. Without window-management permission, an app opener falls back to
  // TYPE_APP_POPUP with alwaysOnTopPopup == false.
  {
    ui_test_utils::BrowserCreatedObserver observer;
    EXPECT_EQ(
        false,
        content::EvalJs(
            app_contents,
            "window.open('about:blank', 'app_popup1', 'popup,alwaysontop=true')"
            ".alwaysOnTopPopup;"));
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_APP_POPUP);
  }

  // 2. With window-management permission granted, an app opener creates a
  // TYPE_FLOATING window that preserves app_name and sets alwaysOnTopPopup.
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(opener_url, opener_url,
                                      ContentSettingsType::WINDOW_MANAGEMENT,
                                      CONTENT_SETTING_ALLOW);

  {
    ui_test_utils::BrowserCreatedObserver observer;
    EXPECT_EQ(
        true,
        content::EvalJs(
            app_contents,
            "window.open('about:blank', 'app_popup2', 'popup,alwaysontop=true')"
            ".alwaysOnTopPopup;"));
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_FLOATING);
    EXPECT_FALSE(DesktopBrowserWindowCapabilities::IsDocumentPictureInPicture(
        popup_browser));
    const auto* init_state = BrowserInitState::From(popup_browser);
    EXPECT_EQ(init_state->create_params().app_name, app_name);
    EXPECT_FALSE(init_state->create_params().can_maximize);
    EXPECT_FALSE(init_state->create_params().can_fullscreen);
    EXPECT_TRUE(init_state->omit_from_session_restore());
    content::WebContents* new_contents =
        popup_browser->GetActiveTabInterface()->GetContents();
    ASSERT_TRUE(new_contents);
    EXPECT_EQ(true, content::EvalJs(new_contents, "window.alwaysOnTopPopup"));
  }
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTestAlwaysOnTop,
                       AlwaysOnTopInitialBoundsClamping) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL opener_url(embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), opener_url));

  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(opener_url, opener_url,
                                      ContentSettingsType::WINDOW_MANAGEMENT,
                                      CONTENT_SETTING_ALLOW);

  content::WebContents* opener_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(opener_contents);

  const display::Display display =
      display::Screen::Get()->GetDisplayNearestWindow(
          browser()->GetWindow()->GetNativeWindow());
  const gfx::Size min_inner_size =
      PictureInPictureWindowManager::GetMinimumInnerWindowSize();
  const gfx::Size max_window_size =
      PictureInPictureWindowManager::GetMaximumWindowSize(display);

  // 1. Omitted width/height gets sensible non-maximized default bounds within
  // [min_inner_size, max_window_size] rather than inheriting the opener's
  // normal browser bounds or maximized state.
  browser()->GetWindow()->Maximize();
  {
    ui_test_utils::BrowserCreatedObserver observer;
    ASSERT_TRUE(content::ExecJs(opener_contents,
                                "window.open('about:blank', 'default_bounds', "
                                "'popup,alwaysontop=true');"));
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_FLOATING);
    EXPECT_FALSE(popup_browser->GetWindow()->IsMaximized());

    const gfx::Rect bounds =
        BrowserInitState::From(popup_browser)->override_bounds();
    EXPECT_GE(bounds.width(), min_inner_size.width());
    EXPECT_GE(bounds.height(), min_inner_size.height());
    EXPECT_LE(bounds.width(), max_window_size.width());
    EXPECT_LE(bounds.height(), max_window_size.height());
  }

  // 2. Oversized width/height is clamped to <= max_window_size (80% of
  // display).
  {
    ui_test_utils::BrowserCreatedObserver observer;
    ASSERT_TRUE(
        content::ExecJs(opener_contents,
                        "window.open('about:blank', 'oversized_bounds', "
                        "'popup,alwaysontop=true,width=5000,height=5000');"));
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_FLOATING);

    const gfx::Rect bounds =
        BrowserInitState::From(popup_browser)->override_bounds();
    EXPECT_EQ(bounds.size(), max_window_size);
    EXPECT_LE(popup_browser->GetWindow()->GetBounds().width(),
              max_window_size.width());
    EXPECT_LE(popup_browser->GetWindow()->GetBounds().height(),
              max_window_size.height());
  }

  // 3. Undersized width/height is clamped to >= minimum floating window size.
  {
    ui_test_utils::BrowserCreatedObserver observer;
    ASSERT_TRUE(
        content::ExecJs(opener_contents,
                        "window.open('about:blank', 'undersized_bounds', "
                        "'popup,alwaysontop=true,width=50,height=50');"));
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_FLOATING);

    const gfx::Rect bounds =
        BrowserInitState::From(popup_browser)->override_bounds();
    EXPECT_GE(bounds.width(), min_inner_size.width());
    EXPECT_GE(bounds.height(), min_inner_size.height());
    EXPECT_GE(popup_browser->GetWindow()->GetBounds().width(),
              min_inner_size.width());
    EXPECT_GE(popup_browser->GetWindow()->GetBounds().height(),
              min_inner_size.height());
  }

  // 4. Caller-specified left/top within display work_area is respected.
  {
    const gfx::Point target_origin =
        display.work_area().origin() + gfx::Vector2d(50, 60);
    ui_test_utils::BrowserCreatedObserver observer;
    ASSERT_TRUE(content::ExecJs(
        opener_contents,
        content::JsReplace(
            "window.open('about:blank', 'positioned_bounds', "
            "'popup,alwaysontop=true,left=' + $1 + ',top=' + $2 + "
            "',width=320,height=240');",
            target_origin.x(), target_origin.y())));
    BrowserWindowInterface* popup_browser = observer.Wait();
    ASSERT_TRUE(popup_browser);
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_FLOATING);

    const gfx::Rect bounds =
        BrowserInitState::From(popup_browser)->override_bounds();
    EXPECT_EQ(bounds.origin(), target_origin);
  }
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTestAlwaysOnTop,
                       AlwaysOnTopUseCounters) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL opener_url(embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), opener_url));

  content::WebContents* active_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  EXPECT_EQ(false, content::EvalJs(active_contents, "window.alwaysOnTopPopup"));

  ui_test_utils::BrowserCreatedObserver observer;
  EXPECT_TRUE(content::ExecJs(
      active_contents,
      "window.open('about:blank', 'popup1', 'alwaysontop=true')"));
  ASSERT_TRUE(observer.Wait());

  // Navigate away to flush UseCounters from the opener page.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  histogram_tester.ExpectBucketCount(
      "Blink.UseCounter.Features",
      blink::mojom::WebFeature::kWindowAlwaysOnTopPopup, 1);
  histogram_tester.ExpectBucketCount(
      "Blink.UseCounter.Features",
      blink::mojom::WebFeature::kWindowOpenAlwaysOnTop, 1);
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTestAlwaysOnTop,
                       AlwaysOnTopPopupMoveAndResizeRestrictions) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL opener_url(embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), opener_url));

  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(opener_url, opener_url,
                                      ContentSettingsType::WINDOW_MANAGEMENT,
                                      CONTENT_SETTING_ALLOW);

  ui_test_utils::BrowserCreatedObserver observer;
  ASSERT_TRUE(
      content::ExecJs(browser()->tab_strip_model()->GetActiveWebContents(),
                      "window.open('about:blank', 'popup', "
                      "'alwaysontop=true,width=300,height=200');"));
  BrowserWindowInterface* popup_browser = observer.Wait();
  ASSERT_TRUE(popup_browser);
  ASSERT_EQ(popup_browser->GetType(),
            BrowserWindowInterface::Type::TYPE_FLOATING);

  content::WebContents* popup_contents =
      popup_browser->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(popup_contents);
  ASSERT_EQ(true, content::EvalJs(popup_contents, "window.alwaysOnTopPopup",
                                  content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  // 1. moveTo() and moveBy() must be disabled both without and with user
  // activation.
  const gfx::Point initial_origin =
      popup_browser->GetWindow()->GetBounds().origin();
  const int target_x = initial_origin.x() > 100 ? 40 : 140;
  const int target_y = initial_origin.y() > 100 ? 40 : 140;
  EXPECT_TRUE(content::ExecJs(
      popup_contents,
      content::JsReplace("window.moveTo($1, $2); window.moveBy(25, 25);",
                         target_x, target_y),
      content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_EQ(initial_origin, popup_browser->GetWindow()->GetBounds().origin());

  EXPECT_TRUE(content::ExecJs(
      popup_contents,
      content::JsReplace("window.moveTo($1, $2); window.moveBy(25, 25);",
                         target_x, target_y)));
  EXPECT_EQ(initial_origin, popup_browser->GetWindow()->GetBounds().origin());

  // 2. resizeTo() and resizeBy() require and consume transient user activation.
  const int initial_outer_width =
      content::EvalJs(popup_contents, "window.outerWidth",
                      content::EXECUTE_SCRIPT_NO_USER_GESTURE)
          .ExtractInt();
  // The window manager may apply a resize in several steps (e.g. on Wayland),
  // so the first 'resize' event can report an intermediate outerWidth. Wait
  // for the final width instead.
  ASSERT_TRUE(content::ExecJs(popup_contents, R"(
    window.waitForOuterWidth = width => new Promise(resolve => {
      const check = () => {
        if (window.outerWidth === width) {
          resolve(width);
        } else {
          setTimeout(check, 10);
        }
      };
      check();
    });
  )",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_EQ(initial_outer_width + 40,
            content::EvalJs(
                popup_contents,
                content::JsReplace("window.resizeTo($1, window.outerHeight);"
                                   "navigator.userActivation.isActive ? -1 : "
                                   "    waitForOuterWidth($1);",
                                   initial_outer_width + 40)));
  EXPECT_EQ(
      "NotAllowedError",
      content::EvalJs(
          popup_contents,
          "try { window.resizeTo(360, 260); 'ok'; } catch (e) { e.name; }",
          content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  EXPECT_EQ(initial_outer_width + 60,
            content::EvalJs(
                popup_contents,
                content::JsReplace("window.resizeBy(20, 0);"
                                   "navigator.userActivation.isActive ? -1 : "
                                   "    waitForOuterWidth($1);",
                                   initial_outer_width + 60)));
  EXPECT_EQ("NotAllowedError",
            content::EvalJs(
                popup_contents,
                "try { window.resizeBy(10, 10); 'ok'; } catch (e) { e.name; }",
                content::EXECUTE_SCRIPT_NO_USER_GESTURE));
}

// Regression test for crbug.com/581893387: Always-on-top popups navigated to
// blob: or about:blank URLs with attacker-controlled fragments must display
// the precursor origin's host (and never the fragment or blob UUID), and update
// the title bar elide behavior when navigating between HTTP/HTTPS and other
// schemes.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTestAlwaysOnTop,
                       AlwaysOnTopPopupTitleBarPreventsBlobFragmentSpoof) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL opener_url(embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), opener_url));

  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(opener_url, opener_url,
                                      ContentSettingsType::WINDOW_MANAGEMENT,
                                      CONTENT_SETTING_ALLOW);

  content::WebContents* opener_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ui_test_utils::BrowserCreatedObserver observer;
  content::TestNavigationObserver nav_observer(nullptr);
  nav_observer.StartWatchingNewWebContents();
  ASSERT_TRUE(content::ExecJs(
      opener_contents,
      "const b = new Blob(['<h1>hi</h1>'], {type: 'text/html'});"
      "const u = URL.createObjectURL(b) + "
      "'#________________________________________accounts.google.com';"
      "window.open(u, 'spoof_popup', "
      "'alwaysontop=true,width=340,height=420');"));
  BrowserWindowInterface* popup_browser = observer.Wait();
  ASSERT_TRUE(popup_browser);
  nav_observer.Wait();

  EXPECT_EQ(popup_browser->GetType(),
            BrowserWindowInterface::Type::TYPE_FLOATING);

  BrowserView* popup_browser_view =
      BrowserView::GetBrowserViewForBrowser(popup_browser);
  ASSERT_TRUE(popup_browser_view);
  auto* pip_frame_view = static_cast<PictureInPictureBrowserFrameView*>(
      popup_browser_view->browser_widget()->GetFrameView());
  ASSERT_TRUE(pip_frame_view);
  views::Label* title_label = pip_frame_view->GetWindowTitleForTesting();
  ASSERT_TRUE(title_label);

  const std::u16string expected_origin_host = base::UTF8ToUTF16(
      base::StrCat({opener_url.GetHost(), ":", opener_url.GetPort()}));
  EXPECT_EQ(expected_origin_host, title_label->GetText());
  EXPECT_EQ(gfx::ELIDE_HEAD, title_label->GetElideBehavior());

  // Live fragment mutations on the blob: URL must also keep showing only the
  // precursor host.
  content::WebContents* popup_contents =
      popup_browser->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(popup_contents);
  ASSERT_TRUE(content::ExecJs(
      popup_contents,
      "location.hash = "
      "'________________________________________login.microsoftonline.com';"));
  EXPECT_EQ(expected_origin_host, title_label->GetText());
  EXPECT_EQ(gfx::ELIDE_HEAD, title_label->GetElideBehavior());

  // Navigating the popup to a standalone about:blank URL with a fragment
  // (browser-initiated, opaque origin without precursor) must strip the
  // fragment and switch to tail-elision.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      popup_browser,
      GURL("about:blank#________________________________________example.com")));
  EXPECT_EQ(u"about:blank", title_label->GetText());
  EXPECT_EQ(gfx::ELIDE_TAIL, title_label->GetElideBehavior());
}

IN_PROC_BROWSER_TEST_F(BrowserNavigatorTestAlwaysOnTop,
                       AlwaysOnTopPopupDisallowsFullscreen) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL opener_url(embedded_test_server()->GetURL("/title1.html"));
  GURL same_origin_url(embedded_test_server()->GetURL("/title2.html"));
  GURL cross_origin_url(
      embedded_test_server()->GetURL("localhost", "/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), opener_url));

  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(opener_url, opener_url,
                                      ContentSettingsType::WINDOW_MANAGEMENT,
                                      CONTENT_SETTING_ALLOW);

  content::WebContents* opener_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ui_test_utils::BrowserCreatedObserver observer;
  content::TestNavigationObserver nav_observer(nullptr);
  nav_observer.StartWatchingNewWebContents();
  ASSERT_TRUE(content::ExecJs(
      opener_contents,
      content::JsReplace("window.open($1, 'aot_fs_popup', "
                         "'alwaysontop=true,width=340,height=420');",
                         same_origin_url)));
  BrowserWindowInterface* popup_browser = observer.Wait();
  ASSERT_TRUE(popup_browser);
  nav_observer.Wait();

  ASSERT_EQ(popup_browser->GetType(),
            BrowserWindowInterface::Type::TYPE_FLOATING);

  content::WebContents* popup_contents =
      popup_browser->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(popup_contents);

  content::RenderFrameHost* main_rfh = popup_contents->GetPrimaryMainFrame();
  EXPECT_EQ(true, content::EvalJs(main_rfh, "window.alwaysOnTopPopup"));
  EXPECT_EQ(false, content::EvalJs(main_rfh, "document.fullscreenEnabled"));
  EXPECT_EQ("TypeError", content::EvalJs(main_rfh,
                                         "document.body.requestFullscreen()"
                                         "  .then(() => 'ok', e => e.name);"));

  // Add a same-origin iframe and a cross-origin OOPIF (both with
  // allow="fullscreen") inside the always-on-top popup.
  for (const GURL& url : {same_origin_url, cross_origin_url}) {
    ASSERT_TRUE(content::ExecJs(
        main_rfh,
        content::JsReplace("new Promise(resolve => {"
                           "  const f = document.createElement('iframe');"
                           "  f.allow = 'fullscreen';"
                           "  f.src = $1;"
                           "  f.onload = () => resolve();"
                           "  document.body.appendChild(f);"
                           "});",
                           url)));
  }

  content::RenderFrameHost* same_origin_rfh =
      content::ChildFrameAt(main_rfh, 0);
  content::RenderFrameHost* cross_origin_rfh =
      content::ChildFrameAt(main_rfh, 1);
  ASSERT_TRUE(same_origin_rfh);
  ASSERT_TRUE(cross_origin_rfh);
  EXPECT_NE(main_rfh->GetProcess(), cross_origin_rfh->GetProcess());

  for (content::RenderFrameHost* subframe :
       {same_origin_rfh, cross_origin_rfh}) {
    EXPECT_EQ(false, content::EvalJs(subframe, "document.fullscreenEnabled"));
    EXPECT_EQ("TypeError",
              content::EvalJs(subframe,
                              "document.body.requestFullscreen()"
                              "  .then(() => 'ok', e => e.name);"));
  }
}

}  // namespace
