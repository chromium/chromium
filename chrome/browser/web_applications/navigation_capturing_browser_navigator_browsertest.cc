// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/apps/app_service/app_registry_cache_waiter.h"
#include "chrome/browser/apps/link_capturing/link_capturing_feature_test_support.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/navigator/browser_navigator_params_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/navigation_capturing_process.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/web_applications/web_app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/ui/web_applications/web_app_launch_navigation_handle_user_data.h"
#include "chrome/browser/web_applications/mojom/user_display_mode.mojom-shared.h"
#include "chrome/browser/web_applications/navigation_capturing_metrics.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom-shared.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/blink/public/mojom/manifest/display_mode.mojom-shared.h"
#include "third_party/blink/public/mojom/manifest/manifest_launch_handler.mojom-shared.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "url/origin.h"

namespace web_app {

namespace {

constexpr char kLandingPage[] = "/web_apps/simple/index.html";
constexpr char kFinalPage[] = "/web_apps/simple/index2.html";
constexpr char kRedirectFromPage[] = "/web_apps/simple2/index.html";
constexpr char kAppNoManifestUrl[] = "/web_apps/no_manifest.html";
constexpr char kNavigateExistingUrl[] =
    "/web_apps/simple_navigate_existing/index.html";
constexpr char kNavigateExistingSecondUrl[] =
    "/web_apps/simple_navigate_existing/index2.html";
constexpr char kFocusExistingUrl[] =
    "/web_apps/simple_focus_existing/index.html";
constexpr char kFocusExistingSecondUrl[] =
    "/web_apps/simple_focus_existing/index2.html";
constexpr char kDisplayBrowserUrl[] = "/web_apps/display_browser.html";
constexpr char kLaunchParamsEnqueueMetricWithNavigation[] =
    "Webapp.NavigationCapturing.LaunchParamsConsumedTime.WithNavigation";
constexpr char kLaunchParamsEnqueueMetricWithoutNavigation[] =
    "Webapp.NavigationCapturing.LaunchParamsConsumedTime.WithoutNavigation";

class NavigationCapturingBrowserNavigatorBrowserTest
    : public WebAppBrowserTestBase {
 public:
  NavigationCapturingBrowserNavigatorBrowserTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {blink::features::kDesktopPWAsTabStrip,
         blink::features::kDesktopPWAsTabStripCustomizations},
        /*disabled_features=*/{});
  }

  void SetUpOnMainThread() override {
    WebAppBrowserTestBase::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  GURL GetLandingPage() const {
    return embedded_test_server()->GetURL(kLandingPage);
  }

  GURL GetFinalPage() const {
    return embedded_test_server()->GetURL(kFinalPage);
  }

  GURL GetAppNoManifestUrl() const {
    return embedded_test_server()->GetURL(kAppNoManifestUrl);
  }

  GURL GetNavigateExistingUrl() const {
    return embedded_test_server()->GetURL(kNavigateExistingUrl);
  }

  GURL GetNavigateExistingSecondUrl() const {
    return embedded_test_server()->GetURL(kNavigateExistingSecondUrl);
  }

  GURL GetFocusExistingUrl() const {
    return embedded_test_server()->GetURL(kFocusExistingUrl);
  }

  GURL GetFocusExistingSecondUrl() const {
    return embedded_test_server()->GetURL(kFocusExistingSecondUrl);
  }

  GURL GetDisplayBrowserUrl() const {
    return embedded_test_server()->GetURL(kDisplayBrowserUrl);
  }

  // InstallTestWebApp should not be called with a url that has a manifest link.
  // This may cause flaky tests as it will be susceptible to manifest update as
  // soon as url loads. Instead, consider using test::InstallWebApp().
  webapps::AppId InstallTestWebApp(
      const GURL& start_url,
      mojom::UserDisplayMode user_display_mode,
      blink::mojom::ManifestLaunchHandler_ClientMode client_mode =
          blink::mojom::ManifestLaunchHandler_ClientMode::kAuto) {
    auto web_app_info =
        WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    web_app_info->scope = start_url.GetWithoutFilename();
    web_app_info->user_display_mode = user_display_mode;
    web_app_info->launch_handler = blink::Manifest::LaunchHandler(client_mode);
    const webapps::AppId app_id =
        test::InstallWebApp(profile(), std::move(web_app_info));
    return app_id;
  }

  std::pair<BrowserWindowInterface*, BrowserWindowInterface*>
  GetTwoDistinctBrowsersForSameApp(const webapps::AppId& app_id,
                                   const GURL& url_to_navigate_to) {
    // First, launch an app browser.
    BrowserWindowInterface* app_browser_to_use = LaunchWebAppBrowser(app_id);

    // Second, create another app browser (LaunchWebAppBrowser() will not work
    // since the launch handling mode makes it look for an existing instance).
    // Mimic navigation capturing via shift click into a new window.
    BrowserWindowInterface* second_app_browser = nullptr;
    {
      NavigateParams params(app_browser_to_use, url_to_navigate_to,
                            ui::PAGE_TRANSITION_LINK);
      params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
      Navigate(&params);
      second_app_browser = params.browser;
    }
    EXPECT_NE(nullptr, second_app_browser);
    EXPECT_NE(second_app_browser, app_browser_to_use);
    test::CompletePageLoadForAllWebContents();
    return {app_browser_to_use, second_app_browser};
  }

 protected:
  void AwaitMetricsAvailableFromRenderer() {
    content::FetchHistogramsFromChildProcesses();
    metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  }

  std::vector<NavigationCapturingDisplayModeResult>
  GetNavigationCapturingFinalDisplayMetric(
      const base::HistogramTester& tester) {
    std::vector<base::Bucket> display_result_buckets =
        tester.GetAllSamples("Webapp.NavigationCapturing.FinalDisplay.Result");
    std::vector<NavigationCapturingDisplayModeResult> bucket_list;
    for (const base::Bucket& bucket : display_result_buckets) {
      for (int count = 0; count < bucket.count; count++) {
        bucket_list.push_back(
            static_cast<NavigationCapturingDisplayModeResult>(bucket.min));
      }
    }
    return bucket_list;
  }

  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       ReusesBrowserWhenWindowCreationBecomesDisallowed) {
  const GURL app_url = GetAppNoManifestUrl();
  InstallTestWebApp(app_url, mojom::UserDisplayMode::kBrowser);

  NavigateParams params(browser(), app_url, ui::PAGE_TRANSITION_LINK);
  params.initiating_profile = profile();
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  auto process = NavigationCapturingProcess::MaybeHandleAppNavigation(params);
  ASSERT_TRUE(process);

  IncognitoModePrefs::SetAvailability(
      profile()->GetPrefs(), policy::IncognitoModeAvailability::kForced);
  auto override_result = process->GetInitialNavigationParamsOverride(params);
  ASSERT_TRUE(override_result);
  EXPECT_EQ(browser(), override_result->browser());
}

class NavigationCapturingWindowCreationBrowserTest
    : public NavigationCapturingBrowserNavigatorBrowserTest,
      public testing::WithParamInterface<blink::mojom::DisplayMode> {};

IN_PROC_BROWSER_TEST_P(NavigationCapturingWindowCreationBrowserTest,
                       CancelsWhenWindowCreationBecomesDisallowed) {
  const GURL app_url = GetAppNoManifestUrl();
  auto web_app_info = WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
  web_app_info->scope = app_url.GetWithoutFilename();
  web_app_info->display_mode = GetParam();
  web_app_info->user_display_mode =
      GetParam() == blink::mojom::DisplayMode::kBrowser
          ? mojom::UserDisplayMode::kBrowser
          : mojom::UserDisplayMode::kStandalone;
  web_app_info->launch_handler = blink::Manifest::LaunchHandler(
      blink::mojom::ManifestLaunchHandler_ClientMode::kNavigateNew);
  test::InstallWebApp(profile(), std::move(web_app_info));

  NavigateParams params(browser(), app_url, ui::PAGE_TRANSITION_LINK);
  params.initiating_profile = profile();
  params.disposition =
      GetParam() == blink::mojom::DisplayMode::kBrowser
          ? ui::mojom::WindowOpenDisposition::kNewWindow
          : ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  auto process = NavigationCapturingProcess::MaybeHandleAppNavigation(params);
  ASSERT_TRUE(process);
  const size_t browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();

  // Reject creation after the initial eligibility check, not at the entry gate.
  IncognitoModePrefs::SetAvailability(
      profile()->GetPrefs(), policy::IncognitoModeAvailability::kForced);
  auto override_result = process->GetInitialNavigationParamsOverride(params);
  ASSERT_TRUE(override_result);
  EXPECT_EQ(nullptr, override_result->browser());
  EXPECT_EQ(browser_count, GlobalBrowserCollection::GetInstance()->GetSize());
}

INSTANTIATE_TEST_SUITE_P(All,
                         NavigationCapturingWindowCreationBrowserTest,
                         testing::Values(blink::mojom::DisplayMode::kBrowser,
                                         blink::mojom::DisplayMode::kStandalone,
                                         blink::mojom::DisplayMode::kTabbed));

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       NavigateBrowserUserForBrowserTabAppLaunch) {
  // Test that the browser provided in NavigateParams is used when using a
  // browser to open a browser tab app in a tab, instead of the most recently
  // active browser.
  const webapps::AppId& app_id =
      InstallWebAppInNewTabAndClose(browser(), GetLandingPage());
  // Change the web app's user display mode to kBrowser
  base::test::TestFuture<void> future;
  provider().scheduler().SetUserDisplayMode(
      app_id, mojom::UserDisplayMode::kBrowser, future.GetCallback());
  ASSERT_TRUE(future.Wait());
  base::HistogramTester histograms;
  // Create a new browser which will be considered the most recently active one.
  BrowserWindowInterface* new_browser =
      ui_test_utils::OpenNewEmptyWindowAndWaitUntilActivated(profile());
  chrome::NewTab(new_browser, NewTabTypes::kNoUserAction);

  // Do a capturable navigation to the landing page, and ensure that it opens in
  // the browser().
  ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
  NavigateParams params(browser(), GetLandingPage(), ui::PAGE_TRANSITION_LINK);
  params.source_contents =
      new_browser->tab_strip_model()->GetActiveWebContents();
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);
  content::WebContents* new_tab = new_tab_observer.Wait();

  content::WaitForLoadStop(new_tab);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  // Ensure that capturing happened.
  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 1);
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 1);
  EXPECT_THAT(
      GetNavigationCapturingFinalDisplayMetric(histograms),
      testing::ElementsAre(
          NavigationCapturingDisplayModeResult::kAppBrowserTabFinalBrowserTab));

  ASSERT_TRUE(new_tab);

  // Make sure that web contents is a tab in `browser()` and not `new_browser`.
  EXPECT_NE(browser()->tab_strip_model()->GetIndexOfWebContents(new_tab),
            TabStripModel::kNoTab);
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       MiddleClickToOpenBrowserAppFromDifferentWindow) {
  const webapps::AppId& app_id = InstallTestWebApp(
      GetDisplayBrowserUrl(), mojom::UserDisplayMode::kBrowser,
      blink::mojom::ManifestLaunchHandler_ClientMode::kNavigateExisting);

  EXPECT_EQ(apps::test::EnableLinkCapturingByUser(profile(), app_id),
            base::ok());

  // Use LaunchBrowserForWebAppInTab to ensure the app is recognized as running.
  // This opens the app in a tab (since it's forced to kBrowser).
  BrowserWindowInterface* app_browser =
      ::web_app::LaunchBrowserForWebAppInTab(profile(), app_id);
  ASSERT_TRUE(app_browser);

  content::WebContents* new_tab =
      app_browser->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(new_tab);

  content::WaitForLoadStop(new_tab);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  BrowserWindowInterface* new_browser =
      ui_test_utils::OpenNewEmptyWindowAndWaitUntilActivated(profile());
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(new_browser, GURL(url::kAboutBlankURL)));

  base::HistogramTester histograms;

  ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer2;
  NavigateParams params2(new_browser, GetDisplayBrowserUrl(),
                         ui::PAGE_TRANSITION_LINK);
  params2.source_contents =
      new_browser->tab_strip_model()->GetActiveWebContents();
  params2.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  Navigate(&params2);
  content::WebContents* new_tab2 = new_tab_observer2.Wait();
  ASSERT_TRUE(new_tab2);

  content::WaitForLoadStop(new_tab2);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 1);
  histograms.ExpectUniqueSample(
      "Webapp.NavigationCapturing.Result",
      NavigationCapturingInitialResult::kForcedContextAppBrowserTab, 1);
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 0);
  EXPECT_THAT(
      GetNavigationCapturingFinalDisplayMetric(histograms),
      testing::ElementsAre(
          NavigationCapturingDisplayModeResult::kAppBrowserTabFinalBrowserTab));

  int index = new_browser->tab_strip_model()->GetIndexOfWebContents(new_tab2);
  EXPECT_NE(index, TabStripModel::kNoTab);
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       NavigateBrowserUsedForNavigateNewTabbedApp) {
  const GURL start_url = GetAppNoManifestUrl();
  auto app_info = WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
  app_info->scope = start_url.GetWithoutFilename();
  app_info->display_mode = blink::mojom::DisplayMode::kTabbed;
  app_info->user_display_mode = mojom::UserDisplayMode::kStandalone;
  app_info->launch_handler = blink::Manifest::LaunchHandler(
      blink::mojom::ManifestLaunchHandler_ClientMode::kNavigateNew);
  const webapps::AppId app_id =
      test::InstallWebApp(profile(), std::move(app_info));
  ASSERT_EQ(apps::test::EnableLinkCapturingByUser(profile(), app_id),
            base::ok());

  auto [first, second] = GetTwoDistinctBrowsersForSameApp(app_id, start_url);
  ASSERT_TRUE(first);
  ASSERT_TRUE(second);
  ASSERT_NE(first, second);
  ASSERT_TRUE(AppBrowserController::IsForWebApp(first, app_id));
  ASSERT_TRUE(AppBrowserController::IsForWebApp(second, app_id));

  // Target the window that the fallback lookup would not choose.
  BrowserWindowInterface* fallback =
      AppBrowserController::FindForWebApp(*profile(), app_id);
  ASSERT_TRUE(fallback == first || fallback == second);
  BrowserWindowInterface* target = fallback == first ? second : first;
  const size_t window_count = GlobalBrowserCollection::GetInstance()->GetSize();
  const int target_count = target->GetTabStripModel()->count();
  const int fallback_count = fallback->GetTabStripModel()->count();

  base::HistogramTester histograms;
  ui_test_utils::UrlLoadObserver observer(GetFinalPage());
  NavigateParams params(target, GetFinalPage(), ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  // A same-app source would override the launch handler with navigate-new.
  params.source_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(params.source_contents);
  Navigate(&params);
  observer.Wait();

  histograms.ExpectUniqueSample("Webapp.NavigationCapturing.Result",
                                NavigationCapturingInitialResult::kNewAppWindow,
                                1);
  EXPECT_EQ(window_count, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(target_count + 1, target->GetTabStripModel()->count());
  EXPECT_EQ(fallback_count, fallback->GetTabStripModel()->count());
  EXPECT_EQ(observer.web_contents(),
            target->GetTabStripModel()->GetActiveWebContents());
  EXPECT_EQ(GetFinalPage(), observer.web_contents()->GetLastCommittedURL());
}

// Test that the browser provided in NavigateParams is used when finding an app
// window for navigation capturing to happen for navigate-existing, provided the
// `app_id` is the same.
IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       NavigateBrowserUsedForNavigateExistingAppWindow) {
  const webapps::AppId& app_id =
      InstallWebAppInNewTabAndClose(browser(), GetNavigateExistingUrl());

  BrowserWindowInterface* app_browser_1 = nullptr;
  BrowserWindowInterface* app_browser_2 = nullptr;
  std::tie(app_browser_1, app_browser_2) =
      GetTwoDistinctBrowsersForSameApp(app_id, GetNavigateExistingUrl());
  EXPECT_TRUE(WebAppBrowserController::IsForWebApp(app_browser_1, app_id));
  EXPECT_TRUE(WebAppBrowserController::IsForWebApp(app_browser_2, app_id));

  // Do a capturable navigation to the landing page, and ensure that it opens in
  // `app_browser_1`.
  base::HistogramTester histograms;
  ui_test_utils::UrlLoadObserver url_observer(GetNavigateExistingSecondUrl());
  {
    NavigateParams params(app_browser_1, GetNavigateExistingSecondUrl(),
                          ui::PAGE_TRANSITION_LINK);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.source_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    Navigate(&params);
    content::NavigationController::LoadURLParams load_url_params =
        LoadURLParamsFromNavigateParams(&params);
    (void)params.navigated_or_inserted_contents->GetController()
        .LoadURLWithParams(load_url_params);
  }

  url_observer.Wait();
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();
  content::WebContents* contents_navigation_happened_in =
      url_observer.web_contents();

  EXPECT_NE(contents_navigation_happened_in,
            app_browser_2->tab_strip_model()->GetActiveWebContents());
  EXPECT_EQ(contents_navigation_happened_in,
            app_browser_1->tab_strip_model()->GetActiveWebContents());

  // Ensure that capturing happened.
  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 1);

  EXPECT_THAT(
      GetNavigationCapturingFinalDisplayMetric(histograms),
      testing::ElementsAre(
          NavigationCapturingDisplayModeResult::kAppStandaloneFinalStandalone));

  // This is measured twice, once for each launch param obtained.
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 2);
}

// Test that the browser provided in NavigateParams is used when finding an app
// window for navigation capturing to happen for focus-existing, provided the
// `app_id` is the same.
IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       NavigateBrowserUsedForFocusExistingAppWindow) {
  const webapps::AppId& app_id =
      InstallWebAppInNewTabAndClose(browser(), GetFocusExistingUrl());

  // Launch 2 distinct app_browsers for the same app_id. Since `app_browser_2`
  // is created last, ensure that is activated.
  BrowserWindowInterface* app_browser_1 = nullptr;
  BrowserWindowInterface* app_browser_2 = nullptr;
  std::tie(app_browser_1, app_browser_2) =
      GetTwoDistinctBrowsersForSameApp(app_id, GetFocusExistingUrl());
  EXPECT_TRUE(WebAppBrowserController::IsForWebApp(app_browser_1, app_id));
  EXPECT_TRUE(WebAppBrowserController::IsForWebApp(app_browser_2, app_id));

  // Do a capturable navigation to the landing page, and ensure that it opens in
  // `app_browser_1`. Since the web_app has a client_mode of `focus-existing`,
  // `app_browser_1` should be activated with no navigations happening.
  base::HistogramTester histograms;
  {
    NavigateParams params(app_browser_1, GetFocusExistingSecondUrl(),
                          ui::PAGE_TRANSITION_LINK);
    params.source_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
  }

  test::CompletePageLoadForAllWebContents();
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  content::WebContents* contents_to_finish =
      app_browser_1->tab_strip_model()->GetActiveWebContents();

  // `kFocusExistingUrl` should be obtained first when the browser is launched,
  // and `kFocusExistingSecondUrl` is added later when navigation capturing
  // happens.
  EXPECT_THAT(
      apps::test::GetLaunchParamUrlsInContents(contents_to_finish,
                                               "launchParamsTargetUrls"),
      testing::ElementsAre(GetFocusExistingUrl(), GetFocusExistingSecondUrl()));

  // `app_browser_1` should still be at the starting page.
  EXPECT_EQ(GetFocusExistingUrl(), app_browser_1->tab_strip_model()
                                       ->GetActiveWebContents()
                                       ->GetLastCommittedURL());
  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 1);

  EXPECT_THAT(
      GetNavigationCapturingFinalDisplayMetric(histograms),
      testing::ElementsAre(
          NavigationCapturingDisplayModeResult::kAppStandaloneFinalStandalone));

  // This is measured twice, once for each launch param obtained. The first
  // metric is measured when the navigate-existing container enqueues the launch
  // params, while the 2nd metric is measured when the focus-existing container
  // does so.
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 1);
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithoutNavigation, 1);
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       FocusExistingUsesLatestActivatedAppWindow) {
  const webapps::AppId& app_id =
      InstallWebAppInNewTabAndClose(browser(), GetFocusExistingUrl());

  // Launch 2 distinct app_browsers for the same app_id. Since `app_browser_2`
  // is created last, ensure that is activated, and will be used for launching
  // a web app.
  BrowserWindowInterface* app_browser_1 = nullptr;
  BrowserWindowInterface* app_browser_2 = nullptr;
  std::tie(app_browser_1, app_browser_2) =
      GetTwoDistinctBrowsersForSameApp(app_id, GetFocusExistingUrl());
  EXPECT_TRUE(WebAppBrowserController::IsForWebApp(app_browser_1, app_id));
  EXPECT_TRUE(WebAppBrowserController::IsForWebApp(app_browser_2, app_id));

  // Since the web_app has a client_mode of `focus-existing`, `app_browser_2`
  // should be activated with no navigations happening.
  {
    NavigateParams params(browser()->GetProfile(), GetFocusExistingSecondUrl(),
                          ui::PAGE_TRANSITION_LINK);
    params.source_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
  }

  test::CompletePageLoadForAllWebContents();
  apps::test::FlushLaunchQueuesForAllBrowserTabs();

  content::WebContents* contents_to_finish =
      app_browser_2->tab_strip_model()->GetActiveWebContents();

  // `kFocusExistingUrl` should be obtained first when the browser is launched,
  // and `kFocusExistingSecondUrl` is added later when navigation capturing
  // happens.
  EXPECT_THAT(
      apps::test::GetLaunchParamUrlsInContents(contents_to_finish,
                                               "launchParamsTargetUrls"),
      testing::ElementsAre(GetFocusExistingUrl(), GetFocusExistingSecondUrl()));

  // `app_browser_2` should still be at the starting page.
  EXPECT_EQ(GetFocusExistingUrl(), app_browser_2->tab_strip_model()
                                       ->GetActiveWebContents()
                                       ->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       FocusExistingWithBrowserAvoidsOutOfScope) {
  const webapps::AppId& app_id =
      InstallWebAppInNewTabAndClose(browser(), GetFocusExistingUrl());
  GURL out_of_scope =
      embedded_test_server()->GetURL("/web_apps/simple2/index.html");

  // Open the browser and navigate to out-of-scope url.
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(app_browser, out_of_scope));
  content::WaitForLoadStop(
      app_browser->tab_strip_model()->GetActiveWebContents());

  // Populate the browser for a focus-existing navigation, which should reject
  // it because the current web contents is not in-scope of the app. And thus
  // create a new window.
  base::HistogramTester histograms;
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  {
    NavigateParams params(app_browser, GetFocusExistingUrl(),
                          ui::PAGE_TRANSITION_LINK);
    params.source_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
  }
  BrowserWindowInterface* new_app_browser = browser_created_observer.Wait();

  test::CompletePageLoadForAllWebContents();
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  EXPECT_EQ(out_of_scope, app_browser->tab_strip_model()
                              ->GetActiveWebContents()
                              ->GetLastCommittedURL());
  EXPECT_EQ(GetFocusExistingUrl(), new_app_browser->tab_strip_model()
                                       ->GetActiveWebContents()
                                       ->GetLastCommittedURL());

  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 1);
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 1);
  EXPECT_THAT(
      GetNavigationCapturingFinalDisplayMetric(histograms),
      testing::ElementsAre(
          NavigationCapturingDisplayModeResult::kAppStandaloneFinalStandalone));
}

// Regression test for b/534356407: an app window showing an in-scope document
// that committed an opaque origin (here via `Content-Security-Policy: sandbox`)
// is cross-origin to the app, so it must not be chosen for focus-existing. The
// captured navigation must not be cancelled and dispatched into it (which would
// leak the URL and swallow the navigation); a new app window should open at the
// target URL instead.
IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       FocusExistingSkipsOpaqueOriginAppWindow) {
  const webapps::AppId& app_id =
      InstallWebAppInNewTabAndClose(browser(), GetFocusExistingUrl());
  const GURL sandboxed_url = embedded_test_server()->GetURL(
      "/web_apps/simple_focus_existing/sandboxed.html");

  // Put the only app window on the sandboxed, in-scope page.
  BrowserWindowInterface* sandboxed_app_browser = LaunchWebAppBrowser(app_id);
  content::WebContents* sandboxed_contents =
      sandboxed_app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(sandboxed_app_browser, sandboxed_url));
  ASSERT_TRUE(content::WaitForLoadStop(sandboxed_contents));
  ASSERT_TRUE(sandboxed_contents->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .opaque());
  // The page really did install a launch consumer, so the empty-launch-params
  // check below is meaningful.
  ASSERT_EQ(true,
            content::EvalJs(sandboxed_contents, "launchConsumerInstalled"));

  // Capture a link click from a browser tab into the app.
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  {
    NavigateParams params(browser()->GetProfile(), GetFocusExistingSecondUrl(),
                          ui::PAGE_TRANSITION_LINK);
    params.source_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
  }
  BrowserWindowInterface* new_app_browser = browser_created_observer.Wait();

  test::CompletePageLoadForAllWebContents();
  apps::test::FlushLaunchQueuesForAllBrowserTabs();

  ASSERT_NE(new_app_browser, sandboxed_app_browser);
  EXPECT_TRUE(WebAppBrowserController::IsForWebApp(new_app_browser, app_id));

  // The navigation happened, in a new app window, and that window got the
  // launch.
  content::WebContents* new_contents =
      new_app_browser->GetTabStripModel()->GetActiveWebContents();
  EXPECT_EQ(GetFocusExistingSecondUrl(), new_contents->GetLastCommittedURL());
  EXPECT_THAT(apps::test::GetLaunchParamUrlsInContents(
                  new_contents, "launchParamsTargetUrls"),
              testing::ElementsAre(GetFocusExistingSecondUrl()));

  // The sandboxed window was left alone and received nothing.
  EXPECT_EQ(sandboxed_url, sandboxed_contents->GetLastCommittedURL());
  EXPECT_THAT(apps::test::GetLaunchParamUrlsInContents(
                  sandboxed_contents, "launchParamsTargetUrls"),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       NavigateExistingIgnoresNonHtml) {
  const webapps::AppId app_id =
      InstallWebAppInNewTabAndClose(browser(), GetFocusExistingUrl());

  GURL image_url = embedded_test_server()->GetURL(
      "/web_apps/simple_focus_existing/basic-48.png");

  // Open the browser and navigate to an in-scope image (non-html item);
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(app_browser, image_url));
  content::WaitForLoadStop(
      app_browser->tab_strip_model()->GetActiveWebContents());

  // Do a capturable navigation to the landing page, and ensure that it opens in
  // a new browser;
  base::HistogramTester histograms;
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  {
    NavigateParams params(browser(), GetFocusExistingUrl(),
                          ui::PAGE_TRANSITION_LINK);
    params.source_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
  }
  BrowserWindowInterface* new_app_browser = browser_created_observer.Wait();
  test::CompletePageLoadForAllWebContents();
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  EXPECT_EQ(image_url, app_browser->tab_strip_model()
                           ->GetActiveWebContents()
                           ->GetLastCommittedURL());
  EXPECT_EQ(GetFocusExistingUrl(), new_app_browser->tab_strip_model()
                                       ->GetActiveWebContents()
                                       ->GetLastCommittedURL());

  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 1);
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 1);
  EXPECT_THAT(
      GetNavigationCapturingFinalDisplayMetric(histograms),
      testing::ElementsAre(
          NavigationCapturingDisplayModeResult::kAppStandaloneFinalStandalone));
}

// This test is flaky on the Mac 13 bot.
// TODO(crbug.com/447403523): Enable the test on Mac bots.
#if BUILDFLAG(IS_MAC)
#define MAYBE_NavigateBrowserUsedForNavigateExistingToBrowserTab \
  DISABLED_NavigateBrowserUsedForNavigateExistingToBrowserTab
#else
#define MAYBE_NavigateBrowserUsedForNavigateExistingToBrowserTab \
  NavigateBrowserUsedForNavigateExistingToBrowserTab
#endif
IN_PROC_BROWSER_TEST_F(
    NavigationCapturingBrowserNavigatorBrowserTest,
    MAYBE_NavigateBrowserUsedForNavigateExistingToBrowserTab) {
  // Test that the browser provided in NavigateParams is used when using a
  // browser to open a browser tab, instead of the most recently active browser.
  InstallTestWebApp(
      GetAppNoManifestUrl(), mojom::UserDisplayMode::kBrowser,
      blink::mojom::ManifestLaunchHandler_ClientMode::kNavigateExisting);

  // Navigate to GetAppUrl() in browser() so that a browser tab for the app_id
  // exists.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetAppNoManifestUrl()));
  content::WaitForLoadStop(
      browser()->tab_strip_model()->GetActiveWebContents());
  const content::WebContents* contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  int tab_index = browser()->tab_strip_model()->GetIndexOfWebContents(contents);
  int tab_count_for_browser = browser()->tab_strip_model()->count();

  // Create a new browser which will be considered the most recently active
  // one.
  BrowserWindowInterface* new_browser =
      ui_test_utils::OpenNewEmptyWindowAndWaitUntilActivated(profile());
  chrome::NewTab(new_browser, NewTabTypes::kNoUserAction);

  // Do a capturable navigation to the landing page, and ensure that it
  // opens in the browser().
  base::HistogramTester histograms;
  ui_test_utils::UrlLoadObserver url_observer(GetFinalPage());
  {
    NavigateParams params(browser(), GetFinalPage(), ui::PAGE_TRANSITION_LINK);
    params.source_contents =
        new_browser->tab_strip_model()->GetActiveWebContents();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
    content::NavigationController::LoadURLParams load_url_params =
        LoadURLParamsFromNavigateParams(&params);
    (void)params.navigated_or_inserted_contents->GetController()
        .LoadURLWithParams(load_url_params);
  }

  test::CompletePageLoadForAllWebContents();
  url_observer.Wait();
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  content::WebContents* contents_navigation_happened_in =
      url_observer.web_contents();

  // Ensure that capturing happened.
  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 1);
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 1);
  EXPECT_THAT(
      GetNavigationCapturingFinalDisplayMetric(histograms),
      testing::ElementsAre(
          NavigationCapturingDisplayModeResult::kAppBrowserTabFinalBrowserTab));

  EXPECT_NE(contents_navigation_happened_in,
            new_browser->tab_strip_model()->GetActiveWebContents());
  EXPECT_EQ(contents_navigation_happened_in,
            browser()->tab_strip_model()->GetActiveWebContents());
  EXPECT_EQ(tab_index, browser()->tab_strip_model()->GetIndexOfWebContents(
                           contents_navigation_happened_in));
  EXPECT_EQ(tab_count_for_browser, browser()->tab_strip_model()->count());
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       NavigateBrowserUsedForFocusExistingToBrowserTab) {
  // Test that the browser provided in NavigateParams is used when using a
  // browser to open a browser tab, instead of the most recently active browser.
  InstallTestWebApp(
      GetAppNoManifestUrl(), mojom::UserDisplayMode::kBrowser,
      blink::mojom::ManifestLaunchHandler_ClientMode::kFocusExisting);

  // Navigate to GetAppUrl() in browser() so that a browser tab for the
  // app_id exists.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetAppNoManifestUrl()));
  content::WaitForLoadStop(
      browser()->tab_strip_model()->GetActiveWebContents());
  int tab_count_for_browser = browser()->tab_strip_model()->count();

  // Create a new browser which will be considered the most recently active
  // one.
  BrowserWindowInterface* new_browser =
      ui_test_utils::OpenNewEmptyWindowAndWaitUntilActivated(profile());
  chrome::NewTab(new_browser, NewTabTypes::kNoUserAction);

  // Do a capturable navigation to the landing page, and ensure that it opens in
  // browser(). Since the web_app has a client_mode of `focus-existing`,
  // browser() should be activated with no navigations happening.
  base::HistogramTester histograms;
  {
    NavigateParams params(browser(), GetFinalPage(), ui::PAGE_TRANSITION_LINK);
    params.source_contents =
        new_browser->tab_strip_model()->GetActiveWebContents();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
  }

  test::CompletePageLoadForAllWebContents();
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  // Ensure that capturing happened.
  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 1);

  // With the absence of a consumer set on the site, launch params will not be
  // enqueued, and hence this metric will not be measured.
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 0);

  EXPECT_THAT(
      GetNavigationCapturingFinalDisplayMetric(histograms),
      testing::ElementsAre(
          NavigationCapturingDisplayModeResult::kAppBrowserTabFinalBrowserTab));

  // browser() should still be at the GetAppUrl() page.
  EXPECT_EQ(GetAppNoManifestUrl(), browser()
                                       ->tab_strip_model()
                                       ->GetActiveWebContents()
                                       ->GetLastCommittedURL());
  EXPECT_EQ(tab_count_for_browser, browser()->tab_strip_model()->count());
}

IN_PROC_BROWSER_TEST_F(
    NavigationCapturingBrowserNavigatorBrowserTest,
    NavigateBrowserUsedForNavigateExistingToAppBrowserTabStandalone) {
  // Test that the app browser provided in NavigateParams is used even if a
  // separate browser is populated with a matching tab.
  const webapps::AppId& app_id =
      InstallWebAppInNewTabAndClose(browser(), GetNavigateExistingUrl());

  // Launch app in an app browser that will be passed in as the browser for
  // NavigateParams.
  BrowserWindowInterface* app_browser_to_use = LaunchWebAppBrowser(app_id);

  // Change the web app's user display mode to kBrowser
  base::test::TestFuture<void> future;
  provider().scheduler().SetUserDisplayMode(
      app_id, mojom::UserDisplayMode::kBrowser, future.GetCallback());
  ASSERT_TRUE(future.Wait());

  // Navigate to GetNavigateExistingUrl in browser() so that a browser tab for
  // the app_id exists.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GetNavigateExistingUrl()));
  content::WebContents* blank_new_tab = chrome::AddAndReturnTabAt(
      browser(), GURL(url::kAboutBlankURL), /*index=*/0, /*foreground=*/true);
  content::WaitForLoadStop(
      browser()->tab_strip_model()->GetActiveWebContents());

  // Do a capturable navigation to the landing page, and ensure that it
  // opens in the app_browser_to_use instead of browser().
  base::HistogramTester histograms;
  ui_test_utils::UrlLoadObserver url_observer(GetNavigateExistingSecondUrl());
  {
    NavigateParams params(app_browser_to_use, GetNavigateExistingSecondUrl(),
                          ui::PAGE_TRANSITION_LINK);
    params.source_contents = blank_new_tab;
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
    content::NavigationController::LoadURLParams load_url_params =
        LoadURLParamsFromNavigateParams(&params);
    (void)params.navigated_or_inserted_contents->GetController()
        .LoadURLWithParams(load_url_params);
  }

  test::CompletePageLoadForAllWebContents();
  url_observer.Wait();
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  content::WebContents* contents_navigation_happened_in =
      url_observer.web_contents();
  EXPECT_NE(contents_navigation_happened_in, blank_new_tab);

  // Ensure that capturing happened.
  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 1);
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 1);

  EXPECT_THAT(
      GetNavigationCapturingFinalDisplayMetric(histograms),
      testing::ElementsAre(
          NavigationCapturingDisplayModeResult::kAppBrowserTabFinalStandalone));

  EXPECT_EQ(contents_navigation_happened_in,
            app_browser_to_use->tab_strip_model()->GetActiveWebContents());
  EXPECT_EQ(0, app_browser_to_use->tab_strip_model()->GetIndexOfWebContents(
                   contents_navigation_happened_in));
  EXPECT_EQ(TabStripModel::kNoTab,
            browser()->tab_strip_model()->GetIndexOfWebContents(
                contents_navigation_happened_in));
}

IN_PROC_BROWSER_TEST_F(
    NavigationCapturingBrowserNavigatorBrowserTest,
    NavigateBrowserUsedForFocusExistingToAppBrowserTabStandalone) {
  // Test that the app browser provided in NavigateParams is used even if a
  // separate browser is populated with a matching tab.
  const webapps::AppId& app_id =
      InstallWebAppInNewTabAndClose(browser(), GetFocusExistingUrl());

  // Launch app in an app browser that will be passed in as the browser for
  // NavigateParams.
  BrowserWindowInterface* app_browser_to_use = LaunchWebAppBrowser(app_id);

  // Change the web app's user display mode to kBrowser
  base::test::TestFuture<void> future;
  provider().scheduler().SetUserDisplayMode(
      app_id, mojom::UserDisplayMode::kBrowser, future.GetCallback());
  ASSERT_TRUE(future.Wait());

  // Navigate to GetFocusExistingUrl() in browser() so that a browser tab for
  // the app_id exists.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetFocusExistingUrl()));
  content::WaitForLoadStop(
      browser()->tab_strip_model()->GetActiveWebContents());

  // Do a capturable navigation to the landing page, and ensure that it opens in
  // browser(). Since the web_app has a client_mode of `focus-existing`,
  // browser() should be activated with no navigations happening.
  base::HistogramTester histograms;
  {
    NavigateParams params(app_browser_to_use, GetFocusExistingSecondUrl(),
                          ui::PAGE_TRANSITION_LINK);
    params.source_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
  }

  test::CompletePageLoadForAllWebContents();
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  // Ensure that capturing happened.
  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 1);
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 1);
  EXPECT_THAT(
      GetNavigationCapturingFinalDisplayMetric(histograms),
      testing::ElementsAre(
          NavigationCapturingDisplayModeResult::kAppBrowserTabFinalBrowserTab));

  EXPECT_EQ(GetFocusExistingUrl(), app_browser_to_use->tab_strip_model()
                                       ->GetActiveWebContents()
                                       ->GetLastCommittedURL());
}

// Regression test for crbug.com/529425540. A same-document navigation in a
// subframe that matches the navigation capturing target URL must not receive
// the forwarded launch data, since that data CHECKs IsInPrimaryMainFrame(). A
// subsequent primary main frame navigation to the same URL should still receive
// the launch data.
IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       SameDocumentSubframeNavigationDoesNotAttachLaunchData) {
  const GURL app_url = GetAppNoManifestUrl();
  InstallTestWebApp(app_url, mojom::UserDisplayMode::kStandalone);

  content::WebContents* contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetLandingPage()));
  ASSERT_TRUE(content::ExecJs(
      contents,
      content::JsReplace("new Promise(resolve => {"
                         "  const f = document.createElement('iframe');"
                         "  f.id = 'child';"
                         "  f.src = $1;"
                         "  f.onload = () => resolve(true);"
                         "  document.body.appendChild(f);"
                         "});",
                         app_url)));
  content::RenderFrameHost* subframe =
      content::ChildFrameAt(contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_EQ(subframe->GetLastCommittedURL(), app_url);

  // Drive the navigation capturing pipeline directly, using the same entry
  // points as `browser_navigator.cc`, and stop right after the forwarder is
  // installed on `contents`. This is deliberate: it lets the subframe
  // navigation below start first, deterministically. Going through a real
  // navigation (e.g. window.open) would also start a primary main frame
  // navigation to `app_url`, which would race the subframe navigation and make
  // this repro flaky - it could pass even without the fix.
  NavigateParams params(browser(), app_url, ui::PAGE_TRANSITION_LINK);
  params.initiating_profile = profile();
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.source_contents = contents;
  std::unique_ptr<NavigationCapturingProcess> process =
      NavigationCapturingProcess::MaybeHandleAppNavigation(params);
  ASSERT_TRUE(process);
  std::optional<NavigationCapturingOverride> override_result =
      process->GetInitialNavigationParamsOverride(params);
  ASSERT_TRUE(override_result.has_value());

  NavigationCapturingProcess::AfterWebContentsCreation(
      std::move(process), *contents, /*navigation_handle=*/nullptr);

  // The same-document subframe navigation matches `target_url_` but must be
  // ignored: attaching the launch data to it would trip the CHECK. Without the
  // fix, this crashes the browser process.
  ASSERT_TRUE(
      content::ExecJs(subframe, "history.pushState({}, '', location.href);"));

  EXPECT_TRUE(contents->GetPrimaryMainFrame()->IsRenderFrameLive());
  EXPECT_EQ(contents->GetLastCommittedURL(), GetLandingPage());

  // The forwarder is still installed, so a subsequent primary main frame
  // navigation to the target URL should receive the forwarded launch data.
  content::TestNavigationManager main_frame_nav(contents, app_url);
  ASSERT_TRUE(
      content::ExecJs(contents->GetPrimaryMainFrame(),
                      content::JsReplace("location.href = $1;", app_url),
                      content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(main_frame_nav.WaitForRequestStart());
  content::NavigationHandle* main_frame_handle =
      main_frame_nav.GetNavigationHandle();
  ASSERT_TRUE(main_frame_handle);
  ASSERT_TRUE(main_frame_handle->IsInPrimaryMainFrame());
  EXPECT_TRUE(WebAppLaunchNavigationHandleUserData::GetForNavigationHandle(
      *main_frame_handle));
  ASSERT_TRUE(main_frame_nav.WaitForNavigationFinished());
}

using LaunchQueueLatencyMetricBrowserTest =
    NavigationCapturingBrowserNavigatorBrowserTest;

IN_PROC_BROWSER_TEST_F(LaunchQueueLatencyMetricBrowserTest,
                       ReloadsDoNotMeasure) {
  base::HistogramTester histograms;
  // Test that the browser provided in NavigateParams is used when using a
  // browser to open a browser tab app in a tab, instead of the most recently
  // active browser.
  const webapps::AppId app_id =
      InstallWebAppInNewTabAndClose(browser(), GetLandingPage());
  base::test::TestFuture<void> future;
  provider().scheduler().SetUserDisplayMode(
      app_id, mojom::UserDisplayMode::kBrowser, future.GetCallback());
  ASSERT_TRUE(future.Wait());

  // Create a new browser which will be considered the most recently active one.
  BrowserWindowInterface* new_browser =
      ui_test_utils::OpenNewEmptyWindowAndWaitUntilActivated(profile());
  chrome::NewTab(new_browser, NewTabTypes::kNoUserAction);

  // Do a capturable navigation to the landing page, and ensure that it opens in
  // the browser().
  ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
  {
    NavigateParams params(browser(), GetLandingPage(),
                          ui::PAGE_TRANSITION_LINK);
    params.source_contents =
        new_browser->tab_strip_model()->GetActiveWebContents();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
  }

  // Measure the first set of launch params that are enqueued.
  content::WebContents* new_tab = new_tab_observer.Wait();
  content::WaitForLoadStop(new_tab);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 1);
  EXPECT_THAT(apps::test::GetLaunchParamUrlsInContents(
                  new_tab, "launchParamsTargetUrls"),
              testing::ElementsAre(GetLandingPage()));

  // Reloading the tab should not measure the latency of launch params being
  // enqueued again, and the launch params are not sent again.
  chrome::Reload(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
  content::WaitForLoadStop(new_tab);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 1);
  EXPECT_THAT(apps::test::GetLaunchParamUrlsInContents(
                  new_tab, "launchParamsTargetUrls"),
              testing::IsEmpty());
}

using LaunchContainerMetricMeasurementTest =
    NavigationCapturingBrowserNavigatorBrowserTest;

IN_PROC_BROWSER_TEST_F(LaunchContainerMetricMeasurementTest,
                       NavigateExistingStandaloneToTab) {
  // Load 'kNavigateExistingUrl` and `kFocusExistingUrl` in new tabs.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GetNavigateExistingUrl()));
  content::WebContents* target_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetFocusExistingUrl()));

  // Install both apps.
  InstallWebAppInNewTabAndClose(browser(), GetFocusExistingUrl());
  InstallWebAppInNewTabAndClose(browser(), GetNavigateExistingUrl());

  // Trigger a navigation to `kNavigateExistingUrl`. This should end up in the
  // browser tab.
  base::HistogramTester histograms;
  {
    NavigateParams params(profile(), GetNavigateExistingUrl(),
                          ui::PAGE_TRANSITION_LINK);
    params.source_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    Navigate(&params);
    content::NavigationController::LoadURLParams load_url_params =
        LoadURLParamsFromNavigateParams(&params);
    (void)params.navigated_or_inserted_contents->GetController()
        .LoadURLWithParams(load_url_params);
  }

  content::WaitForLoadStop(target_contents);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  // Verify that navigation did indeed end up in the browser tab via navigation
  // capturing.
  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 1);

  EXPECT_THAT(
      GetNavigationCapturingFinalDisplayMetric(histograms),
      testing::ElementsAre(
          NavigationCapturingDisplayModeResult::kAppStandaloneFinalBrowserTab));
}

class NavigationCapturingWithRedirectionBrowserNavigatorTest
    : public NavigationCapturingBrowserNavigatorBrowserTest {
 public:
  void SetUpOnMainThread() override {
    // Set up redirection before calling the `SetUpOnMainThread` on the parent
    // class, as that will start the server.
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &NavigationCapturingWithRedirectionBrowserNavigatorTest::
            HandleRedirection,
        base::Unretained(this)));
    NavigationCapturingBrowserNavigatorBrowserTest::SetUpOnMainThread();
  }

  GURL GetRedirectFromPage() const {
    return embedded_test_server()->GetURL(kRedirectFromPage);
  }

  std::unique_ptr<net::test_server::HttpResponse> HandleRedirection(
      const net::test_server::HttpRequest& request) {
    if (request.GetURL() != GetRedirectFromPage()) {
      return nullptr;
    }
    GURL redirect_to = GetLandingPage();
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_TEMPORARY_REDIRECT);
    response->set_content_type("text/html");
    response->AddCustomHeader("Location", redirect_to.spec());
    response->AddCustomHeader("Access-Control-Allow-Origin", "*");
    response->set_content(base::StrCat(
        {"<!doctype html><p>Redirecting to %s", redirect_to.spec().c_str()}));
    return response;
  }
};

IN_PROC_BROWSER_TEST_F(NavigationCapturingWithRedirectionBrowserNavigatorTest,
                       NavigateBrowserUsedForBrowserTabAppLaunch) {
  // Test that the browser provided in NavigateParams is respected after it is
  // initially captured into an app window, only to be determined to need a
  // browser tabbed app after redirection.
  const webapps::AppId& app_id =
      InstallWebAppInNewTabAndClose(browser(), GetLandingPage());
  // Change the web app's user display mode to kBrowser
  base::test::TestFuture<void> future;
  provider().scheduler().SetUserDisplayMode(
      app_id, mojom::UserDisplayMode::kBrowser, future.GetCallback());
  ASSERT_TRUE(future.Wait());
  InstallTestWebApp(GetRedirectFromPage(), mojom::UserDisplayMode::kStandalone);
  // Create a new browser which will be considered the most recently active one.
  BrowserWindowInterface* new_browser =
      ui_test_utils::OpenNewEmptyWindowAndWaitUntilActivated(profile());
  chrome::NewTab(new_browser, NewTabTypes::kNoUserAction);

  // Do a capturable navigation to kRedirectFromPage (which redirects to
  // kLandingPage), and ensure that it opens in the browser().
  ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
  base::HistogramTester histograms;
  NavigateParams params(browser(), GetRedirectFromPage(),
                        ui::PAGE_TRANSITION_LINK);
  params.source_contents =
      new_browser->tab_strip_model()->GetActiveWebContents();
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);
  content::WebContents* new_tab = new_tab_observer.Wait();
  content::WaitForLoadStop(new_tab);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  // Ensure that capturing happened.
  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 1);
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 1);

  // Make sure that web contents is a tab in `browser()` and not `new_browser`.
  EXPECT_NE(browser()->tab_strip_model()->GetIndexOfWebContents(new_tab),
            TabStripModel::kNoTab);

  EXPECT_THAT(
      GetNavigationCapturingFinalDisplayMetric(histograms),
      testing::ElementsAre(
          NavigationCapturingDisplayModeResult::kAppBrowserTabFinalBrowserTab));
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingWithRedirectionBrowserNavigatorTest,
                       NavigateBrowserUsedForBrowserTabLaunch) {
  // Test that the browser provided in NavigateParams is respected after it is
  // initially captured into an app window, only to be determined to need a
  // browser tab after redirection.
  InstallTestWebApp(GetRedirectFromPage(), mojom::UserDisplayMode::kStandalone);
  // Create a new browser which will be considered the most recently active one.
  BrowserWindowInterface* new_browser =
      ui_test_utils::OpenNewEmptyWindowAndWaitUntilActivated(profile());
  chrome::NewTab(new_browser, NewTabTypes::kNoUserAction);

  // Do a capturable navigation to kRedirectFromPage (which redirects to
  // kLandingPage), and ensure that it opens in the browser().
  ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
  base::HistogramTester histograms;
  NavigateParams params(browser(), GetRedirectFromPage(),
                        ui::PAGE_TRANSITION_LINK);
  params.source_contents =
      new_browser->tab_strip_model()->GetActiveWebContents();
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);
  content::WebContents* new_tab = new_tab_observer.Wait();
  content::WaitForLoadStop(new_tab);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  AwaitMetricsAvailableFromRenderer();

  histograms.ExpectUniqueSample(
      "WebApp.LaunchSource", apps::LaunchSource::kFromNavigationCapturing, 0);
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 0);
  EXPECT_THAT(GetNavigationCapturingFinalDisplayMetric(histograms),
              testing::IsEmpty());

  // Make sure that web contents is a tab in `browser()` and not `new_browser`.
  EXPECT_NE(browser()->tab_strip_model()->GetIndexOfWebContents(new_tab),
            TabStripModel::kNoTab);
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingWithRedirectionBrowserNavigatorTest,
                       RedirectReparentWindowClosedOnShow) {
  // Test that if an app window is closed during presentation following a
  // redirect reparenting, the browser gracefully handles the window closure
  // without crashing.
  InstallTestWebApp(GetLandingPage(), mojom::UserDisplayMode::kStandalone);

  base::RunLoop run_loop;
  views::AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
  bool closed_app_widget = false;
  observer.set_shown_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        if (!closed_app_widget) {
          BrowserView* browser_view =
              BrowserView::GetBrowserViewForNativeWindow(
                  widget->GetNativeWindow());
          if (browser_view && browser_view->browser()->GetType() ==
                                  BrowserWindowInterface::Type::TYPE_APP) {
            closed_app_widget = true;
            widget->CloseNow();
            run_loop.Quit();
          }
        }
      }));

  NavigateParams params(browser(), GetRedirectFromPage(),
                        ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);
  run_loop.Run();

  EXPECT_TRUE(closed_app_widget);
  EXPECT_TRUE(browser());
}

class NavigationCapturingControllableRedirectionBrowserNavigatorTest
    : public NavigationCapturingWithRedirectionBrowserNavigatorTest {
 public:
  void SetUpOnMainThread() override {
    controllable_redirect_response_ =
        std::make_unique<net::test_server::ControllableHttpResponse>(
            embedded_test_server(), kControllableRedirectPath);
    NavigationCapturingWithRedirectionBrowserNavigatorTest::SetUpOnMainThread();
  }

  GURL GetControllableRedirectUrl() const {
    return embedded_test_server()->GetURL(kControllableRedirectPath);
  }

 protected:
  static constexpr char kControllableRedirectPath[] =
      "/web_apps/simple2/controllable_redirect.html";
  std::unique_ptr<net::test_server::ControllableHttpResponse>
      controllable_redirect_response_;
};

enum class RejectedRedirectDestination {
  kAppWindow,
  kExistingBrowser,
  kNewBrowser
};

class NavigationCapturingRejectedRedirectBrowserTest
    : public NavigationCapturingControllableRedirectionBrowserNavigatorTest,
      public testing::WithParamInterface<RejectedRedirectDestination> {};

IN_PROC_BROWSER_TEST_P(NavigationCapturingRejectedRedirectBrowserTest,
                       PreservesContentsAndReportsActualOutcome) {
  const bool to_app = GetParam() == RejectedRedirectDestination::kAppWindow;
  InstallTestWebApp(to_app ? GetLandingPage() : GetRedirectFromPage(),
                    mojom::UserDisplayMode::kStandalone);
  ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
  base::HistogramTester histograms;
  NavigateParams params(browser(), GetControllableRedirectUrl(),
                        ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);
  content::WebContents* new_tab = new_tab_observer.Wait();
  ASSERT_TRUE(new_tab);
  BrowserWindowInterface* initial_browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(new_tab);
  ASSERT_TRUE(initial_browser);

  controllable_redirect_response_->WaitForRequest();
  if (GetParam() == RejectedRedirectDestination::kNewBrowser) {
    CloseBrowserSynchronously(browser());
  }
  IncognitoModePrefs::SetAvailability(
      profile()->GetPrefs(), policy::IncognitoModeAvailability::kForced);
  controllable_redirect_response_->Send(
      base::StrCat({"HTTP/1.1 302 Found\r\nLocation: ", GetLandingPage().spec(),
                    "\r\nContent-Type: text/html\r\n\r\n"}));
  controllable_redirect_response_->Done();
  ASSERT_TRUE(content::WaitForLoadStop(new_tab));
  apps::test::FlushLaunchQueuesForAllBrowserTabs();

  const bool reused_browser =
      GetParam() == RejectedRedirectDestination::kExistingBrowser;
  EXPECT_EQ(
      reused_browser ? browser() : initial_browser,
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(new_tab));
  EXPECT_EQ(GetLandingPage(), new_tab->GetLastCommittedURL());
  histograms.ExpectUniqueSample(
      "Webapp.NavigationCapturing.Redirection.FinalResult",
      reused_browser ? NavigationCapturingRedirectionResult::
                           kReparentBrowserTabToBrowserTab
                     : NavigationCapturingRedirectionResult::kNotHandled,
      1);
  histograms.ExpectTotalCount("WebApp.LaunchSource", 0);
  histograms.ExpectTotalCount(kLaunchParamsEnqueueMetricWithNavigation, 0);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    NavigationCapturingRejectedRedirectBrowserTest,
    testing::Values(RejectedRedirectDestination::kAppWindow,
                    RejectedRedirectDestination::kExistingBrowser,
                    RejectedRedirectDestination::kNewBrowser));

IN_PROC_BROWSER_TEST_F(
    NavigationCapturingControllableRedirectionBrowserNavigatorTest,
    RedirectOutOfScopeInitiatingBrowserClosed) {
  // Regression test for https://crbug.com/573285920: if the browser specified
  // in NavigateParams::browser is destroyed while an initially captured
  // navigation is held mid-request before redirecting out-of-scope,
  // HandleRedirect must not dereference a dangling pointer and should fall back
  // to an existing tabbed browser.
  InstallTestWebApp(GetRedirectFromPage(), mojom::UserDisplayMode::kStandalone);

  BrowserWindowInterface* source_browser =
      ui_test_utils::OpenNewEmptyWindowAndWaitUntilActivated(profile());
  chrome::NewTab(source_browser, NewTabTypes::kNoUserAction);
  base::WeakPtr<BrowserWindowInterface> source_browser_weak =
      source_browser->GetWeakPtr();

  ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
  NavigateParams params(source_browser, GetControllableRedirectUrl(),
                        ui::PAGE_TRANSITION_LINK);
  params.source_contents =
      source_browser->GetTabStripModel()->GetActiveWebContents();
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);
  content::WebContents* new_tab = new_tab_observer.Wait();
  ASSERT_TRUE(new_tab);

  controllable_redirect_response_->WaitForRequest();
  CloseBrowserSynchronously(source_browser);
  ASSERT_FALSE(source_browser_weak);

  controllable_redirect_response_->Send(
      base::StrCat({"HTTP/1.1 302 Found\r\nLocation: ", GetLandingPage().spec(),
                    "\r\nContent-Type: text/html\r\n\r\n"}));
  controllable_redirect_response_->Done();

  content::WaitForLoadStop(new_tab);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();

  EXPECT_NE(browser()->GetTabStripModel()->GetIndexOfWebContents(new_tab),
            TabStripModel::kNoTab);
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingWithRedirectionBrowserNavigatorTest,
                       RedirectOutOfScopeFromDocumentPictureInPictureBrowser) {
  // Regression test for https://crbug.com/574907939: when
  // NavigateParams::browser is a Document Picture-in-Picture window, an
  // out-of-scope redirect that reparents back to a tabbed browser must not
  // reparent into the PiP window.
  InstallTestWebApp(GetRedirectFromPage(), mojom::UserDisplayMode::kStandalone);

  BrowserWindowCreateParams pip_params =
      BrowserWindowCreateParams::CreateForPictureInPicture(
          /*app_name=*/"", /*trusted_source=*/true, profile(),
          /*user_gesture=*/true);
  BrowserWindowInterface* pip_browser =
      CreateBrowserWindow(std::move(pip_params));
  ASSERT_TRUE(pip_browser);
  ASSERT_TRUE(DesktopBrowserWindowCapabilities::IsDocumentPictureInPicture(
      pip_browser));
  chrome::AddTabAt(pip_browser, GURL(url::kAboutBlankURL), -1, true);

  ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
  NavigateParams params(pip_browser, GetRedirectFromPage(),
                        ui::PAGE_TRANSITION_LINK);
  params.source_contents =
      pip_browser->GetTabStripModel()->GetActiveWebContents();
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);
  content::WebContents* new_tab = new_tab_observer.Wait();
  ASSERT_TRUE(new_tab);

  content::WaitForLoadStop(new_tab);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();

  EXPECT_NE(browser()->GetTabStripModel()->GetIndexOfWebContents(new_tab),
            TabStripModel::kNoTab);
  EXPECT_EQ(pip_browser->GetTabStripModel()->GetIndexOfWebContents(new_tab),
            TabStripModel::kNoTab);
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingWithRedirectionBrowserNavigatorTest,
                       RedirectOutOfScopeFromPopupBrowser) {
  // Regression test for https://crbug.com/574907939 (popup variant): when
  // NavigateParams::browser is a TYPE_POPUP window, an out-of-scope redirect
  // that reparents back to a tabbed browser must reparent into a TYPE_NORMAL
  // browser rather than the popup window.
  InstallTestWebApp(GetRedirectFromPage(), mojom::UserDisplayMode::kStandalone);

  BrowserWindowCreateParams popup_params(BrowserWindowInterface::TYPE_POPUP,
                                         *profile(),
                                         /*from_user_gesture=*/true);
  BrowserWindowInterface* popup_browser =
      CreateBrowserWindow(std::move(popup_params));
  ASSERT_TRUE(popup_browser);
  ASSERT_EQ(popup_browser->GetType(), BrowserWindowInterface::TYPE_POPUP);
  chrome::AddTabAt(popup_browser, GURL(url::kAboutBlankURL), -1, true);

  ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
  NavigateParams params(popup_browser, GetRedirectFromPage(),
                        ui::PAGE_TRANSITION_LINK);
  params.source_contents =
      popup_browser->GetTabStripModel()->GetActiveWebContents();
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);
  content::WebContents* new_tab = new_tab_observer.Wait();
  ASSERT_TRUE(new_tab);

  content::WaitForLoadStop(new_tab);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();

  EXPECT_NE(browser()->GetTabStripModel()->GetIndexOfWebContents(new_tab),
            TabStripModel::kNoTab);
  EXPECT_EQ(popup_browser->GetTabStripModel()->GetIndexOfWebContents(new_tab),
            TabStripModel::kNoTab);
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       MiddleClickBrowserAppFromDocumentPictureInPicture) {
  // Regression test for https://crbug.com/574907939: middle-clicking a kBrowser
  // web app link when NavigateParams::browser is a Document Picture-in-Picture
  // window must open the background tab in a normal tabbed browser rather than
  // the PiP window.
  const webapps::AppId& app_id = InstallTestWebApp(
      GetDisplayBrowserUrl(), mojom::UserDisplayMode::kBrowser,
      blink::mojom::ManifestLaunchHandler_ClientMode::kNavigateExisting);
  EXPECT_EQ(apps::test::EnableLinkCapturingByUser(profile(), app_id),
            base::ok());

  BrowserWindowCreateParams pip_params =
      BrowserWindowCreateParams::CreateForPictureInPicture(
          /*app_name=*/"", /*trusted_source=*/true, profile(),
          /*user_gesture=*/true);
  BrowserWindowInterface* pip_browser =
      CreateBrowserWindow(std::move(pip_params));
  ASSERT_TRUE(pip_browser);
  ASSERT_TRUE(DesktopBrowserWindowCapabilities::IsDocumentPictureInPicture(
      pip_browser));
  chrome::AddTabAt(pip_browser, GURL(url::kAboutBlankURL), -1, true);

  ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
  NavigateParams params(pip_browser, GetDisplayBrowserUrl(),
                        ui::PAGE_TRANSITION_LINK);
  params.source_contents =
      pip_browser->GetTabStripModel()->GetActiveWebContents();
  params.disposition = ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  Navigate(&params);
  content::WebContents* new_tab = new_tab_observer.Wait();
  ASSERT_TRUE(new_tab);

  content::WaitForLoadStop(new_tab);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();

  EXPECT_NE(browser()->GetTabStripModel()->GetIndexOfWebContents(new_tab),
            TabStripModel::kNoTab);
  EXPECT_EQ(pip_browser->GetTabStripModel()->GetIndexOfWebContents(new_tab),
            TabStripModel::kNoTab);
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       FocusExistingGrantsUserActivation) {
  const webapps::AppId& app_id = InstallTestWebApp(
      GetFocusExistingUrl(), mojom::UserDisplayMode::kStandalone,
      blink::mojom::ManifestLaunchHandler_ClientMode::kFocusExisting);
  EXPECT_EQ(apps::test::EnableLinkCapturingByUser(profile(), app_id),
            base::ok());

  // Launch the app once to have an existing window.
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  content::WebContents* app_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();

  // Register consumer in the app window, returning whether user activation is
  // active.
  const char* setup_script = R"(
    window.activationPromise = new Promise(resolve => {
      window.launchQueue.setConsumer(params => {
        resolve(navigator.userActivation.isActive);
      });
    });
    true;
  )";
  ASSERT_TRUE(content::ExecJs(app_contents, setup_script,
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  // In a normal browser tab, navigate to an in-scope page.
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab, GetLandingPage()));

  // Allow popups.
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::POPUPS,
                                 CONTENT_SETTING_ALLOW);

  // Trigger navigation capturing via window.open WITH user gesture.
  std::string window_open_script = "setTimeout(() => { window.open('" +
                                   GetFocusExistingSecondUrl().spec() +
                                   "', '_blank', 'noopener'); }, 0); true;";
  ASSERT_TRUE(content::ExecJs(tab, window_open_script));

  EXPECT_EQ(true, EvalJs(app_contents, "window.activationPromise",
                         content::EXECUTE_SCRIPT_NO_USER_GESTURE)
                      .ExtractBool());
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       FocusExistingWithoutGestureDoesNotGrantUserActivation) {
  const webapps::AppId& app_id = InstallTestWebApp(
      GetFocusExistingUrl(), mojom::UserDisplayMode::kStandalone,
      blink::mojom::ManifestLaunchHandler_ClientMode::kFocusExisting);
  EXPECT_EQ(apps::test::EnableLinkCapturingByUser(profile(), app_id),
            base::ok());

  // Launch the app once to have an existing window.
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  content::WebContents* app_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();

  // Register consumer in the app window, returning whether user activation is
  // active.
  const char* setup_script = R"(
    window.activationPromise = new Promise(resolve => {
      window.launchQueue.setConsumer(params => {
        resolve(navigator.userActivation.isActive);
      });
    });
    true;
  )";
  ASSERT_TRUE(content::ExecJs(app_contents, setup_script,
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  // In a normal browser tab, navigate to an in-scope page.
  content::WebContents* tab =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::NavigateToURL(tab, GetLandingPage()));

  // Allow popups.
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::POPUPS,
                                 CONTENT_SETTING_ALLOW);

  // Trigger navigation capturing via window.open WITHOUT user gesture.
  std::string window_open_script = "setTimeout(() => { window.open('" +
                                   GetFocusExistingSecondUrl().spec() +
                                   "', '_blank', 'noopener'); }, 0); true;";
  ASSERT_TRUE(content::ExecJs(tab, window_open_script,
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  EXPECT_EQ(false, EvalJs(app_contents, "window.activationPromise",
                          content::EXECUTE_SCRIPT_NO_USER_GESTURE)
                       .ExtractBool());
}

void ClickTargetBlankLinkInSandboxedIframe(
    content::WebContents* host_contents,
    std::string_view sandbox_attribute,
    const GURL& target_url,
    std::string_view rel_attribute = "") {
  constexpr char kInsertIframeJs[] = R"js(
    (() => {
      const existing = document.getElementById('sandbox_iframe');
      if (existing) {
        existing.remove();
      }
      const iframe = document.createElement('iframe');
      iframe.id = 'sandbox_iframe';
      iframe.sandbox = $1;
      iframe.style =
          'position: fixed; top: 0; left: 0; width: 200px; height: 200px;';
      const rel = $3 ? ' rel="' + $3 + '"' : '';
      iframe.srcdoc = '<a href="' + $2 + '" target="_blank"' + rel +
          ' style="position: fixed; inset: 0; display: block;">open</a>';
      return new Promise(resolve => {
        iframe.onload = () => resolve(true);
        document.body.appendChild(iframe);
      });
    })();
  )js";
  ASSERT_EQ(true, content::EvalJs(
                      host_contents,
                      content::JsReplace(kInsertIframeJs, sandbox_attribute,
                                         target_url.spec(), rel_attribute)));
  content::RenderFrameHost* child_frame =
      content::ChildFrameAt(host_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_frame);
  content::WaitForHitTestData(child_frame);
  content::SimulateMouseClickOrTapElementWithId(host_contents,
                                                "sandbox_iframe");
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       SandboxedIframeDoesNotNavigateExistingAppWindow) {
  const webapps::AppId app_id =
      InstallWebAppInNewTabAndClose(browser(), GetNavigateExistingUrl());
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  ASSERT_TRUE(app_browser);
  content::WebContents* app_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(app_contents);
  ASSERT_EQ(GetNavigateExistingUrl(), app_contents->GetLastCommittedURL());

  const GURL host_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), host_url));
  content::WebContents* host_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(host_contents);

  // A link in an iframe with sandbox="allow-popups" (without
  // allow-popups-to-escape-sandbox) must not navigate the open app window and
  // must keep the popup sandboxed.
  ui_test_utils::UrlLoadObserver url_observer(GetNavigateExistingSecondUrl());
  ASSERT_NO_FATAL_FAILURE(ClickTargetBlankLinkInSandboxedIframe(
      host_contents, "allow-popups", GetNavigateExistingSecondUrl()));
  url_observer.Wait();
  content::WebContents* loaded_contents = url_observer.web_contents();
  ASSERT_TRUE(loaded_contents);

  EXPECT_NE(loaded_contents, app_contents);
  EXPECT_EQ(GetNavigateExistingUrl(), app_contents->GetLastCommittedURL());
  EXPECT_NE(
      browser()->GetTabStripModel()->GetIndexOfWebContents(loaded_contents),
      TabStripModel::kNoTab);
  EXPECT_TRUE(loaded_contents->GetPrimaryMainFrame()->IsSandboxed(
      network::mojom::WebSandboxFlags::kOrigin));
  EXPECT_TRUE(loaded_contents->GetPrimaryMainFrame()->IsSandboxed(
      network::mojom::WebSandboxFlags::kScripts));
  EXPECT_TRUE(loaded_contents->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .opaque());
}

// A link in an iframe with sandbox="allow-popups allow-scripts" (without
// allow-popups-to-escape-sandbox) must not navigate the open app window and
// must keep the popup sandboxed with an opaque origin.
IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       ScriptsSandboxDoesNotNavigateExistingAppWindow) {
  const webapps::AppId app_id =
      InstallWebAppInNewTabAndClose(browser(), GetNavigateExistingUrl());
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  ASSERT_TRUE(app_browser);
  content::WebContents* app_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(app_contents);
  ASSERT_EQ(GetNavigateExistingUrl(), app_contents->GetLastCommittedURL());

  const GURL host_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), host_url));
  content::WebContents* host_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(host_contents);

  const GURL target = GURL(GetNavigateExistingSecondUrl().spec() + "?scripts");
  ui_test_utils::UrlLoadObserver url_observer(target);
  ASSERT_NO_FATAL_FAILURE(ClickTargetBlankLinkInSandboxedIframe(
      host_contents, "allow-popups allow-scripts", target));
  url_observer.Wait();
  content::WebContents* loaded_contents = url_observer.web_contents();
  ASSERT_TRUE(loaded_contents);

  EXPECT_NE(loaded_contents, app_contents);
  EXPECT_EQ(GetNavigateExistingUrl(), app_contents->GetLastCommittedURL());
  EXPECT_NE(
      browser()->GetTabStripModel()->GetIndexOfWebContents(loaded_contents),
      TabStripModel::kNoTab);
  EXPECT_TRUE(loaded_contents->GetPrimaryMainFrame()->IsSandboxed(
      network::mojom::WebSandboxFlags::kOrigin));
  EXPECT_TRUE(loaded_contents->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .opaque());
  EXPECT_EQ("null", content::EvalJs(loaded_contents, "self.origin"));
}

// A rel="opener" link inside a sandboxed iframe must also keep the inherited
// sandbox flags and must not navigate the open app window.
IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       SandboxedRelOpenerPopupKeepsSandbox) {
  const webapps::AppId app_id =
      InstallWebAppInNewTabAndClose(browser(), GetNavigateExistingUrl());
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  ASSERT_TRUE(app_browser);
  content::WebContents* app_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(app_contents);
  ASSERT_EQ(GetNavigateExistingUrl(), app_contents->GetLastCommittedURL());

  const GURL host_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), host_url));
  content::WebContents* host_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(host_contents);

  const GURL target = GURL(GetNavigateExistingSecondUrl().spec() + "?opener");
  ui_test_utils::UrlLoadObserver url_observer(target);
  ASSERT_NO_FATAL_FAILURE(ClickTargetBlankLinkInSandboxedIframe(
      host_contents, "allow-popups", target, "opener"));
  url_observer.Wait();
  content::WebContents* loaded_contents = url_observer.web_contents();
  ASSERT_TRUE(loaded_contents);

  EXPECT_NE(loaded_contents, app_contents);
  EXPECT_EQ(GetNavigateExistingUrl(), app_contents->GetLastCommittedURL());
  EXPECT_NE(
      browser()->GetTabStripModel()->GetIndexOfWebContents(loaded_contents),
      TabStripModel::kNoTab);
  EXPECT_TRUE(loaded_contents->GetPrimaryMainFrame()->IsSandboxed(
      network::mojom::WebSandboxFlags::kOrigin));
  EXPECT_TRUE(loaded_contents->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .opaque());
}

// Non-regression: with allow-popups-to-escape-sandbox, navigation capturing
// into the existing app window still works.
IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       EscapeSandboxStillNavigatesExistingAppWindow) {
  const webapps::AppId app_id =
      InstallWebAppInNewTabAndClose(browser(), GetNavigateExistingUrl());
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  ASSERT_TRUE(app_browser);
  content::WebContents* app_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(app_contents);
  ASSERT_EQ(GetNavigateExistingUrl(), app_contents->GetLastCommittedURL());

  const GURL host_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), host_url));
  content::WebContents* host_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(host_contents);

  const GURL target = GURL(GetNavigateExistingSecondUrl().spec() + "?escaped");
  ui_test_utils::UrlLoadObserver url_observer(target);
  ASSERT_NO_FATAL_FAILURE(ClickTargetBlankLinkInSandboxedIframe(
      host_contents, "allow-popups allow-popups-to-escape-sandbox", target));
  url_observer.Wait();
  content::WebContents* loaded_contents = url_observer.web_contents();
  ASSERT_TRUE(loaded_contents);

  EXPECT_EQ(loaded_contents, app_contents);
  EXPECT_EQ(target, app_contents->GetLastCommittedURL());
  EXPECT_FALSE(app_contents->GetPrimaryMainFrame()->IsSandboxed(
      network::mojom::WebSandboxFlags::kAll));
  EXPECT_FALSE(
      app_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque());
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       SandboxedIframeDoesNotFocusExistingAppWindow) {
  const webapps::AppId app_id =
      InstallWebAppInNewTabAndClose(browser(), GetFocusExistingUrl());
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  ASSERT_TRUE(app_browser);
  content::WebContents* app_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(app_contents);
  apps::test::FlushLaunchQueuesForAllBrowserTabs();
  ASSERT_THAT(apps::test::GetLaunchParamUrlsInContents(
                  app_contents, "launchParamsTargetUrls"),
              testing::ElementsAre(GetFocusExistingUrl()));

  const GURL host_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), host_url));
  content::WebContents* host_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(host_contents);

  ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
  ASSERT_NO_FATAL_FAILURE(ClickTargetBlankLinkInSandboxedIframe(
      host_contents, "allow-popups", GetFocusExistingSecondUrl()));
  content::WebContents* popup_contents = new_tab_observer.Wait();
  ASSERT_TRUE(popup_contents);
  ASSERT_TRUE(content::WaitForLoadStop(popup_contents));
  apps::test::FlushLaunchQueuesForAllBrowserTabs();

  // The open app window must not receive launch params from the sandboxed
  // popup, and the popup must commit sandboxed in a normal browser tab.
  EXPECT_THAT(apps::test::GetLaunchParamUrlsInContents(
                  app_contents, "launchParamsTargetUrls"),
              testing::ElementsAre(GetFocusExistingUrl()));
  EXPECT_NE(
      browser()->GetTabStripModel()->GetIndexOfWebContents(popup_contents),
      TabStripModel::kNoTab);
  EXPECT_EQ(GetFocusExistingSecondUrl(), popup_contents->GetLastCommittedURL());
  EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()->IsSandboxed(
      network::mojom::WebSandboxFlags::kOrigin));
  EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()->IsSandboxed(
      network::mojom::WebSandboxFlags::kScripts));
  EXPECT_TRUE(
      popup_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque());
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       SandboxedIframeDoesNotNavigateTabbedAppHomeTab) {
  auto web_app_info =
      WebAppInstallInfo::CreateWithStartUrlForTesting(GetLandingPage());
  web_app_info->scope = GetLandingPage().GetWithoutFilename();
  web_app_info->display_mode = blink::mojom::DisplayMode::kStandalone;
  web_app_info->display_override = {
      DisplayOverride::Create(blink::mojom::DisplayMode::kTabbed)};
  web_app_info->user_display_mode = mojom::UserDisplayMode::kTabbed;
  web_app_info->tab_strip = blink::Manifest::TabStrip();
  web_app_info->tab_strip->home_tab = blink::Manifest::HomeTabParams();
  const webapps::AppId app_id =
      test::InstallWebApp(profile(), std::move(web_app_info));
  ASSERT_EQ(apps::test::EnableLinkCapturingByUser(profile(), app_id),
            base::ok());

  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  ASSERT_TRUE(app_browser);
  content::WebContents* home_tab_contents =
      app_browser->GetTabStripModel()->GetWebContentsAt(0);
  ASSERT_TRUE(home_tab_contents);
  ASSERT_EQ(GetLandingPage(), home_tab_contents->GetLastCommittedURL());

  // 1. From an external browser tab, clicking a target="_blank" link in a
  // sandboxed iframe to a home-tab-scope URL must not navigate the pinned home
  // tab.
  const GURL host_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), host_url));
  content::WebContents* host_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(host_contents);
  const GURL home_url_with_ref = GetLandingPage().Resolve("#external");
  {
    ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
    ASSERT_NO_FATAL_FAILURE(ClickTargetBlankLinkInSandboxedIframe(
        host_contents, "allow-popups", home_url_with_ref));
    content::WebContents* popup_contents = new_tab_observer.Wait();
    ASSERT_TRUE(popup_contents);
    ASSERT_TRUE(content::WaitForLoadStop(popup_contents));

    EXPECT_EQ(GetLandingPage(), home_tab_contents->GetLastCommittedURL());
    EXPECT_NE(
        browser()->GetTabStripModel()->GetIndexOfWebContents(popup_contents),
        TabStripModel::kNoTab);
    EXPECT_EQ(home_url_with_ref, popup_contents->GetLastCommittedURL());
    EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()->IsSandboxed(
        network::mojom::WebSandboxFlags::kOrigin));
    EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()
                    ->GetLastCommittedOrigin()
                    .opaque());
  }

  // 2. From a second tab inside the tabbed app window, a sandboxed popup opens
  // as a new tab in the app window. It must keep its own contents and sandbox
  // flags, and must not activate or navigate the pinned home tab.
  // (a) Targeting the exact current home tab URL must not activate tab 0 and
  // drop the popup in `AdjustNavigateParamsForURL`.
  content::WebContents* second_app_tab = chrome::AddAndReturnTabAt(
      app_browser, GetFinalPage(), /*index=*/-1, /*foreground=*/true);
  ASSERT_TRUE(second_app_tab);
  ASSERT_TRUE(content::WaitForLoadStop(second_app_tab));
  TabStripModel* app_tab_strip = app_browser->GetTabStripModel();
  {
    const int app_tab_count = app_tab_strip->count();
    ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
    ASSERT_NO_FATAL_FAILURE(ClickTargetBlankLinkInSandboxedIframe(
        second_app_tab, "allow-popups", GetLandingPage()));
    content::WebContents* popup_contents = new_tab_observer.Wait();
    ASSERT_TRUE(popup_contents);
    ASSERT_TRUE(content::WaitForLoadStop(popup_contents));

    EXPECT_NE(popup_contents, home_tab_contents);
    EXPECT_EQ(app_tab_count + 1, app_tab_strip->count());
    EXPECT_NE(app_tab_strip->GetIndexOfWebContents(popup_contents),
              TabStripModel::kNoTab);
    EXPECT_NE(home_tab_contents, app_tab_strip->GetActiveWebContents());
    EXPECT_EQ(GetLandingPage(), popup_contents->GetLastCommittedURL());
    EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()->IsSandboxed(
        network::mojom::WebSandboxFlags::kOrigin));
    EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()
                    ->GetLastCommittedOrigin()
                    .opaque());
  }

  // (b) Targeting a different URL in home-tab scope (`#inapp`) must not
  // navigate the pinned home tab through `TabbedWebAppNavigationThrottle`.
  app_tab_strip->ActivateTabAt(
      app_tab_strip->GetIndexOfWebContents(second_app_tab));
  const GURL home_url_in_app_ref = GetLandingPage().Resolve("#inapp");
  {
    const int app_tab_count = app_tab_strip->count();
    ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
    ASSERT_NO_FATAL_FAILURE(ClickTargetBlankLinkInSandboxedIframe(
        second_app_tab, "allow-popups", home_url_in_app_ref));
    content::WebContents* popup_contents = new_tab_observer.Wait();
    ASSERT_TRUE(popup_contents);
    ASSERT_TRUE(content::WaitForLoadStop(popup_contents));

    EXPECT_EQ(GetLandingPage(), home_tab_contents->GetLastCommittedURL());
    EXPECT_EQ(app_tab_count + 1, app_tab_strip->count());
    EXPECT_NE(app_tab_strip->GetIndexOfWebContents(popup_contents),
              TabStripModel::kNoTab);
    EXPECT_EQ(home_url_in_app_ref, popup_contents->GetLastCommittedURL());
    EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()->IsSandboxed(
        network::mojom::WebSandboxFlags::kOrigin));
    EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()
                    ->GetLastCommittedOrigin()
                    .opaque());
  }
}

IN_PROC_BROWSER_TEST_F(NavigationCapturingBrowserNavigatorBrowserTest,
                       CspSandboxedOpenerPopupRespectsEscapeSandbox) {
  const webapps::AppId app_id =
      InstallWebAppInNewTabAndClose(browser(), GetLandingPage());
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  ASSERT_TRUE(app_browser);
  content::WebContents* app_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(app_contents);

  // 1. A CSP-sandboxed in-app document without `allow-popups-to-escape-sandbox`
  // opening an auxiliary window with `opener` must not open an app window.
  const GURL csp_sandboxed_no_escape = embedded_test_server()->GetURL(
      "/set-header?Content-Security-Policy: sandbox allow-scripts "
      "allow-popups");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(app_browser, csp_sandboxed_no_escape));
  {
    ui_test_utils::AllBrowserTabAddedWaiter new_tab_observer;
    ASSERT_TRUE(content::ExecJs(
        app_contents,
        content::JsReplace("window.open($1, '_blank');", GetFinalPage())));
    content::WebContents* popup_contents = new_tab_observer.Wait();
    ASSERT_TRUE(popup_contents);
    ASSERT_TRUE(content::WaitForLoadStop(popup_contents));

    EXPECT_NE(
        browser()->GetTabStripModel()->GetIndexOfWebContents(popup_contents),
        TabStripModel::kNoTab);
    EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()
                    ->GetLastCommittedOrigin()
                    .opaque());
    EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()->IsSandboxed(
        network::mojom::WebSandboxFlags::kOrigin));
  }

  // 2. With `allow-popups-to-escape-sandbox`, even though the popup's initial
  // empty document clones the opener's CSP sandbox, the browsing context itself
  // escapes the sandbox and auxiliary-context app window creation succeeds.
  const GURL csp_sandboxed_with_escape = embedded_test_server()->GetURL(
      "/set-header?Content-Security-Policy: sandbox allow-scripts "
      "allow-popups allow-popups-to-escape-sandbox");
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(app_browser, csp_sandboxed_with_escape));
  {
    ui_test_utils::BrowserCreatedObserver browser_created_observer;
    ASSERT_TRUE(content::ExecJs(
        app_contents,
        content::JsReplace("window.open($1, '_blank');", GetFinalPage())));
    BrowserWindowInterface* aux_app_browser = browser_created_observer.Wait();
    ASSERT_TRUE(aux_app_browser);
    EXPECT_TRUE(WebAppBrowserController::IsForWebApp(aux_app_browser, app_id));
    content::WebContents* aux_contents =
        aux_app_browser->GetTabStripModel()->GetActiveWebContents();
    ASSERT_TRUE(aux_contents);
    ASSERT_TRUE(content::WaitForLoadStop(aux_contents));
    EXPECT_EQ(GetFinalPage(), aux_contents->GetLastCommittedURL());
    EXPECT_FALSE(
        aux_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque());
  }
}

IN_PROC_BROWSER_TEST_F(
    NavigationCapturingWithRedirectionBrowserNavigatorTest,
    SandboxedIframeRedirectDoesNotNavigateExistingAppWindow) {
  // The app uses navigate-existing and has an open window.
  const webapps::AppId app_id =
      InstallWebAppInNewTabAndClose(browser(), GetNavigateExistingUrl());
  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  ASSERT_TRUE(app_browser);
  content::WebContents* app_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(app_contents);
  ASSERT_EQ(GetNavigateExistingUrl(), app_contents->GetLastCommittedURL());

  const GURL host_url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), host_url));
  content::WebContents* host_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(host_contents);

  // Click an out-of-scope target="_blank" link that server-redirects into the
  // app's scope. Without the sandbox checks in navigation capturing, the
  // redirect handling navigates `app_contents` to the final URL and closes the
  // sandboxed popup. With them, the initial check already disables capturing,
  // so the redirect is not handled. The popup must stay a sandboxed browser
  // tab.
  const GURL redirect_url = embedded_test_server()->GetURL(
      "/server-redirect?" + GetNavigateExistingSecondUrl().spec());
  ui_test_utils::UrlLoadObserver url_observer(GetNavigateExistingSecondUrl());
  ASSERT_NO_FATAL_FAILURE(ClickTargetBlankLinkInSandboxedIframe(
      host_contents, "allow-popups", redirect_url));
  url_observer.Wait();
  content::WebContents* loaded_contents = url_observer.web_contents();
  ASSERT_TRUE(loaded_contents);

  EXPECT_NE(loaded_contents, app_contents);
  EXPECT_EQ(GetNavigateExistingUrl(), app_contents->GetLastCommittedURL());
  EXPECT_NE(
      browser()->GetTabStripModel()->GetIndexOfWebContents(loaded_contents),
      TabStripModel::kNoTab);
  EXPECT_TRUE(loaded_contents->GetPrimaryMainFrame()->IsSandboxed(
      network::mojom::WebSandboxFlags::kOrigin));
  EXPECT_TRUE(loaded_contents->GetPrimaryMainFrame()
                  ->GetLastCommittedOrigin()
                  .opaque());
}

}  // namespace
}  // namespace web_app
