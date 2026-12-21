// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <utility>

#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/stack_allocated.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/existing_window_sub_menu_model.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/tab_accessibility.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_menu_model.h"
#include "chrome/browser/ui/tabs/tab_menu_model_delegate.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/unload_controller.h"
#include "chrome/browser/ui/views/frame/base_tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/horizontal_tab_strip_region_view.h"
#include "chrome/browser/ui/views/location_bar/custom_tab_bar_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab/tab_icon.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/browser/ui/views/tabs/tab_strip_controller.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/web_applications/web_app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/ui/web_applications/web_app_launch_utils.h"
#include "chrome/browser/ui/web_applications/web_app_tabbed_utils.h"
#include "chrome/browser/ui/window_metadata/window_metadata_controller.h"
#include "chrome/browser/web_applications/manifest_update_manager.h"
#include "chrome/browser/web_applications/model/display_override.h"
#include "chrome/browser/web_applications/mojom/user_display_mode.mojom.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_install_params.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_screenshot_fetcher.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/embedder_support/switches.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "components/page_load_metrics/browser/page_load_metrics_test_waiter.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/url_formatter.h"
#include "components/webapps/browser/install_result_code.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/background_color_change_waiter.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/manifest/display_mode.mojom-shared.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/wm/window_pin_util.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#endif

using content::OpenURLParams;
using content::Referrer;

namespace {

constexpr SkColor kAppBackgroundColor = SK_ColorBLUE;

// The page shouldn't have a manifest so no updating will occur to override
// our settings.
constexpr char kAppPath[] = "/web_apps/no_manifest.html";

constexpr char kMaxNonHomeTabsHasHomeTabHistogram[] =
    "WebApp.TabbedWindow.MaxNonHomeTabs.HasHomeTab";
constexpr char kMaxNonHomeTabsNoHomeTabHistogram[] =
    "WebApp.TabbedWindow.MaxNonHomeTabs.NoHomeTab";

class TabAddedAndRemovedWaiter : public TabStripModelObserver {
 public:
  explicit TabAddedAndRemovedWaiter(TabStripModel* tab_strip)
      : tab_strip_(tab_strip) {
    tab_strip_->AddObserver(this);
  }
  ~TabAddedAndRemovedWaiter() override {
    if (tab_strip_) {
      tab_strip_->RemoveObserver(this);
    }
  }

  void Wait() {
    if (added_ && removed_) {
      return;
    }
    run_loop_.Run();
  }

  // Returns true if the removal of the added tab changed the active tab.
  bool active_tab_changed_on_remove() const {
    return active_tab_changed_on_remove_;
  }

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    if (change.type() == TabStripModelChange::kInserted) {
      for (const auto& contents : change.GetInsert()->contents) {
        if (!added_contents_) {
          added_contents_ = contents.contents;
          added_ = true;
          break;
        }
      }
    } else if (change.type() == TabStripModelChange::kRemoved) {
      for (const auto& contents : change.GetRemove()->contents) {
        if (added_contents_ && contents.contents == added_contents_) {
          removed_ = true;
          active_tab_changed_on_remove_ = selection.active_tab_changed();
          added_contents_ = nullptr;
          if (added_ && removed_) {
            run_loop_.Quit();
          }
          break;
        }
      }
    }
  }

 private:
  raw_ptr<TabStripModel> tab_strip_;
  raw_ptr<content::WebContents> added_contents_ = nullptr;
  bool added_ = false;
  bool removed_ = false;
  bool active_tab_changed_on_remove_ = false;
  base::RunLoop run_loop_;
};

// Waits for `expected_contents` to become the active tab in `tab_strip`.
class ActiveTabWaiter : public TabStripModelObserver {
 public:
  ActiveTabWaiter(TabStripModel& tab_strip,
                  content::WebContents& expected_contents)
      : tab_strip_(tab_strip), expected_contents_(expected_contents) {
    tab_strip_->AddObserver(this);
  }
  ~ActiveTabWaiter() override = default;

  void Wait() {
    if (activated_ ||
        tab_strip_->GetActiveWebContents() == &expected_contents_.get()) {
      return;
    }
    run_loop_.Run();
  }

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    tabs::TabInterface* const new_tab = selection.new_state.active_tab();
    if (selection.active_tab_changed() && new_tab &&
        new_tab->GetContents() == &expected_contents_.get()) {
      activated_ = true;
      run_loop_.Quit();
    }
  }

 private:
  const raw_ref<TabStripModel> tab_strip_;
  const raw_ref<content::WebContents> expected_contents_;
  bool activated_ = false;
  base::RunLoop run_loop_;
};

// Counts the navigations that start in a `WebContents`.
class NavigationStartCounter : public content::WebContentsObserver {
 public:
  explicit NavigationStartCounter(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {}

  // content::WebContentsObserver:
  void DidStartNavigation(content::NavigationHandle* handle) override {
    ++count_;
  }

  int count() const { return count_; }

 private:
  int count_ = 0;
};

}  // namespace
namespace web_app {

class WebAppTabStripBrowserTestBase : public WebAppBrowserTestBase {
 public:
  WebAppTabStripBrowserTestBase() {
    features_.InitWithFeatures(
        {blink::features::kDesktopPWAsTabStrip,
         features::kDesktopPWAsTabStripSettings,
         blink::features::kDesktopPWAsTabStripCustomizations},
        {});
  }
  ~WebAppTabStripBrowserTestBase() override = default;

  void SetUp() override {
    ASSERT_TRUE(embedded_test_server()->Start());

    WebAppBrowserTestBase::SetUp();
  }

 protected:
  struct App {
    STACK_ALLOCATED();

   public:
    webapps::AppId id;
    BrowserWindowInterface* browser;
    BrowserView* browser_view;
    content::WebContents* web_contents;
  };

  webapps::AppId Install() {
    Profile* profile = browser()->GetProfile();
    GURL start_url = embedded_test_server()->GetURL(kAppPath);

    auto web_app_info =
        web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    web_app_info->scope = start_url.GetWithoutFilename();
    web_app_info->title = u"Test app";
    web_app_info->background_color = kAppBackgroundColor;
    web_app_info->user_display_mode = mojom::UserDisplayMode::kStandalone;
    web_app_info->display_override = {
        web_app::DisplayOverride::Create(blink::mojom::DisplayMode::kTabbed)};
    return test::InstallWebApp(profile, std::move(web_app_info));
  }

  App InstallAndLaunch() {
    Profile* profile = browser()->GetProfile();
    webapps::AppId app_id = Install();

    BrowserWindowInterface* app_browser =
        ::web_app::LaunchWebAppBrowser(profile, app_id);
    return App{app_id, app_browser,
               BrowserView::GetBrowserViewForBrowser(app_browser),
               app_browser->GetTabStripModel()->GetActiveWebContents()};
  }

  webapps::AppId InstallTestWebApp(GURL start_url, bool await_metric = true) {
    page_load_metrics::PageLoadMetricsTestWaiter metrics_waiter(
        browser()->GetTabStripModel()->GetActiveWebContents());
    if (await_metric) {
      metrics_waiter.AddWebFeatureExpectation(
          blink::mojom::WebFeature::kWebAppTabbed);
    }
    webapps::AppId app_id = InstallWebAppFromPage(
        browser(), start_url, {.launch_or_reparent_page_to_app = true});
    if (await_metric) {
      metrics_waiter.Wait();
    }
    return app_id;
  }

  void OpenUrlAndWait(BrowserWindowInterface* app_browser, GURL url) {
    TabStripModel* tab_strip = app_browser->GetTabStripModel();
    content::WebContents* active_contents = tab_strip->GetActiveWebContents();

    content::WaitForLoadStop(active_contents);

    // `TabbedWebAppNavigationThrottle` posts `OpenInNewTab()` when navigating
    // away from the pinned home tab, so watch for the new tab before starting
    // the navigation.
    const AppBrowserController* app_controller =
        AppBrowserController::From(app_browser);
    content::WebContents* home_tab =
        app_controller ? app_controller->GetPinnedHomeTab() : nullptr;
    std::optional<ui_test_utils::AllBrowserTabAddedWaiter> tab_added_waiter;
    if (home_tab && home_tab == active_contents &&
        registrar()
            .GetAppPinnedHomeTabUrl(app_controller->app_id())
            .has_value() &&
        !app_controller->IsUrlInHomeTabScope(url)) {
      tab_added_waiter.emplace();
    }

    NavigateParams params(app_browser, url,
                          ui::PageTransition::PAGE_TRANSITION_LINK);
    params.disposition = ui::mojom::WindowOpenDisposition::kCurrentTab;
    ui_test_utils::NavigateToURL(&params);

    if (tab_added_waiter) {
      content::WebContents* new_tab = tab_added_waiter->Wait();
      content::WaitForLoadStop(new_tab);
    }
  }

  // Changes the URL of `web_contents` with `history.replaceState()`. This is a
  // same-document navigation, so `TabbedWebAppNavigationThrottle` ignores it.
  void ReplaceState(content::WebContents* web_contents, const GURL& url) {
    content::TestNavigationObserver observer(web_contents, 1);
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        content::JsReplace("history.replaceState(null, '', $1);", url)));
    observer.Wait();
    ASSERT_EQ(web_contents->GetLastCommittedURL(), url);
  }

  // Installs a beforeunload handler on `web_contents` so closing its window
  // keeps all tabs alive while `is_attempting_to_close_browser()` is true.
  void AddBeforeUnloadHandler(content::WebContents* web_contents) {
    ASSERT_TRUE(
        content::ExecJs(web_contents,
                        "window.addEventListener('beforeunload', (event) => {\n"
                        "  event.preventDefault();\n"
                        "  event.returnValue = '';\n"
                        "});"));
    content::PrepContentsForBeforeUnloadTest(web_contents);
    ASSERT_TRUE(web_contents->NeedToFireBeforeUnloadOrUnloadEvents());
  }

  SkColor GetTabColor(BrowserView* browser_view) {
    return TabStyle::Get()->GetTabBackgroundColor(
        TabStyle::TabSelectionState::kActive, /*hovered=*/false,
        /*frame_active=*/true, browser_view->GetColorProvider());
  }

  WebAppRegistrar& registrar() {
    return WebAppProvider::GetForTest(browser()->GetProfile())
        ->registrar_unsafe();
  }

  void CloseTabFor(BrowserView* browser_view,
                   int index,
                   CloseTabSource source = CloseTabSource::kFromMouse) {
    if (auto* base_region = views::AsViewClass<BaseTabStripRegionView>(
            browser_view->tab_strip_view())) {
      auto* controller = base_region->GetTabStripCollectionController();
      ASSERT_NE(controller, nullptr);
      controller->CloseTab(
          browser_view->browser()->GetTabStripModel()->GetTabAtIndex(index),
          source);
    } else {
      auto* tab_strip = browser_view->horizontal_tab_strip_for_testing();
      ASSERT_NE(tab_strip, nullptr);
      tab_strip->CloseTab(tab_strip->tab_at(index), source);
    }
  }

  TabIcon* GetTabIconFor(BrowserView* browser_view, int index) {
    views::View* tab_view = browser_view->tab_strip_view()->GetTabAnchorView(
        browser_view->browser()
            ->GetTabStripModel()
            ->GetTabAtIndex(index)
            ->GetHandle());
    if (auto* unified_tab = views::AsViewClass<TabView>(tab_view)) {
      return unified_tab->GetTabIconForTesting();
    }
    if (auto* legacy_tab = views::AsViewClass<Tab>(tab_view)) {
      return legacy_tab->GetTabIconForTesting();
    }
    return nullptr;
  }

 private:
  base::test::ScopedFeatureList features_;
};

using WebAppTabStripBrowserTest = WebAppTabStripBrowserTestBase;

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       CustomTabBarUpdateOnTabSwitch) {
  App app = InstallAndLaunch();

  CustomTabBarView* custom_tab_bar =
      app.browser_view->toolbar()->custom_tab_bar();
  EXPECT_FALSE(custom_tab_bar->GetVisible());

  // Add second tab.
  chrome::NewTab(app.browser, NewTabTypes::kNoUserAction);
  ASSERT_EQ(app.browser->GetTabStripModel()->count(), 2);

  // Navigate tab out of scope, custom tab bar should appear.
  GURL in_scope_url = embedded_test_server()->GetURL(kAppPath);
  GURL out_of_scope_url =
      embedded_test_server()->GetURL("/banners/theme-color.html");
  ASSERT_TRUE(content::NavigateToURL(
      app.browser->GetTabStripModel()->GetActiveWebContents(),
      out_of_scope_url));
  EXPECT_EQ(
      app.browser->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL(),
      out_of_scope_url);
  EXPECT_TRUE(custom_tab_bar->GetVisible());

  // Custom tab bar should go away for in scope tab.
  chrome::SelectNextTab(app.browser);
  EXPECT_EQ(
      app.browser->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL(),
      in_scope_url);
  EXPECT_FALSE(custom_tab_bar->GetVisible());

  // Custom tab bar should return for out of scope tab.
  chrome::SelectNextTab(app.browser);
  EXPECT_EQ(
      app.browser->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL(),
      out_of_scope_url);
  EXPECT_TRUE(custom_tab_bar->GetVisible());
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       CustomTabBarStaleOriginOnTabSwitchSpoof) {
  App app = InstallAndLaunch();

  CustomTabBarView* custom_tab_bar =
      app.browser_view->toolbar()->custom_tab_bar();
  EXPECT_FALSE(custom_tab_bar->GetVisible());

  // Add second tab.
  chrome::NewTab(app.browser, NewTabTypes::kNoUserAction);
  ASSERT_EQ(app.browser->GetTabStripModel()->count(), 2);

  GURL out_of_scope_url1 =
      embedded_test_server()->GetURL("a.com", "/banners/theme-color.html");
  GURL out_of_scope_url2 =
      embedded_test_server()->GetURL("b.com", "/banners/theme-color.html");

  // Navigate Tab 1 (active) to out_of_scope_url2.
  content::WebContents* tab2 =
      app.browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab2, out_of_scope_url2));
  EXPECT_TRUE(custom_tab_bar->GetVisible());
  std::u16string expected_loc2 = web_app::AppBrowserController::FormatUrlOrigin(
      out_of_scope_url2, url_formatter::kFormatUrlOmitDefaults);
  EXPECT_EQ(custom_tab_bar->location_for_testing(), expected_loc2);

  // Switch to Tab 0.
  app.browser->GetTabStripModel()->ActivateTabAt(0);
  content::WebContents* tab1 =
      app.browser->GetTabStripModel()->GetActiveWebContents();
  // Navigate Tab 0 to out_of_scope_url1.
  ASSERT_TRUE(content::NavigateToURL(tab1, out_of_scope_url1));
  EXPECT_TRUE(custom_tab_bar->GetVisible());
  std::u16string expected_loc1 = web_app::AppBrowserController::FormatUrlOrigin(
      out_of_scope_url1, url_formatter::kFormatUrlOmitDefaults);
  EXPECT_EQ(custom_tab_bar->location_for_testing(), expected_loc1);

  // Now switch back to Tab 1.
  app.browser->GetTabStripModel()->ActivateTabAt(1);
  // Custom tab bar should update to show expected_loc2.
  EXPECT_EQ(custom_tab_bar->location_for_testing(), expected_loc2);

  // Switch back to Tab 0.
  app.browser->GetTabStripModel()->ActivateTabAt(0);
  // Custom tab bar should update to show expected_loc1.
  EXPECT_EQ(custom_tab_bar->location_for_testing(), expected_loc1);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, PopOutTabOnInstall) {
  GURL start_url = embedded_test_server()->GetURL("/web_apps/basic.html");

  NavigateViaLinkClickToURLAndWait(browser(), start_url);

  // Install the site with the user display mode set to kTabbed.
  BrowserWindowInterface* app_browser;
  webapps::AppId app_id;
  {
    ui_test_utils::BrowserCreatedObserver browser_created_observer;
    base::RunLoop run_loop;
    auto* provider = WebAppProvider::GetForTest(browser()->GetProfile());
    DCHECK(provider);
    test::WaitUntilReady(provider);
    provider->scheduler().FetchManifestAndInstall(
        webapps::WebappInstallSource::MENU_BROWSER_TAB,
        browser()->GetTabStripModel()->GetActiveWebContents()->GetWeakPtr(),
        base::BindLambdaForTesting(
            [](base::WeakPtr<WebAppScreenshotFetcher>, content::WebContents*,
               std::unique_ptr<web_app::WebAppInstallInfo> web_app_info,
               WebAppInstallationAcceptanceCallback acceptance_callback) {
              web_app_info->user_display_mode = mojom::UserDisplayMode::kTabbed;
              std::move(acceptance_callback)
                  .Run(/*user_accepted=*/true, std::move(web_app_info),
                       base::BindOnce(
                           [](bool success,
                              base::OnceClosure reparent_or_launch_app) {
                             if (success && reparent_or_launch_app) {
                               std::move(reparent_or_launch_app).Run();
                             }
                           }));
            }),
        base::BindLambdaForTesting(
            [&run_loop, &app_id](const webapps::AppId& installed_app_id,
                                 webapps::InstallResultCode code) {
              DCHECK_EQ(code, webapps::InstallResultCode::kSuccessNewInstall);
              app_id = installed_app_id;
              run_loop.Quit();
            }),
        FallbackBehavior::kAllowFallbackDataAlways);
    run_loop.Run();
    app_browser = browser_created_observer.Wait();
    ASSERT_TRUE(app_browser);
    EXPECT_NE(app_browser, browser());
  }

  // After installing a tabbed display mode app the install page should pop out
  // to a standalone app window.
  EXPECT_TRUE(AppBrowserController::IsForWebApp(app_browser, app_id));
  EXPECT_EQ(
      browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL(),
      GURL("chrome://newtab/"));
}

// TODO(crbug.com/40598974) Enabled tab strip for web apps on non-Chrome OS.
#if BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       ActiveTabColorIsBackgroundColor) {
  // Ensure we're not using the system theme on Linux.
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(browser()->GetProfile());
  theme_service->UseDefaultTheme();

  webapps::AppId app_id = Install();

  // Trigger the launch but do not wait for the web contents to load.
  web_app::WebAppProvider* provider =
      web_app::WebAppProvider::GetForLocalAppsUnchecked(profile());
  base::test::TestFuture<base::WeakPtr<BrowserWindowInterface>,
                         base::WeakPtr<content::WebContents>,
                         apps::LaunchContainer>
      future;
  provider->scheduler().LaunchAppWithCustomParams(
      apps::AppLaunchParams(app_id,
                            apps::LaunchContainer::kLaunchContainerWindow,
                            ui::mojom::WindowOpenDisposition::kCurrentTab,
                            apps::LaunchSource::kFromTest),
      future.GetCallback());
  content::WebContents* web_contents = future.template Get<1>().get();
  ASSERT_TRUE(web_contents);
  BrowserWindowInterface* app_browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  App app{app_id, app_browser,
          BrowserView::GetBrowserViewForBrowser(app_browser), web_contents};

  EXPECT_EQ(registrar().GetAppBackgroundColor(app.id), kAppBackgroundColor);

  // Expect manifest background color prior to page loading.
  {
    ASSERT_FALSE(
        app.web_contents->IsDocumentOnLoadCompletedInPrimaryMainFrame());
    EXPECT_EQ(web_app::AppBrowserController::From(app.browser)
                  ->GetBackgroundColor()
                  .value(),
              kAppBackgroundColor);
    EXPECT_EQ(GetTabColor(app.browser_view), kAppBackgroundColor);
  }

  // Expect initial page background color to be white.
  {
    content::BackgroundColorChangeWaiter(app.web_contents).Wait();
    EXPECT_EQ(web_app::AppBrowserController::From(app.browser)
                  ->GetBackgroundColor()
                  .value(),
              SK_ColorWHITE);
    EXPECT_EQ(GetTabColor(app.browser_view), SK_ColorWHITE);
  }

  // Ensure HTML document has loaded before we execute JS in it.
  content::AwaitDocumentOnLoadCompleted(app.web_contents);

  // Set document color to black and read tab background color.
  {
    content::BackgroundColorChangeWaiter waiter(app.web_contents);
    EXPECT_TRUE(content::ExecJs(
        app.web_contents, "document.body.style.backgroundColor = 'black';"));
    waiter.Wait();
    EXPECT_EQ(web_app::AppBrowserController::From(app.browser)
                  ->GetBackgroundColor()
                  .value(),
              SK_ColorBLACK);
    EXPECT_EQ(GetTabColor(app.browser_view), SK_ColorBLACK);
  }

  // Update document color to cyan and check that the tab color matches.
  {
    content::BackgroundColorChangeWaiter waiter(app.web_contents);
    EXPECT_TRUE(content::ExecJs(
        app.web_contents, "document.body.style.backgroundColor = 'cyan';"));
    waiter.Wait();
    EXPECT_EQ(web_app::AppBrowserController::From(app.browser)
                  ->GetBackgroundColor()
                  .value(),
              SK_ColorCYAN);
    EXPECT_EQ(GetTabColor(app.browser_view), SK_ColorCYAN);
  }
}

#endif  // BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, AutoNewTabUrl) {
  GURL start_url = embedded_test_server()->GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_tabbed_display_override.json");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);
  EXPECT_EQ(
      app_browser->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL(),
      registrar().GetAppStartUrl(app_id));
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, NewTabUrl) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);
  EXPECT_EQ(
      app_browser->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL(),
      embedded_test_server()->GetURL("/web_apps/favicon_only.html"));
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, NonTabbedWebApp) {
  Profile* profile = browser()->GetProfile();

  auto web_app_info = web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(
      embedded_test_server()->GetURL(kAppPath));
  web_app_info->title = u"Test app";
  webapps::AppId app_id = test::InstallWebApp(profile, std::move(web_app_info));

  BrowserWindowInterface* app_browser =
      web_app::LaunchWebAppBrowser(profile, app_id);

  EXPECT_TRUE(web_app::AppBrowserController::From(app_browser)
                  ->ShouldHideNewTabButton());
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, InstallingPinsHomeTab) {
  GURL start_url = embedded_test_server()->GetURL(
      "/web_apps/tab_strip_customizations.html#blah");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  // The URL of the pinned home tab should include the fragment.
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  // App should have a new tab button.
  EXPECT_FALSE(web_app::AppBrowserController::From(app_browser)
                   ->ShouldHideNewTabButton());
}

// Tests that the monochrome app icon is used on the home tab and it is
// correctly colored.
IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, MonochromeAppIconOnHomeTab) {
  // Ensure we're not using the system theme on Linux.
  ThemeService* theme_service =
      ThemeServiceFactory::GetForProfile(browser()->GetProfile());
  theme_service->UseDefaultTheme();

  GURL start_url = embedded_test_server()->GetURL(
      "/web_apps/get_manifest.html?tab_strip_fixed_home_scope.json");

  base::RunLoop run_loop;
  WebAppProvider::GetForTest(browser()->GetProfile())
      ->icon_manager()
      .SetFaviconMonochromeReadCallbackForTesting(base::BindLambdaForTesting(
          [&](const webapps::AppId& cached_app_id) { run_loop.Quit(); }));

  webapps::AppId app_id = InstallWebAppInNewTabAndClose(browser(), start_url);
  run_loop.Run();

  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  TabIcon* tab_icon =
      GetTabIconFor(BrowserView::GetBrowserViewForBrowser(app_browser), 0);

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->active_index(), 0);

  const SkBitmap* favicon_bitmap = tab_icon->GetThemedIconForTesting().bitmap();

  EXPECT_EQ(favicon_bitmap->width(), 16);
  EXPECT_EQ(favicon_bitmap->height(), 16);
  EXPECT_EQ(gfx::kGoogleGrey900, favicon_bitmap->getColor(0, 0));

  // Adding a new tab causes the home tab to be inactive and colored black (the
  // app theme_color), so the icon should change color.
  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);

  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 1);

  favicon_bitmap = tab_icon->GetThemedIconForTesting().bitmap();

  EXPECT_EQ(favicon_bitmap->width(), 16);
  EXPECT_EQ(favicon_bitmap->height(), 16);
  EXPECT_EQ(SK_ColorWHITE, favicon_bitmap->getColor(0, 0));
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, InstallFromNonHomeTabUrl) {
  GURL install_url = embedded_test_server()->GetURL(
      "/web_apps/get_manifest.html?tab_strip_customizations.json");
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(install_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect the home tab was opened in addition to the install URL.
  EXPECT_EQ(tab_strip->count(), 2);
  // Home tab - start URL.
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  // Regular tab (active) - install URL.
  EXPECT_FALSE(tab_strip->IsTabPinned(1));
  EXPECT_EQ(tab_strip->active_index(), 1);
  EXPECT_EQ(tab_strip->GetWebContentsAt(1)->GetVisibleURL(), install_url);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, OpeningPinsHomeTab) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  // Install and close app.
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  CloseAndWait(app_browser);

  // Launch the app to a non home tab URL.
  app_browser = LaunchWebAppToURL(
      browser()->GetProfile(), app_id,
      embedded_test_server()->GetURL("/web_apps/favicon_only.html"));
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect the home tab was opened in addition to the launch URL.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(),
            registrar().GetAppStartUrl(app_id));
  EXPECT_EQ(tab_strip->active_index(), 1);

  // Open app at home tab URL.
  EXPECT_EQ(app_browser,
            LaunchWebAppToURL(browser()->GetProfile(), app_id, start_url));

  // Expect the home tab to be focused.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, ReparentingPinsHomeTab) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  // Install and close app.
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  CloseAndWait(app_browser);

  // Navigate to the app URL in the browser.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("/web_apps/favicon_only.html")));
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Reparent web contents into app browser.
  app_browser =
      web_app::ReparentWebContentsIntoAppBrowser(web_contents, app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  // Expect the pinned home tab to also be opened.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(),
            registrar().GetAppStartUrl(app_id));
  EXPECT_EQ(tab_strip->active_index(), 1);

  // Navigate to home tab URL in the browser.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL(
                     "/web_apps/tab_strip_customizations.html")));
  web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  // Reparent web contents into app browser.
  EXPECT_EQ(app_browser,
            web_app::ReparentWebContentsIntoAppBrowser(web_contents, app_id));
  tab_strip = app_browser->GetTabStripModel();

  // Expect home tab to be focused.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(),
            registrar().GetAppStartUrl(app_id));
  EXPECT_EQ(tab_strip->active_index(), 0);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, NavigationThrottle) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect app opened with pinned home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  // Navigate to a non home tab URL.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL("/web_apps/get_manifest.html"));

  // Expect URL to have opened in new tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 1);
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->GetWebContentsAt(1)->GetVisibleURL(),
            embedded_test_server()->GetURL("/web_apps/get_manifest.html"));

  // Navigate to home tab URL with hash ref.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL(
                     "/web_apps/tab_strip_customizations.html#some_hash"));

  // Expect navigation to happen in home tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(),
            embedded_test_server()->GetURL(
                "/web_apps/tab_strip_customizations.html#some_hash"));

  // Navigate to a non home tab URL.
  OpenUrlAndWait(app_browser, embedded_test_server()->GetURL(
                                  "/web_apps/get_manifest.html?blah"));

  // Expect URL to have opened in new tab.
  EXPECT_EQ(tab_strip->count(), 3);
  EXPECT_EQ(tab_strip->active_index(), 1);
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(),
            embedded_test_server()->GetURL(
                "/web_apps/tab_strip_customizations.html#some_hash"));
  EXPECT_EQ(tab_strip->GetWebContentsAt(1)->GetVisibleURL(),
            embedded_test_server()->GetURL("/web_apps/get_manifest.html?blah"));
  EXPECT_EQ(tab_strip->GetWebContentsAt(2)->GetVisibleURL(),
            embedded_test_server()->GetURL("/web_apps/get_manifest.html"));

  // Navigate to home tab URL.
  OpenUrlAndWait(app_browser, start_url);

  // Expect navigation to happen in home tab.
  EXPECT_EQ(tab_strip->count(), 3);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, TargetBlankLink) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Open a second tab then refocus the home tab.
  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);
  tab_strip->ActivateTabAt(0);

  TabAddedAndRemovedWaiter added_removed_waiter(tab_strip);

  // Navigate to a home tab URL via a target=_blank link.
  content::TestNavigationObserver nav_observer(
      tab_strip->GetActiveWebContents(), 1);
  ASSERT_TRUE(ExecJs(
      tab_strip->GetActiveWebContents(),
      "document.getElementById('test-link-with-blank-target').click();"));

  added_removed_waiter.Wait();

  nav_observer.Wait();

  // Expect no new tab was opened, and the home tab is focused.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(tab_strip->GetActiveWebContents()->GetVisibleURL(),
            embedded_test_server()->GetURL(
                "/web_apps/tab_strip_customizations.html#target_blank"));
  // The home tab was active before the blank tab closed.
  EXPECT_FALSE(added_removed_waiter.active_tab_changed_on_remove());
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, OpenInChrome) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // 'Open in Chrome' menu item should not be enabled for the pinned home tab.
  EXPECT_FALSE(chrome::BrowserCommandController::From(app_browser)
                   ->IsCommandEnabled(IDC_OPEN_IN_CHROME));

  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);
  // 'Open in Chrome' menu item should be enabled for other tabs.
  EXPECT_TRUE(chrome::BrowserCommandController::From(app_browser)
                  ->IsCommandEnabled(IDC_OPEN_IN_CHROME));
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, WebAppMenuModelTabbedApp) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);

  WebAppMenuModel model(nullptr, app_browser);
  model.Init();
  // Check menu contains 'New Tab'.
  EXPECT_TRUE(model.GetIndexOfCommandId(IDC_NEW_TAB).has_value());
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, WebAppMenuModelNonTabbedApp) {
  GURL start_url = embedded_test_server()->GetURL("/web_apps/basic.html");
  webapps::AppId app_id = InstallTestWebApp(start_url, /*await_metric=*/false);
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);

  WebAppMenuModel model(nullptr, app_browser);
  model.Init();
  // Check menu does not contain 'New Tab'.
  EXPECT_FALSE(model.GetIndexOfCommandId(IDC_NEW_TAB).has_value());
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, MoveTabsToNewWindow) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);

  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);

  size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::MoveTabsToNewWindow(app_browser, {1});
  BrowserWindowInterface* new_browser = browser_created_observer.Wait();
  ASSERT_TRUE(new_browser);

  EXPECT_EQ(initial_browser_count + 1,
            GlobalBrowserCollection::GetInstance()->GetSize());

  // Check that the tab made it to a new window.
  EXPECT_NE(app_browser, new_browser);
  EXPECT_TRUE(AppBrowserController::IsForWebApp(new_browser, app_id));
  EXPECT_EQ(app_browser->GetTabStripModel()->count(), 1);

  // Check the new browser contains the moved tab and a pinned home tab.
  EXPECT_EQ(new_browser->GetTabStripModel()->count(), 2);
  EXPECT_TRUE(new_browser->GetTabStripModel()->IsTabPinned(0));
  EXPECT_EQ(
      new_browser->GetTabStripModel()->GetWebContentsAt(0)->GetVisibleURL(),
      start_url);
  EXPECT_EQ(new_browser->GetTabStripModel()->active_index(), 1);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, MoveTabsToExistingWindow) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);

  // Open a second app browser window.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::MoveTabsToNewWindow(app_browser, {1});
  BrowserWindowInterface* app_browser2 = browser_created_observer.Wait();
  ASSERT_TRUE(app_browser2);

  EXPECT_EQ(app_browser->GetTabStripModel()->count(), 1);
  EXPECT_EQ(app_browser2->GetTabStripModel()->count(), 2);

  // Test the "open in existing window" menu option.
  TabMenuModel menu(nullptr, TabMenuModelDelegate::From(app_browser2),
                    app_browser2->GetTabStripModel(),
                    app_browser2->GetTabStripModel()->GetTabAtIndex(1));
  size_t submenu_index =
      menu.GetIndexOfCommandId(TabStripModel::CommandMoveToExistingWindow)
          .value();
  ExistingWindowSubMenuModel* submenu =
      static_cast<ExistingWindowSubMenuModel*>(
          menu.GetSubmenuModelAt(submenu_index));
  EXPECT_EQ(submenu->GetItemCount(), 3u);
  EXPECT_EQ(submenu->GetLabelAt(0),
            l10n_util::GetStringUTF16(IDS_TAB_CXMENU_MOVETOANOTHERNEWWINDOW));
  EXPECT_EQ(submenu->GetTypeAt(1), ui::MenuModel::TYPE_SEPARATOR);
  EXPECT_EQ(submenu->GetLabelAt(2), WindowMetadataController::From(app_browser)
                                        ->GetWindowTitleForCurrentTab(
                                            /*include_app_name=*/false));

  submenu->ExecuteCommand(submenu->GetCommandIdAt(2), 0);

  EXPECT_EQ(app_browser2->GetTabStripModel()->count(), 1);
  EXPECT_EQ(app_browser->GetTabStripModel()->count(), 2);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       OnlyNavigateHomeTabIfDifferentUrl) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect app opened with pinned home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  // Execute some JS to set a variable.
  EXPECT_EQ(base::Value(),
            EvalJs(tab_strip->GetWebContentsAt(0), "var test = 5"));

  // Navigate to a non home tab URL.
  const GURL other_url =
      embedded_test_server()->GetURL("/web_apps/get_manifest.html");
  OpenUrlAndWait(app_browser, other_url);
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 1);

  // Navigate to home tab using the same URL.
  app_browser->OpenGURL(start_url,
                        ui::mojom::WindowOpenDisposition::kCurrentTab);

  // Expect the JS variable to still be set, meaning the page was not navigated.
  EXPECT_EQ(true, EvalJs(tab_strip->GetWebContentsAt(0), "test == 5"));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  // Launch the app to the home tab using the same URL.
  app_browser = LaunchWebAppToURL(browser()->GetProfile(), app_id, start_url);

  // Expect the JS variable to still be set, meaning the page was not navigated.
  EXPECT_EQ(true, EvalJs(tab_strip->GetWebContentsAt(0), "test == 5"));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  // Trigger a renderer-initiated navigation to the same home tab URL from the
  // non home tab. This bypasses BrowserNavigator and reaches
  // `TabbedWebAppNavigationThrottle`, which posts `FocusHomeTabTask()`.
  tab_strip->ActivateTabAt(1);
  ASSERT_EQ(tab_strip->active_index(), 1);
  content::WebContents* home_tab = tab_strip->GetWebContentsAt(0);
  content::WebContents* other_tab = tab_strip->GetWebContentsAt(1);
  ActiveTabWaiter home_tab_waiter(*tab_strip, *home_tab);
  NavigationStartCounter home_tab_navigation_starts(home_tab);
  ASSERT_TRUE(content::ExecJs(
      other_tab, content::JsReplace("window.location.href = $1;", start_url)));
  home_tab_waiter.Wait();

  EXPECT_EQ(home_tab_navigation_starts.count(), 0);
  EXPECT_EQ(true, EvalJs(home_tab, "test == 5"));
  EXPECT_EQ(home_tab->GetVisibleURL(), start_url);
  EXPECT_EQ(other_tab->GetLastCommittedURL(), other_url);
  EXPECT_EQ(tab_strip->active_index(), 0);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, NoFavicons) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // No favicons shown for web apps.
  tabs::TabInterface* const tab_interface = tab_strip->GetActiveTab();
  EXPECT_FALSE(TabUIHelper::From(tab_interface)->ShouldDisplayFavicon());
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       OnlyThrottlePrimaryMainFrame) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();
  content::WebContents* web_contents = tab_strip->GetActiveWebContents();

  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  GURL iframe_url = embedded_test_server()->GetURL("/iframe_blank.html");
  GURL iframe_nav_url =
      embedded_test_server()->GetURL("/web_apps/get_manifest.html");

  content::TestNavigationObserver nav_observer(web_contents, 1);
  EXPECT_TRUE(
      content::NavigateIframeToURL(web_contents, "test", iframe_nav_url));
  nav_observer.Wait();

  // Expect the navigation happened in the iframe and no new tab was opened.
  EXPECT_EQ(iframe_nav_url, nav_observer.last_navigation_url());
  EXPECT_EQ(tab_strip->count(), 1);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, DontCreateThrottleForReload) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();
  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Reload.
  content::TestNavigationObserver reload_nav_observer(
      tab_strip->GetActiveWebContents(), 1);
  chrome::Reload(app_browser, ui::mojom::WindowOpenDisposition::kCurrentTab);
  reload_nav_observer.Wait();

  // Expect the reload did not cause a new tab to open.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
}

// Tests that a navigation to a home tab URL in another tab does not navigate or
// activate the home tab synchronously. `LoadIfNecessary()` starts the
// navigation, and the code below it on the stack must not see the home tab
// change (crbug.com/590077504).
IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       FocusHomeTabIsNotSynchronousOnLoadIfNecessary) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();
  ASSERT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Open a non home tab.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL("/web_apps/get_manifest.html"));
  ASSERT_EQ(tab_strip->count(), 2);
  ASSERT_EQ(tab_strip->active_index(), 1);
  content::WebContents* home_tab = tab_strip->GetWebContentsAt(0);
  content::WebContents* other_tab = tab_strip->GetWebContentsAt(1);

  // Give the non home tab a home tab URL.
  const GURL home_tab_url = embedded_test_server()->GetURL(
      "/web_apps/tab_strip_customizations.html#replaced");
  ASSERT_NO_FATAL_FAILURE(ReplaceState(other_tab, home_tab_url));

  // Kill the renderer of the home tab. A navigation in the home tab then
  // replaces its `RenderFrameHost` when the navigation starts.
  content::RenderProcessHost* home_process =
      home_tab->GetPrimaryMainFrame()->GetProcess();
  content::RenderProcessHostWatcher exit_watcher(
      home_process, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  home_process->Shutdown(content::RESULT_CODE_KILLED);
  exit_watcher.Wait();
  content::RenderFrameHostWrapper home_rfh(home_tab->GetPrimaryMainFrame());

  NavigationStartCounter home_tab_navigation_starts(home_tab);
  content::TestNavigationObserver home_tab_observer(home_tab, 1);

  // Reload the non home tab with `LoadIfNecessary()`, like a discarded tab
  // that becomes active.
  other_tab->GetController().SetNeedsReload();
  other_tab->GetController().LoadIfNecessary();

  // The throttle canceled the navigation and posted the work in the home tab.
  EXPECT_EQ(tab_strip->active_index(), 1);
  EXPECT_FALSE(home_rfh.IsDestroyed());
  EXPECT_EQ(home_tab_navigation_starts.count(), 0);

  // The posted task navigates and activates the home tab.
  home_tab_observer.Wait();
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(home_tab->GetLastCommittedURL(), home_tab_url);
  EXPECT_EQ(other_tab->GetLastCommittedURL(), home_tab_url);
}

// Tests that a navigation to a non home tab URL in the home tab does not open
// a new tab synchronously.
IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       OpenInNewTabIsNotSynchronousOnLoadIfNecessary) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();
  ASSERT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));
  ASSERT_EQ(tab_strip->count(), 1);
  content::WebContents* home_tab = tab_strip->GetWebContentsAt(0);

  // Give the home tab a non home tab URL.
  const GURL other_url =
      embedded_test_server()->GetURL("/web_apps/get_manifest.html");
  ASSERT_NO_FATAL_FAILURE(ReplaceState(home_tab, other_url));

  ui_test_utils::TabAddedWaiter tab_added_waiter(app_browser);

  // Reload the home tab with `LoadIfNecessary()`.
  home_tab->GetController().SetNeedsReload();
  home_tab->GetController().LoadIfNecessary();

  // The throttle canceled the navigation and posted the open of the new tab.
  EXPECT_EQ(tab_strip->count(), 1);

  // The posted task opens the new tab.
  content::WebContents* new_tab = tab_added_waiter.Wait();
  content::WaitForLoadStop(new_tab);
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 1);
  EXPECT_EQ(tab_strip->GetWebContentsAt(1), new_tab);
  EXPECT_EQ(new_tab->GetLastCommittedURL(), other_url);
}

// Tests that the posted home tab task does nothing when the home tab is gone
// before the task runs.
IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       FocusHomeTabTaskAfterAllTabsClosed) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();
  ASSERT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Open a non home tab, and give it a home tab URL.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL("/web_apps/get_manifest.html"));
  ASSERT_EQ(tab_strip->count(), 2);
  ASSERT_EQ(tab_strip->active_index(), 1);
  base::WeakPtr<content::WebContents> home_tab =
      tab_strip->GetWebContentsAt(0)->GetWeakPtr();
  content::WebContents* other_tab = tab_strip->GetWebContentsAt(1);
  ASSERT_NO_FATAL_FAILURE(ReplaceState(
      other_tab, embedded_test_server()->GetURL(
                     "/web_apps/tab_strip_customizations.html#replaced")));

  ui_test_utils::BrowserDestroyedObserver browser_destroyed(app_browser);

  // Reload the non home tab. The throttle posts the home tab task.
  other_tab->GetController().SetNeedsReload();
  other_tab->GetController().LoadIfNecessary();
  EXPECT_EQ(tab_strip->active_index(), 1);

  // Close all tabs before the posted task runs. The window closes later.
  tab_strip->CloseAllTabs();
  EXPECT_FALSE(home_tab);

  // The posted task runs before the window closes, and must not crash.
  browser_destroyed.Wait();
}

// Tests that the posted home tab task does nothing when the window starts
// closing via beforeunload while all tabs are still alive.
IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       FocusHomeTabTaskWhenWindowIsClosing) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();
  ASSERT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Open a tab with a beforeunload handler so window close keeps tabs alive.
  const GURL other_url =
      embedded_test_server()->GetURL("/web_apps/get_manifest.html");
  OpenUrlAndWait(app_browser, other_url);
  ASSERT_EQ(tab_strip->count(), 2);
  ASSERT_EQ(tab_strip->active_index(), 1);
  content::WebContents* blocking_tab = tab_strip->GetWebContentsAt(1);
  ASSERT_NO_FATAL_FAILURE(AddBeforeUnloadHandler(blocking_tab));

  // Open a second non home tab, and give it a home tab URL.
  tab_strip->ActivateTabAt(0);
  OpenUrlAndWait(app_browser, other_url);
  ASSERT_EQ(tab_strip->count(), 3);
  ASSERT_EQ(tab_strip->active_index(), 1);
  ASSERT_EQ(tab_strip->GetWebContentsAt(2), blocking_tab);
  base::WeakPtr<content::WebContents> home_tab =
      tab_strip->GetWebContentsAt(0)->GetWeakPtr();
  content::WebContents* other_tab = tab_strip->GetWebContentsAt(1);
  ASSERT_NO_FATAL_FAILURE(ReplaceState(
      other_tab, embedded_test_server()->GetURL(
                     "/web_apps/tab_strip_customizations.html#replaced")));

  NavigationStartCounter home_tab_navigation_starts(home_tab.get());

  // Reload the non home tab. The throttle posts `FocusHomeTabTask()`.
  other_tab->GetController().SetNeedsReload();
  other_tab->GetController().LoadIfNecessary();
  EXPECT_EQ(tab_strip->active_index(), 1);

  // Start closing the window before the posted task runs.
  chrome::CloseWindow(app_browser);
  ASSERT_TRUE(
      UnloadController::From(app_browser)->is_attempting_to_close_browser());
  ASSERT_FALSE(tab_strip->closing_all());
  ASSERT_FALSE(app_browser->IsDeleteScheduled());
  ASSERT_TRUE(home_tab);

  // Wait for the posted `FocusHomeTabTask()` on this sequence to run.
  base::RunLoop task_barrier;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, task_barrier.QuitClosure());
  task_barrier.Run();

  // `FocusHomeTabTask()` returned early because the window is closing, even
  // though `home_tab` is still alive.
  EXPECT_TRUE(home_tab);
  EXPECT_EQ(tab_strip->count(), 3);
  EXPECT_TRUE(
      UnloadController::From(app_browser)->is_attempting_to_close_browser());
  EXPECT_FALSE(tab_strip->closing_all());
  EXPECT_FALSE(app_browser->IsDeleteScheduled());
  EXPECT_EQ(home_tab_navigation_starts.count(), 0);
  EXPECT_EQ(home_tab->GetLastCommittedURL(), start_url);
  EXPECT_NE(tab_strip->active_index(), 0);

  // Accept the beforeunload dialog so the window closes cleanly.
  javascript_dialogs::AppModalDialogController* dialog =
      ui_test_utils::WaitForAppModalDialog();
  ASSERT_TRUE(dialog);
  ASSERT_TRUE(dialog->is_before_unload_dialog());
  ui_test_utils::BrowserDestroyedObserver browser_destroyed(app_browser);
  dialog->view()->AcceptAppModalDialog();
  browser_destroyed.Wait();
}

// Tests that the posted new tab task does nothing when the home tab is gone
// before the task runs.
IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       OpenInNewTabTaskAfterAllTabsClosed) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();
  ASSERT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));
  ASSERT_EQ(tab_strip->count(), 1);

  base::WeakPtr<content::WebContents> home_tab =
      tab_strip->GetWebContentsAt(0)->GetWeakPtr();
  ASSERT_NO_FATAL_FAILURE(ReplaceState(
      home_tab.get(),
      embedded_test_server()->GetURL("/web_apps/get_manifest.html")));

  ui_test_utils::BrowserDestroyedObserver browser_destroyed(app_browser);

  // Reload the home tab. The throttle posts `OpenInNewTabTask()`.
  home_tab->GetController().SetNeedsReload();
  home_tab->GetController().LoadIfNecessary();
  EXPECT_EQ(tab_strip->count(), 1);

  // Close all tabs before the posted task runs. The window closes later.
  tab_strip->CloseAllTabs();
  EXPECT_FALSE(home_tab);

  // The posted task runs before the window closes, and must not crash.
  browser_destroyed.Wait();
}

// Tests that the posted new tab task does nothing when the window starts
// closing via beforeunload while the home tab is still alive.
IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       OpenInNewTabTaskWhenWindowIsClosing) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();
  ASSERT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Open a tab with a beforeunload handler so window close keeps tabs alive.
  const GURL other_url =
      embedded_test_server()->GetURL("/web_apps/get_manifest.html");
  OpenUrlAndWait(app_browser, other_url);
  ASSERT_EQ(tab_strip->count(), 2);
  ASSERT_EQ(tab_strip->active_index(), 1);
  ASSERT_NO_FATAL_FAILURE(
      AddBeforeUnloadHandler(tab_strip->GetWebContentsAt(1)));

  // Give the home tab a non home tab URL.
  tab_strip->ActivateTabAt(0);
  ASSERT_EQ(tab_strip->active_index(), 0);
  base::WeakPtr<content::WebContents> home_tab =
      tab_strip->GetWebContentsAt(0)->GetWeakPtr();
  ASSERT_NO_FATAL_FAILURE(ReplaceState(home_tab.get(), other_url));

  // Reload the home tab. The throttle posts `OpenInNewTabTask()`.
  home_tab->GetController().SetNeedsReload();
  home_tab->GetController().LoadIfNecessary();
  EXPECT_EQ(tab_strip->count(), 2);

  // Start closing the window before the posted task runs.
  chrome::CloseWindow(app_browser);
  ASSERT_TRUE(
      UnloadController::From(app_browser)->is_attempting_to_close_browser());
  ASSERT_FALSE(tab_strip->closing_all());
  ASSERT_FALSE(app_browser->IsDeleteScheduled());
  ASSERT_TRUE(home_tab);

  // Wait for the posted `OpenInNewTabTask()` on this sequence to run.
  base::RunLoop task_barrier;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, task_barrier.QuitClosure());
  task_barrier.Run();

  // `OpenInNewTabTask()` returned early because the window is closing, even
  // though `home_tab` is still alive.
  EXPECT_TRUE(home_tab);
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_TRUE(
      UnloadController::From(app_browser)->is_attempting_to_close_browser());
  EXPECT_FALSE(tab_strip->closing_all());
  EXPECT_FALSE(app_browser->IsDeleteScheduled());

  // Accept the beforeunload dialog so the window closes cleanly.
  javascript_dialogs::AppModalDialogController* dialog =
      ui_test_utils::WaitForAppModalDialog();
  ASSERT_TRUE(dialog);
  ASSERT_TRUE(dialog->is_before_unload_dialog());
  ui_test_utils::BrowserDestroyedObserver browser_destroyed(app_browser);
  dialog->view()->AcceptAppModalDialog();
  browser_destroyed.Wait();
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, QueryParamsInStartUrl) {
  GURL start_url = embedded_test_server()->GetURL(
      "/web_apps/get_manifest.html?tab_strip_query_params_in_start_url.json");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect only the home tab was opened.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);

  // Navigate to start_url with different query params.
  OpenUrlAndWait(app_browser, embedded_test_server()->GetURL(
                                  "/web_apps/get_manifest.html?query=param"));

  // Expect navigation to happen in a new tab in that window.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->active_index(), 1);
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->GetWebContentsAt(1)->GetVisibleURL(),
            embedded_test_server()->GetURL(
                "/web_apps/get_manifest.html?query=param"));

  // Navigate to start_url.
  GURL start_url_with_fragment = embedded_test_server()->GetURL(
      "/web_apps/"
      "get_manifest.html?tab_strip_query_params_in_start_url.json#param");
  OpenUrlAndWait(app_browser, start_url_with_fragment);

  // Expect that the home tab is focused and the new tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(),
            start_url_with_fragment);
  EXPECT_EQ(tab_strip->GetWebContentsAt(1)->GetVisibleURL(),
            embedded_test_server()->GetURL(
                "/web_apps/get_manifest.html?query=param"));
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       OutOfScopeNavigationFromHomeTab) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect app opened with pinned home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  // Navigate to an out of scope URL.
  OpenUrlAndWait(app_browser, GURL("https://www.example.com"));

  // Expect URL to have opened in a new browser tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(
      browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL(),
      GURL("https://www.example.com"));
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, TabbedModeMediaCSS) {
  GURL start_url = embedded_test_server()->GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_tabbed_display_override.json");
  webapps::AppId app_id = InstallTestWebApp(start_url);

  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  content::WebContents* web_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();

  std::string match_media_standalone =
      "window.matchMedia('(display-mode: standalone)').matches;";
  std::string match_media_tabbed =
      "window.matchMedia('(display-mode: tabbed)').matches;";
  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));
  ASSERT_FALSE(EvalJs(web_contents, match_media_standalone).ExtractBool());
  ASSERT_TRUE(EvalJs(web_contents, match_media_tabbed).ExtractBool());
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       CloseTabCommandDisabledForHomeTab) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect app opened with pinned home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  chrome::BrowserCommandController* commandController =
      chrome::BrowserCommandController::From(app_browser);
  // Close tab command should be enabled since the home tab is the only tab.
  EXPECT_TRUE(commandController->IsCommandEnabled(IDC_CLOSE_TAB));

  // Open a new tab.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL("/web_apps/get_manifest.html"));
  EXPECT_EQ(tab_strip->count(), 2);

  // Close tab command should be enabled since this is not the home tab.
  EXPECT_TRUE(commandController->IsCommandEnabled(IDC_CLOSE_TAB));

  tab_strip->ActivateTabAt(0);

  // Close tab command should not be enabled for home tab when there are
  // multiple tabs open.
  EXPECT_FALSE(commandController->IsCommandEnabled(IDC_CLOSE_TAB));
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       MiddleClickDoesntCloseHomeTab) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip_model = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect app opened with pinned home tab.
  EXPECT_EQ(tab_strip_model->count(), 1);
  EXPECT_TRUE(tab_strip_model->IsTabPinned(0));
  EXPECT_EQ(tab_strip_model->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip_model->active_index(), 0);

  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(app_browser);

  // Open another tab.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL("/web_apps/get_manifest.html"));
  EXPECT_EQ(tab_strip_model->count(), 2);

  // Home tab should not be closable.
  CloseTabFor(browser_view, 0);
  EXPECT_EQ(tab_strip_model->count(), 2);

  // Non home tab should be closable.
  CloseTabFor(browser_view, 1);
  EXPECT_EQ(tab_strip_model->count(), 1);

  // The home tab is the only tab open so it can be closed.
  CloseTabFor(browser_view, 0);
  EXPECT_EQ(tab_strip_model->count(), 0);
}

// Tests that the home tab is not closable unless it is the only tab left in the
// window. This is to ensure that window.close() does not close the home tab.
IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, HomeTabCantBeClosedUsingJS) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect app opened with pinned home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  UnloadController* unload_controller = UnloadController::From(app_browser);

  // Check that the home tab can be closed since it is the only tab in the
  // window.
  EXPECT_TRUE(unload_controller->CanCloseContentsForTesting(
      tab_strip->GetWebContentsAt(0)));

  // Open another tab.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL("/web_apps/get_manifest.html"));
  EXPECT_EQ(tab_strip->count(), 2);

  // Check that the home tab can't be closed.
  EXPECT_FALSE(unload_controller->CanCloseContentsForTesting(
      tab_strip->GetWebContentsAt(0)));

  // Check that non home tab is closable.
  EXPECT_TRUE(unload_controller->CanCloseContentsForTesting(
      tab_strip->GetWebContentsAt(1)));
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, HomeTabScopeSegmentWildcard) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect app opened with pinned home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);
  // Navigate to an out of home tab scope URL.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL("/web_apps/favicon_only.html"));
  // Expect URL to have opened in a new  tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 1);

  // Navigate to an in home tab scope URL.
  OpenUrlAndWait(app_browser, embedded_test_server()->GetURL(
                                  "/web_apps/title_appname_prefix.html"));
  // Expect it was opened in home tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(
      tab_strip->GetActiveWebContents()->GetVisibleURL(),
      embedded_test_server()->GetURL("/web_apps/title_appname_prefix.html"));

  // Navigate to start_url.
  OpenUrlAndWait(app_browser, start_url);
  // Expect it was opened in home tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(tab_strip->GetActiveWebContents()->GetVisibleURL(), start_url);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, HomeTabScopeFixedString) {
  GURL start_url = embedded_test_server()->GetURL(
      "/web_apps/get_manifest.html?tab_strip_fixed_home_scope.json");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect app opened with pinned home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  // Navigate to an in home tab scope URL.
  OpenUrlAndWait(app_browser, embedded_test_server()->GetURL(
                                  "/web_apps/title_appname_prefix.html"));
  // Expect it was opened in home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(
      tab_strip->GetActiveWebContents()->GetVisibleURL(),
      embedded_test_server()->GetURL("/web_apps/title_appname_prefix.html"));

  // Navigate to an out of home tab scope URL.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL("/web_apps/favicon_only.html"));
  // Expect URL to have opened in a new  tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 1);

  // Navigate to another in home tab scope URL.
  OpenUrlAndWait(app_browser, embedded_test_server()->GetURL(
                                  "/web_apps/tab_strip_customizations.html"));
  // Expect it was opened in home tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(tab_strip->GetActiveWebContents()->GetVisibleURL(),
            embedded_test_server()->GetURL(
                "/web_apps/tab_strip_customizations.html"));

  // Navigate to start_url.
  OpenUrlAndWait(app_browser, start_url);
  // Expect it was opened in home tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(tab_strip->GetActiveWebContents()->GetVisibleURL(), start_url);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, HomeTabScopeWildcardString) {
  GURL start_url = embedded_test_server()->GetURL(
      "/web_apps/get_manifest.html?tab_strip_wildcard_home_scope.json");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect app opened with pinned home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  // Navigate to an in home tab scope URL.
  OpenUrlAndWait(app_browser, embedded_test_server()->GetURL(
                                  "/web_apps/title_appname_prefix.html"));
  // Expect it was opened in home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(
      tab_strip->GetActiveWebContents()->GetVisibleURL(),
      embedded_test_server()->GetURL("/web_apps/title_appname_prefix.html"));

  // Navigate to an out of home tab scope URL.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL("/banners/theme-color.html"));
  // Expect URL to have opened in a new  tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 1);

  // Navigate to another in home tab scope URL.
  OpenUrlAndWait(app_browser, embedded_test_server()->GetURL(
                                  "/web_apps/standalone/basic.html"));
  // Expect it was opened in home tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(tab_strip->GetActiveWebContents()->GetVisibleURL(),
            embedded_test_server()->GetURL("/web_apps/standalone/basic.html"));

  // Navigate to start_url.
  OpenUrlAndWait(app_browser, start_url);
  // Expect it was opened in home tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_EQ(tab_strip->active_index(), 0);
  EXPECT_EQ(tab_strip->GetActiveWebContents()->GetVisibleURL(), start_url);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, CloseAllTabsCommand) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect app opened with pinned home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);
  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);
  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);

  EXPECT_EQ(tab_strip->count(), 4);

  tab_strip->ExecuteContextMenuCommand(
      tab_strip->GetTabAtIndex(2),
      TabStripModel::ContextMenuCommand::CommandCloseAllTabs);

  // Expect all tabs closed except the home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       NewTabButtonUrlInHomeTabScope) {
  GURL start_url = embedded_test_server()->GetURL(
      "/web_apps/get_manifest.html?tab_strip_wildcard_home_scope.json");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  EXPECT_TRUE(web_app::AppBrowserController::From(app_browser)
                  ->ShouldHideNewTabButton());

  WebAppMenuModel model(nullptr, app_browser);
  model.Init();
  // Check menu does not contain 'New Tab'.
  EXPECT_FALSE(model.GetIndexOfCommandId(IDC_NEW_TAB).has_value());
}

// Tests that middle clicking links to the home tab, opens the link in the home
// tab.
IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, MiddleClickHomeTabLink) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallWebAppFromPage(
      browser(), start_url, {.launch_or_reparent_page_to_app = true});
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect app opened with pinned home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  // Middle click home tab link from the home tab.
  app_browser->OpenGURL(start_url,
                        ui::mojom::WindowOpenDisposition::kNewBackgroundTab);

  // Check we stayed in the home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);

  // Middle click home tab link from a different tab.
  app_browser->OpenGURL(start_url,
                        ui::mojom::WindowOpenDisposition::kNewBackgroundTab);

  // Check it was opened in the home tab.
  EXPECT_EQ(tab_strip->count(), 2);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);
}

// Tests the page title, which is used for accessibility.
IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, PageTitle) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallWebAppFromPage(
      browser(), start_url, {.launch_or_reparent_page_to_app = true});
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  EXPECT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));

  // Expect app opened with pinned home tab.
  EXPECT_EQ(tab_strip->count(), 1);
  EXPECT_TRUE(tab_strip->IsTabPinned(0));
  EXPECT_EQ(tab_strip->GetWebContentsAt(0)->GetVisibleURL(), start_url);
  EXPECT_EQ(tab_strip->active_index(), 0);

  // The tab title starts with the tab name, followed by whether it is pinned
  // but may also have more things after that.
  EXPECT_TRUE(
      base::StartsWith(tabs::GetAccessibleTabLabel(tab_strip->GetTabAtIndex(0),
                                                   /*is_for_tab=*/false),
                       u"Tab Strip Customizations - Pinned"));

  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);
  content::WaitForLoadStop(tab_strip->GetActiveWebContents());

  EXPECT_TRUE(
      base::StartsWith(tabs::GetAccessibleTabLabel(tab_strip->GetTabAtIndex(0),
                                                   /*is_for_tab=*/false),
                       u"Tab Strip Customizations - Pinned"));
  EXPECT_TRUE(
      base::StartsWith(tabs::GetAccessibleTabLabel(tab_strip->GetTabAtIndex(1),
                                                   /*is_for_tab=*/false),
                       u"Favicon only"));
}

#if BUILDFLAG(IS_CHROMEOS)

// Browser tests that verify web-app tab strip behavior when locked (and not
// locked) for OnTask. Only relevant for non-web browser scenarios.
class WebAppTabStripForOnTaskBrowserTest
    : public WebAppTabStripBrowserTestBase,
      public testing::WithParamInterface<bool> {
 public:
  WebAppTabStripForOnTaskBrowserTest() {
    scoped_feature_list_.InitWithFeatureState(
        features::kUseUnifiedLockedStateController,
        is_unified_locked_state_controller_enabled_);
  }
  ~WebAppTabStripForOnTaskBrowserTest() override = default;

 protected:
  const bool is_unified_locked_state_controller_enabled_ = GetParam();

  void PinWindow(BrowserWindowInterface* browser) {
    if (is_unified_locked_state_controller_enabled_) {
      auto* controller = chromeos::LockedStateController::From(browser);
      ASSERT_TRUE(controller);
      controller->Lock(chromeos::LockedState::kOnTaskLocked);
    } else {
      ash::boca::OnTaskLockedController::From(browser)->set_locked_for_on_task(
          true);
      ash::PinWindow(browser->GetWindow()->GetNativeWindow(),
                     /*trusted=*/true);
      // TODO(crbug.com/429215055): This should happen as a part of pin state
      // transition.
      // The legacy path requires manual notification of command controller.
      // In the unified controller path, Lock() internally triggers the
      // delegate's EnterLockedFullscreen, which handles this.
      chrome::BrowserCommandController::From(browser)
          ->LockedFullscreenStateChanged();
    }
    ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(browser));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(WebAppTabStripForOnTaskBrowserTest,
                       MiddleClickDoesNotCloseTabsWhenLockedForOnTask) {
  // Set up app and lock the app for OnTask.
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  const webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* const app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);

  const TabStripModel* const tab_strip_model = app_browser->GetTabStripModel();
  ASSERT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));
  ASSERT_EQ(tab_strip_model->count(), 1);
  ASSERT_TRUE(tab_strip_model->IsTabPinned(0));

  PinWindow(app_browser);

  // Open another tab so we can test tab close behavior on both home and
  // non-home tabs.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL("/web_apps/get_manifest.html"));
  ASSERT_EQ(tab_strip_model->count(), 2);

  // Verify home tab cannot be closed.
  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(app_browser);
  CloseTabFor(browser_view, 0);
  ASSERT_EQ(tab_strip_model->count(), 2);

  // Also verify the non-home tab cannot be closed.
  CloseTabFor(browser_view, 1);
  EXPECT_EQ(tab_strip_model->count(), 2);
}

IN_PROC_BROWSER_TEST_P(WebAppTabStripForOnTaskBrowserTest,
                       MiddleClickCanCloseTabsWhenNotLockedForOnTask) {
  // Set up app and do not lock the app for OnTask.
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  const webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* const app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  if (!is_unified_locked_state_controller_enabled_) {
    ash::boca::OnTaskLockedController::From(app_browser)
        ->set_locked_for_on_task(false);
  }

  const TabStripModel* const tab_strip_model = app_browser->GetTabStripModel();
  ASSERT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));
  ASSERT_EQ(tab_strip_model->count(), 1);
  ASSERT_TRUE(tab_strip_model->IsTabPinned(0));

  // Open another tab so we can test tab close behavior on both home and
  // non-home tabs.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL("/web_apps/get_manifest.html"));
  ASSERT_EQ(tab_strip_model->count(), 2);

  // Verify home tab cannot be closed (default behavior on tabbed web apps).
  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(app_browser);
  CloseTabFor(browser_view, 0);
  ASSERT_EQ(tab_strip_model->count(), 2);

  // Verify the non-home tab can be closed.
  CloseTabFor(browser_view, 1);
  ASSERT_EQ(tab_strip_model->count(), 1);

  // The home tab is the only tab open so it can be closed now.
  CloseTabFor(browser_view, 0);
  EXPECT_EQ(tab_strip_model->count(), 0);
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebAppTabStripForOnTaskBrowserTest,
                         testing::Bool());

#endif  // BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest, HomeTabCantBeClosedViaUI) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallTestWebApp(start_url);
  BrowserWindowInterface* app_browser =
      FindWebAppBrowser(browser()->GetProfile(), app_id);
  TabStripModel* tab_strip_model = app_browser->GetTabStripModel();

  // Open second tab.
  OpenUrlAndWait(app_browser,
                 embedded_test_server()->GetURL("/web_apps/get_manifest.html"));
  ASSERT_EQ(tab_strip_model->count(), 2);

  BrowserView* browser_view =
      BrowserView::GetBrowserViewForBrowser(app_browser);

  // Home tab (tab 0) cannot be closed via UI when multiple tabs exist.
  CloseTabFor(browser_view, 0);
  EXPECT_EQ(tab_strip_model->count(), 2);

  // Non-home tab (tab 1) can be closed.
  CloseTabFor(browser_view, 1);
  EXPECT_EQ(tab_strip_model->count(), 1);

  // Last tab (home tab) can be closed when it is the only remaining tab.
  CloseTabFor(browser_view, 0);
  EXPECT_EQ(tab_strip_model->count(), 0);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       MetricsTabbedWindowWithoutHomeTab) {
  base::HistogramTester histogram_tester;
  App app = InstallAndLaunch();
  TabStripModel* tab_strip = app.browser->GetTabStripModel();

  ASSERT_EQ(tab_strip->count(), 1);
  ASSERT_FALSE(HasPinnedHomeTab(tab_strip));

  EXPECT_THAT(histogram_tester.GetAllSamples(kMaxNonHomeTabsNoHomeTabHistogram),
              testing::ElementsAre(base::Bucket(0, 1), base::Bucket(1, 1)));

  // Opening a 2nd tab reaches threshold 2.
  chrome::NewTab(app.browser, NewTabTypes::kNoUserAction);
  ASSERT_EQ(tab_strip->count(), 2);
  EXPECT_THAT(histogram_tester.GetAllSamples(kMaxNonHomeTabsNoHomeTabHistogram),
              testing::ElementsAre(base::Bucket(0, 1), base::Bucket(1, 1),
                                   base::Bucket(2, 1)));

  // Closing back down to 1 and reopening a 2nd tab must not double-count
  // bucket 2.
  tab_strip->CloseWebContentsAt(1, TabCloseTypes::CLOSE_NONE);
  ASSERT_EQ(tab_strip->count(), 1);
  chrome::NewTab(app.browser, NewTabTypes::kNoUserAction);
  ASSERT_EQ(tab_strip->count(), 2);
  EXPECT_THAT(histogram_tester.GetAllSamples(kMaxNonHomeTabsNoHomeTabHistogram),
              testing::ElementsAre(base::Bucket(0, 1), base::Bucket(1, 1),
                                   base::Bucket(2, 1)));

  // Opening a 3rd tab reaches threshold 3.
  chrome::NewTab(app.browser, NewTabTypes::kNoUserAction);
  ASSERT_EQ(tab_strip->count(), 3);
  EXPECT_THAT(histogram_tester.GetAllSamples(kMaxNonHomeTabsNoHomeTabHistogram),
              testing::ElementsAre(base::Bucket(0, 1), base::Bucket(1, 1),
                                   base::Bucket(2, 1), base::Bucket(3, 1)));
  histogram_tester.ExpectTotalCount(kMaxNonHomeTabsHasHomeTabHistogram, 0);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       MetricsTabbedWindowWithPinnedHomeTab) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallWebAppInNewTabAndClose(browser(), start_url);

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();

  ASSERT_TRUE(registrar().IsTabbedWindowModeEnabled(app_id));
  ASSERT_EQ(tab_strip->count(), 1);
  ASSERT_TRUE(HasPinnedHomeTab(tab_strip));

  // The pinned home tab emits only bucket 0 (0 non-home tabs).
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kMaxNonHomeTabsHasHomeTabHistogram),
      testing::ElementsAre(base::Bucket(0, 1)));

  // 1st non-home content tab emits bucket 1.
  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);
  ASSERT_EQ(tab_strip->count(), 2);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kMaxNonHomeTabsHasHomeTabHistogram),
      testing::ElementsAre(base::Bucket(0, 1), base::Bucket(1, 1)));

  // 2nd non-home content tab emits bucket 2.
  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);
  ASSERT_EQ(tab_strip->count(), 3);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kMaxNonHomeTabsHasHomeTabHistogram),
      testing::ElementsAre(base::Bucket(0, 1), base::Bucket(1, 1),
                           base::Bucket(2, 1)));
  histogram_tester.ExpectTotalCount(kMaxNonHomeTabsNoHomeTabHistogram, 0);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       MetricsNonTabbedStandaloneWindow) {
  Profile* profile = browser()->GetProfile();
  auto web_app_info = web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(
      embedded_test_server()->GetURL(kAppPath));
  web_app_info->title = u"Test app";
  web_app_info->display_mode = DisplayMode::kStandalone;
  web_app_info->user_display_mode = mojom::UserDisplayMode::kStandalone;
  webapps::AppId app_id = test::InstallWebApp(profile, std::move(web_app_info));

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* app_browser =
      web_app::LaunchWebAppBrowser(profile, app_id);
  ASSERT_FALSE(
      web_app::AppBrowserController::From(app_browser)->has_tab_strip());

  histogram_tester.ExpectTotalCount(kMaxNonHomeTabsHasHomeTabHistogram, 0);
  histogram_tester.ExpectTotalCount(kMaxNonHomeTabsNoHomeTabHistogram, 0);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       MetricsReparentingHomeTabDoesNotOvercount) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallWebAppInNewTabAndClose(browser(), start_url);

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  TabStripModel* tab_strip = app_browser->GetTabStripModel();
  ASSERT_EQ(tab_strip->count(), 1);
  ASSERT_TRUE(HasPinnedHomeTab(tab_strip));

  EXPECT_THAT(
      histogram_tester.GetAllSamples(kMaxNonHomeTabsHasHomeTabHistogram),
      testing::ElementsAre(base::Bucket(0, 1)));

  // Reparenting a home-tab URL into a home-tab-only window momentarily inserts
  // a second pinned tab before removing the old one; verify bucket 1 is not
  // emitted.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), start_url));
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  EXPECT_EQ(app_browser,
            web_app::ReparentWebContentsIntoAppBrowser(web_contents, app_id));
  ASSERT_EQ(tab_strip->count(), 1);
  ASSERT_TRUE(HasPinnedHomeTab(tab_strip));
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kMaxNonHomeTabsHasHomeTabHistogram),
      testing::ElementsAre(base::Bucket(0, 1)));

  // Open 1 non-home tab, then reparent the home-tab URL again; verify bucket 2
  // is not emitted.
  chrome::NewTab(app_browser, NewTabTypes::kNoUserAction);
  ASSERT_EQ(tab_strip->count(), 2);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kMaxNonHomeTabsHasHomeTabHistogram),
      testing::ElementsAre(base::Bucket(0, 1), base::Bucket(1, 1)));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), start_url));
  web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  EXPECT_EQ(app_browser,
            web_app::ReparentWebContentsIntoAppBrowser(web_contents, app_id));
  ASSERT_EQ(tab_strip->count(), 2);
  ASSERT_TRUE(HasPinnedHomeTab(tab_strip));
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kMaxNonHomeTabsHasHomeTabHistogram),
      testing::ElementsAre(base::Bucket(0, 1), base::Bucket(1, 1)));
  histogram_tester.ExpectTotalCount(kMaxNonHomeTabsNoHomeTabHistogram, 0);
}

IN_PROC_BROWSER_TEST_F(WebAppTabStripBrowserTest,
                       MetricsMoveTabsBetweenWindows) {
  GURL start_url =
      embedded_test_server()->GetURL("/web_apps/tab_strip_customizations.html");
  webapps::AppId app_id = InstallWebAppInNewTabAndClose(browser(), start_url);

  base::HistogramTester histogram_tester;
  BrowserWindowInterface* app_browser1 = LaunchWebAppBrowser(app_id);
  TabStripModel* tab_strip1 = app_browser1->GetTabStripModel();
  ASSERT_EQ(tab_strip1->count(), 1);
  ASSERT_TRUE(HasPinnedHomeTab(tab_strip1));

  // Open 1 non-home tab in window 1 (reaches threshold 1).
  chrome::NewTab(app_browser1, NewTabTypes::kNoUserAction);
  ASSERT_EQ(tab_strip1->count(), 2);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kMaxNonHomeTabsHasHomeTabHistogram),
      testing::ElementsAre(base::Bucket(0, 1), base::Bucket(1, 1)));

  // Move the non-home tab into a second window of the same app. Window 2 gets
  // a pinned home tab plus the moved tab (emitting buckets 0 and 1); window 1
  // drops back to home-tab-only while retaining its high-water mark of 1.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  chrome::MoveTabsToNewWindow(app_browser1, {1});
  BrowserWindowInterface* app_browser2 = browser_created_observer.Wait();
  ASSERT_TRUE(app_browser2);
  ASSERT_NE(app_browser1, app_browser2);
  TabStripModel* tab_strip2 = app_browser2->GetTabStripModel();
  ASSERT_EQ(tab_strip1->count(), 1);
  ASSERT_EQ(tab_strip2->count(), 2);
  ASSERT_TRUE(HasPinnedHomeTab(tab_strip2));
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kMaxNonHomeTabsHasHomeTabHistogram),
      testing::ElementsAre(base::Bucket(0, 2), base::Bucket(1, 2)));

  // Open 1 non-home tab in window 1 (already reached 1, so no new bucket) and
  // 2 more non-home tabs in window 2 (reaches thresholds 2 and 3).
  chrome::NewTab(app_browser1, NewTabTypes::kNoUserAction);
  ASSERT_EQ(tab_strip1->count(), 2);
  chrome::NewTab(app_browser2, NewTabTypes::kNoUserAction);
  chrome::NewTab(app_browser2, NewTabTypes::kNoUserAction);
  ASSERT_EQ(tab_strip2->count(), 4);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kMaxNonHomeTabsHasHomeTabHistogram),
      testing::ElementsAre(base::Bucket(0, 2), base::Bucket(1, 2),
                           base::Bucket(2, 1), base::Bucket(3, 1)));

  // Move 2 non-home tabs from window 2 into window 1 (which already has a
  // non-home tab). Window 1 advances from 1 to 3 non-home tabs, emitting
  // buckets 2 and 3; window 2's high-water mark is unchanged.
  chrome::MoveTabsToExistingWindow(app_browser2, app_browser1, {1, 2});
  ASSERT_EQ(tab_strip2->count(), 2);
  ASSERT_EQ(tab_strip1->count(), 4);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kMaxNonHomeTabsHasHomeTabHistogram),
      testing::ElementsAre(base::Bucket(0, 2), base::Bucket(1, 2),
                           base::Bucket(2, 2), base::Bucket(3, 2)));
  histogram_tester.ExpectTotalCount(kMaxNonHomeTabsNoHomeTabHistogram, 0);
}

}  // namespace web_app
