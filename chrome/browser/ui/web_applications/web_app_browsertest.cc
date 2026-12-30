// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/web_app.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/banners/app_banner_manager_desktop.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/devtools/protocol/browser_handler.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/themes/custom_theme_supplier.h"
#include "chrome/browser/themes/theme_properties.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_init_state.h"
#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_web_contents_delegate/browser_web_contents_delegate.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/page_info/page_info_dialog.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/ui/web_applications/web_app_dialogs.h"
#include "chrome/browser/ui/web_applications/web_app_launch_utils.h"
#include "chrome/browser/ui/web_applications/web_app_menu_model.h"
#include "chrome/browser/ui/web_applications/web_app_ui_utils.h"
#include "chrome/browser/ui/window_feature_controller/window_feature_controller.h"
#include "chrome/browser/ui/window_metadata/window_metadata_controller.h"
#include "chrome/browser/ui/window_sizer/window_sizer.h"
#include "chrome/browser/web_applications/external_install_options.h"
#include "chrome/browser/web_applications/model/display_override.h"
#include "chrome/browser/web_applications/mojom/user_display_mode.mojom-shared.h"
#include "chrome/browser/web_applications/os_integration/os_integration_manager.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcut.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/test/web_app_page_waiter.h"
#include "chrome/browser/web_applications/test/web_app_test_observers.h"
#include "chrome/browser/web_applications/test/web_app_test_utils.h"
#include "chrome/browser/web_applications/web_app_command_manager.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_filter.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_install_utils.h"
#include "chrome/browser/web_applications/web_app_management_type.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/base/web_feature_histogram_tester.h"
#include "components/services/app_service/public/cpp/app_launch_params.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/tabs/public/tab_interface.h"
#include "components/webapps/browser/features.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/background_color_change_waiter.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/slow_download_http_response.h"
#include "content/public/test/test_utils.h"
#include "net/base/filename_util.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/manifest/display_mode.mojom-shared.h"
#include "third_party/blink/public/mojom/manifest/manifest.mojom.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-shared.h"
#include "third_party/blink/public/mojom/use_counter/metrics/webdx_feature.mojom-shared.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/base_window.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_features.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/system_web_apps/color_helpers.h"
#include "chrome/browser/ash/system_web_apps/test_support/test_system_web_app_installation.h"
#include "chrome/browser/ui/ash/shelf/chrome_shelf_controller.h"
#include "components/metrics/structured/structured_events.h"
#include "components/metrics/structured/test/test_structured_metrics_recorder.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "ui/base/test/scoped_fake_nswindow_fullscreen.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/strings/strcat.h"
#include "base/test/test_reg_util_win.h"
#include "base/win/windows_version.h"
#include "chrome/browser/web_applications/os_integration/web_app_handler_registration_utils_win.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcuts_menu_win.h"
#include "chrome/browser/win/jumplist_updater.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/installer/util/shell_util.h"
#endif

namespace webapps {
enum class InstallResultCode;
}

namespace {

#if BUILDFLAG(IS_CHROMEOS)
namespace cros_events = metrics::structured::events::v2::cr_os_events;
#endif

constexpr const char kExampleURL[] = "http://example.org/";
constexpr const char16_t kExampleURL16[] = u"http://example.org/";
constexpr const char kExampleManifestURL[] = "http://example.org/manifest";

constexpr char kLaunchWebAppDisplayModeHistogram[] = "Launch.WebAppDisplayMode";

constexpr auto kAboutBlankUrls = std::to_array<std::string_view>({
    "about:blank",
    "about:blank?minHeight=360&minWidth=360",
    "about:blank#popup",
    "about:blank?minHeight=360&minWidth=360#popup",
});

#if BUILDFLAG(IS_WIN)
std::vector<std::wstring> GetFileExtensionsForProgId(
    const std::wstring& file_handler_prog_id) {
  const std::wstring prog_id_path =
      base::StrCat({ShellUtil::kRegClasses, L"\\", file_handler_prog_id});

  // Get list of handled file extensions from value FileExtensions at
  // HKEY_CURRENT_USER\Software\Classes\<file_handler_prog_id>.
  base::win::RegKey file_extensions_key(HKEY_CURRENT_USER, prog_id_path.c_str(),
                                        KEY_QUERY_VALUE);
  std::wstring handled_file_extensions;
  EXPECT_EQ(file_extensions_key.ReadValue(L"FileExtensions",
                                          &handled_file_extensions),
            ERROR_SUCCESS);
  return base::SplitString(handled_file_extensions, std::wstring(L";"),
                           base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
}

#endif  // BUILDFLAG(IS_WIN)

// Returns whether `window` roughly matches expected `bounds`.
bool CheckForBounds(ui::BaseWindow* window, const gfx::Rect& bounds) {
  const gfx::Rect& actual = window->GetBounds();
  // Tolerances were empirically derived, and should be reduced.
  constexpr int kOffsetTolerance = 5, kSizeTolerance = 50;
  return (bounds.origin() - actual.origin()).Length() < kOffsetTolerance &&
         std::abs(bounds.width() - actual.width()) < kSizeTolerance &&
         std::abs(bounds.height() - actual.height()) < kSizeTolerance;
}

// Waits until `window` roughly matches expected `bounds`, or fails after 1s.
bool WaitForBounds(ui::BaseWindow* window, const gfx::Rect& bounds) {
  ui_test_utils::CheckWaiter(
      base::BindRepeating(CheckForBounds, base::Unretained(window), bounds),
      /*expected=*/true, base::Seconds(1))
      .Wait();
  return CheckForBounds(window, bounds);
}

}  // namespace

namespace web_app {

using ::base::BucketsAre;

class WebAppBrowserTest : public WebAppBrowserTestBase {
 public:
  WebAppBrowserTest() = default;

  GURL GetSecureAppURL() {
    return embedded_https_test_server().GetURL("app.com", "/ssl/google.html");
  }

  GURL GetURLForPath(const std::string& path) {
    return embedded_https_test_server().GetURL("app.com", path);
  }

  bool HasMinimalUiButtons(DisplayMode install_display_mode,
                           std::optional<DisplayMode> display_override_mode,
                           bool open_as_window,
                           DisplayMode expected_launch_display) {
    static int index = 0;

    base::HistogramTester tester;
    const GURL app_url = embedded_https_test_server().GetURL(
        base::StringPrintf("/web_apps/basic.html?index=%d", index++));
    auto web_app_info =
        WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
    {
      // Remove the query argument and filename for the scope.
      GURL::Replacements replacements;
      replacements.ClearQuery();
      web_app_info->scope =
          app_url.ReplaceComponents(replacements).GetWithoutFilename();
    }
    web_app_info->display_mode = install_display_mode;
    web_app_info->user_display_mode = open_as_window
                                          ? mojom::UserDisplayMode::kStandalone
                                          : mojom::UserDisplayMode::kBrowser;
    if (display_override_mode.has_value()) {
      web_app_info->display_override.push_back(
          DisplayOverride::Create(*display_override_mode));
    }

    webapps::AppId app_id = InstallWebApp(std::move(web_app_info));
    BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
    DCHECK(app_browser->GetType() == BrowserWindowInterface::Type::TYPE_APP);
    DCHECK(web_app::AppBrowserController::From(app_browser));
    tester.ExpectUniqueSample(kLaunchWebAppDisplayModeHistogram,
                              expected_launch_display, 1);

    content::WebContents* const web_contents =
        app_browser->GetTabStripModel()->GetActiveWebContents();
    EXPECT_TRUE(test::WebAppPageWaiter(web_contents)
                    .ExpectUrl(app_url)
                    .ManifestOrLoadedNoManifest()
                    .WaitAndFlushCommands());

    const bool result =
        web_app::AppBrowserController::From(app_browser)->HasMinimalUiButtons();
    EXPECT_EQ(
        result,
        EvalJs(web_contents,
               "window.matchMedia('(display-mode: minimal-ui)').matches"));
    CloseAndWait(app_browser);
    UninstallWebApp(app_id);

    return result;
  }
};

using WebAppLaunchUseCounterBrowserTest = WebAppBrowserTest;

IN_PROC_BROWSER_TEST_F(WebAppLaunchUseCounterBrowserTest,
                       InstallMeasuresCounterOnce) {
  WebFeatureHistogramTester web_feature_histogram_tester;
  GURL test_url =
      embedded_https_test_server().GetURL("/banners/manifest_test_page.html");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  ui_test_utils::BrowserCreatedObserver browser_observer;
  test::InstallPwaForCurrentUrl(browser());
  BrowserWindowInterface* app_browser = browser_observer.Wait();
  test::WaitForLoadCompleteAndMaybeManifestSeen(
      *app_browser->GetTabStripModel()->GetActiveWebContents());
  content::FetchHistogramsFromChildProcesses();

  EXPECT_EQ(1, web_feature_histogram_tester.GetCount(
                   blink::mojom::WebFeature::kInstalledManifestApplied));
}

IN_PROC_BROWSER_TEST_F(WebAppLaunchUseCounterBrowserTest,
                       InstallAndLaunchMeasuresTwice) {
  WebFeatureHistogramTester web_feature_histogram_tester;
  GURL test_url =
      embedded_https_test_server().GetURL("/banners/manifest_test_page.html");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);
  content::WaitForLoadStop(
      app_browser->GetTabStripModel()->GetActiveWebContents());
  content::FetchHistogramsFromChildProcesses();

  // Measured twice, since launching creates a new app browser.
  EXPECT_EQ(2, web_feature_histogram_tester.GetCount(
                   blink::mojom::WebFeature::kInstalledManifestApplied));
}

IN_PROC_BROWSER_TEST_F(WebAppLaunchUseCounterBrowserTest,
                       NonInstallableSiteNoMeasure) {
  WebFeatureHistogramTester web_feature_histogram_tester;
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/no_manifest_test_page.html");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  test::InstallPwaForCurrentUrl(browser());
  content::FetchHistogramsFromChildProcesses();

  EXPECT_EQ(0, web_feature_histogram_tester.GetCount(
                   blink::mojom::WebFeature::kInstalledManifestApplied));
}

IN_PROC_BROWSER_TEST_F(WebAppLaunchUseCounterBrowserTest,
                       MultiNavigationsMeasureMultipleTimes) {
  WebFeatureHistogramTester web_feature_histogram_tester;
  GURL test_url =
      embedded_https_test_server().GetURL("/banners/manifest_test_page.html");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);
  content::WaitForLoadStop(
      app_browser->GetTabStripModel()->GetActiveWebContents());
  content::FetchHistogramsFromChildProcesses();

  EXPECT_EQ(2, web_feature_histogram_tester.GetCount(
                   blink::mojom::WebFeature::kInstalledManifestApplied));

  // Navigate the existing app window to an in scope url.
  ui_test_utils::NavigateToURLBlockUntilNavigationsComplete(
      app_browser, test_url, /*number_of_navigations=*/1);
  content::WaitForLoadStop(
      app_browser->GetTabStripModel()->GetActiveWebContents());
  content::FetchHistogramsFromChildProcesses();

  // Use counter count changes as per navigations.
  EXPECT_EQ(3, web_feature_histogram_tester.GetCount(
                   blink::mojom::WebFeature::kInstalledManifestApplied));
}

IN_PROC_BROWSER_TEST_F(WebAppLaunchUseCounterBrowserTest,
                       OutOfScopeNavigationsNotMeasured) {
  WebFeatureHistogramTester web_feature_histogram_tester;
  GURL test_url =
      embedded_https_test_server().GetURL("/banners/scope_a/page_1.html");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);
  content::WaitForLoadStop(
      app_browser->GetTabStripModel()->GetActiveWebContents());
  content::FetchHistogramsFromChildProcesses();

  EXPECT_EQ(2, web_feature_histogram_tester.GetCount(
                   blink::mojom::WebFeature::kInstalledManifestApplied));

  GURL out_of_scope_url =
      embedded_https_test_server().GetURL("/banners/scope_b/scope_b.html");

  // Navigate the existing app window to an out of scope url.
  ui_test_utils::NavigateToURLBlockUntilNavigationsComplete(
      app_browser, out_of_scope_url, /*number_of_navigations=*/1);
  content::WaitForLoadStop(
      app_browser->GetTabStripModel()->GetActiveWebContents());
  content::FetchHistogramsFromChildProcesses();

  // Use counter does not change for out of scope navigations.
  EXPECT_EQ(2, web_feature_histogram_tester.GetCount(
                   blink::mojom::WebFeature::kInstalledManifestApplied));

  // Navigate the existing app window to an in scope url (the initial install
  // url).
  ui_test_utils::NavigateToURLBlockUntilNavigationsComplete(
      app_browser, test_url, /*number_of_navigations=*/1);
  content::WaitForLoadStop(
      app_browser->tab_strip_model()->GetActiveWebContents());
  content::FetchHistogramsFromChildProcesses();

  // Use counter will increment for an in-scope navigations.
  EXPECT_EQ(3, web_feature_histogram_tester.GetCount(
                   blink::mojom::WebFeature::kInstalledManifestApplied));
}

using WebAppWebDXManifestBrowserTest = WebAppBrowserTest;

IN_PROC_BROWSER_TEST_F(WebAppWebDXManifestBrowserTest, UsageMeasured) {
  base::HistogramTester histogram_tester;
  GURL test_url =
      embedded_https_test_server().GetURL("/banners/manifest_test_page.html");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  test::InstallPwaForCurrentUrl(browser());

  content::FetchHistogramsFromChildProcesses();
  histogram_tester.ExpectBucketCount("Blink.UseCounter.WebDXFeatures",
                                     blink::mojom::WebDXFeature::kManifest, 1);
}

IN_PROC_BROWSER_TEST_F(WebAppWebDXManifestBrowserTest, DefaultNotMeasured) {
  base::HistogramTester histogram_tester;
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/no_manifest_test_page.html");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  test::InstallPwaForCurrentUrl(browser());

  content::FetchHistogramsFromChildProcesses();
  histogram_tester.ExpectBucketCount("Blink.UseCounter.WebDXFeatures",
                                     blink::mojom::WebDXFeature::kManifest, 0);
}

IN_PROC_BROWSER_TEST_F(WebAppWebDXManifestBrowserTest, InvalidNotMeasured) {
  base::HistogramTester histogram_tester;
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/invalid_manifest_test_page.html");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  test::InstallPwaForCurrentUrl(browser());

  content::FetchHistogramsFromChildProcesses();
  histogram_tester.ExpectBucketCount("Blink.UseCounter.WebDXFeatures",
                                     blink::mojom::WebDXFeature::kManifest, 0);
}

// A dedicated test fixture for tabbed display override, which requires a
// command line switch to enable manifest parsing.
class WebAppBrowserTest_Tabbed : public WebAppBrowserTest {
 public:
  WebAppBrowserTest_Tabbed() = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      blink::features::kDesktopPWAsTabStrip};
};

using WebAppBrowserTest_DetailedInstallDialog = WebAppBrowserTest;

#if BUILDFLAG(IS_WIN)
using WebAppBrowserTest_ShortcutMenu = WebAppBrowserTest;
#endif

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ThemeColor) {
  GURL start_url =
      embedded_https_test_server().GetURL("/web_apps/no_manifest.html");
  {
    const SkColor theme_color = SkColorSetA(SK_ColorBLUE, 0xF0);
    blink::Manifest manifest =
        blink::Manifest::Builder(
            start_url, GenerateManifestIdFromStartUrlOnly(start_url).value(),
            start_url.GetWithoutFilename())
            .SetManifestUrl(GURL(kExampleManifestURL))
            .SetThemeColor(theme_color)
            .BuildChecked();
    std::unique_ptr<WebAppInstallInfo> web_app_info =
        test::GetInstallInfoForCurrentManifest(
            browser()->GetTabStripModel()->GetActiveWebContents()->GetWeakPtr(),
            manifest);

    webapps::AppId app_id = InstallWebApp(std::move(web_app_info));
    BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);

    EXPECT_EQ(
        GetAppIdFromApplicationName(
            BrowserInitState::From(app_browser)->create_params().app_name),
        app_id);
    EXPECT_EQ(
        SkColorSetA(theme_color, SK_AlphaOPAQUE),
        web_app::AppBrowserController::From(app_browser)->GetThemeColor());
    test::UninstallWebApp(profile(), app_id);
  }
  {
    auto web_app_info =
        WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    web_app_info->theme_color = std::optional<SkColor>();
    webapps::AppId app_id = InstallWebApp(std::move(web_app_info));
    BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);

    EXPECT_EQ(
        GetAppIdFromApplicationName(
            BrowserInitState::From(app_browser)->create_params().app_name),
        app_id);
    EXPECT_EQ(
        std::nullopt,
        web_app::AppBrowserController::From(app_browser)->GetThemeColor());
  }
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, BackgroundColor) {
  const GURL start_url(kExampleURL);
  blink::Manifest manifest =
      blink::Manifest::Builder(
          start_url, GenerateManifestIdFromStartUrlOnly(start_url).value(),
          start_url)
          .SetManifestUrl(GURL(kExampleManifestURL))
          .SetBackgroundColor(SkColorSetA(SK_ColorBLUE, 0xF0))
          .BuildChecked();
  std::unique_ptr<WebAppInstallInfo> web_app_info =
      test::GetInstallInfoForCurrentManifest(
          browser()->GetTabStripModel()->GetActiveWebContents()->GetWeakPtr(),
          manifest);
  webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  auto* provider = WebAppProvider::GetForTest(profile());
  EXPECT_EQ(provider->registrar_unsafe().GetAppBackgroundColor(app_id),
            SK_ColorBLUE);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ShortcutBackgroundColor) {
  const GURL app_url =
      embedded_https_test_server().GetURL("/banners/background-color.html");
  const webapps::AppId app_id = InstallWebAppFromPage(browser(), app_url);
  auto* provider = WebAppProvider::GetForTest(profile());

  EXPECT_EQ(provider->registrar_unsafe().GetAppBackgroundColor(app_id),
            SK_ColorBLUE);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ManifestWithColor) {
  const GURL app_url =
      embedded_https_test_server().GetURL("/banners/no-sw-with-colors.html");
  const webapps::AppId app_id = InstallWebAppFromPage(browser(), app_url);
  auto* provider = WebAppProvider::GetForTest(profile());

  EXPECT_EQ(provider->registrar_unsafe().GetAppBackgroundColor(app_id),
            SK_ColorYELLOW);
  EXPECT_EQ(provider->registrar_unsafe().GetAppThemeColor(app_id),
            SK_ColorGREEN);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, BackgroundColorChange) {
  const GURL app_url = GetSecureAppURL();
  auto web_app_info = WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
  web_app_info->scope = app_url.GetWithoutFilename();
  web_app_info->theme_color = SK_ColorWHITE;
  web_app_info->dark_mode_theme_color = SK_ColorBLACK;
  web_app_info->background_color = SK_ColorWHITE;
  web_app_info->dark_mode_background_color = SK_ColorBLACK;

  const webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);
  content::WebContents* const web_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();

  // Wait for original background color to load. LaunchWebAppBrowser() calls
  // WaitForLoadStop() internally, which may process the initial
  // OnBackgroundColorChanged notification before we can create a waiter. Using
  // the expected-color overload handles this: if the color already matches, the
  // waiter returns immediately.
  {
    content::BackgroundColorChangeWaiter waiter(web_contents, SK_ColorWHITE);
    waiter.Wait();
    EXPECT_EQ(web_app::AppBrowserController::From(app_browser)
                  ->GetBackgroundColor()
                  .value(),
              SK_ColorWHITE);
  }
  content::AwaitDocumentOnLoadCompleted(web_contents);

  // Changing background color should update the active tab color.
  {
    content::BackgroundColorChangeWaiter waiter(web_contents, SK_ColorCYAN);
    EXPECT_TRUE(content::ExecJs(
        web_contents, "document.body.style.backgroundColor = 'cyan';"));
    waiter.Wait();
    EXPECT_EQ(web_app::AppBrowserController::From(app_browser)
                  ->GetBackgroundColor()
                  .value(),
              SK_ColorCYAN);
    SkColor active_tab_color;
    web_app::AppBrowserController::From(app_browser)
        ->GetThemeSupplier()
        ->GetColor(ThemeProperties::COLOR_TAB_BACKGROUND_ACTIVE_FRAME_ACTIVE,
                   &active_tab_color);
    EXPECT_EQ(active_tab_color, SK_ColorCYAN);
  }
}

#if BUILDFLAG(IS_CHROMEOS)

class DynamicColorSystemWebAppBrowserTest
    : public WebAppBrowserTestBase,
      public testing::WithParamInterface</*use_system_theme_color=*/bool> {
 public:
  DynamicColorSystemWebAppBrowserTest() {
    system_web_app_installation_ =
        ash::TestSystemWebAppInstallation::SetUpAppWithColors(
            /*theme_color=*/SK_ColorWHITE,
            /*dark_mode_theme_color=*/SK_ColorBLACK,
            /*background_color=*/SK_ColorWHITE,
            /*dark_mode_background_color=*/SK_ColorBLACK);

    auto* delegate = static_cast<ash::UnittestingSystemAppDelegate*>(
        system_web_app_installation_->GetDelegate());

    delegate->SetUseSystemThemeColor(GetParam());
  }

  // Installs the web app under test, blocking until installation is complete,
  // and returning the `webapps::AppId` for the installed web app.
  webapps::AppId WaitForSwaInstall() {
    system_web_app_installation_->WaitForAppInstall();
    return system_web_app_installation_->GetAppId();
  }

  // Returns whether the web app under test wants to use a system sourced theme
  // color.
  bool UseSystemThemeColor() const { return GetParam(); }

 protected:
  std::unique_ptr<ash::TestSystemWebAppInstallation>
      system_web_app_installation_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         DynamicColorSystemWebAppBrowserTest,
                         /*use_system_theme_color=*/::testing::Bool(),
                         [](const testing::TestParamInfo<
                             /*use_system_theme_color=*/bool>& info) {
                           return info.param ? "WithUseSystemThemeColor"
                                             : "WithoutUseSystemThemeColor";
                         });

// TODO(crbug.com/364153631): Fix flaky test on ChromeOS
IN_PROC_BROWSER_TEST_P(DynamicColorSystemWebAppBrowserTest, DISABLED_Colors) {
  const webapps::AppId app_id = WaitForSwaInstall();
  BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);
  auto* app_controller = web_app::AppBrowserController::From(app_browser);
  auto theme_color = app_controller->GetThemeColor().value();
  auto bg_color = app_controller->GetBackgroundColor().value();
  if (UseSystemThemeColor()) {
    // Ensure app controller is pulling the color from the OS.
    EXPECT_EQ(theme_color, ash::GetSystemThemeColor());
    // TODO(crbug.com/359650452): Determine desired behavior here. This use to
    // test for ash::GetSystemBackgroundColor(), but that becomes overridden
    // after the web contents fully loads.
    EXPECT_TRUE(bg_color == SK_ColorWHITE || bg_color == SK_ColorBLACK);
  } else {
    // If SWA has opted out, theme and bg color should default to white or black
    // depending on launch context.
    EXPECT_TRUE(theme_color == SK_ColorWHITE || theme_color == SK_ColorBLACK);
    EXPECT_TRUE(bg_color == SK_ColorWHITE || bg_color == SK_ColorBLACK);
  }
}

#endif  // BUILDFLAG(IS_CHROMEOS)

// This tests that we don't crash when launching a PWA window with an
// autogenerated user theme set.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, AutoGeneratedUserThemeCrash) {
  ThemeServiceFactory::GetForProfile(browser()->GetProfile())
      ->BuildAutogeneratedThemeFromColor(SK_ColorBLUE);

  auto web_app_info =
      WebAppInstallInfo::CreateWithStartUrlForTesting(GURL(kExampleURL));
  webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  LaunchWebAppBrowser(app_id);
}

// TODO(crbug.com/388545117): Flaky on Mac13.
#if BUILDFLAG(IS_MAC)
#define MAYBE_DiyAppLaunchHistogramWindowed \
  DISABLED_DiyAppLaunchHistogramWindowed
#else
#define MAYBE_DiyAppLaunchHistogramWindowed DiyAppLaunchHistogramWindowed
#endif
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, MAYBE_DiyAppLaunchHistogramWindowed) {
  base::HistogramTester tester;

  auto web_app_info =
      WebAppInstallInfo::CreateWithStartUrlForTesting(GURL(kExampleURL));
  web_app_info->is_diy_app = true;
  web_app_info->user_display_mode = mojom::UserDisplayMode::kStandalone;
  web_app_info->display_mode = DisplayMode::kStandalone;
  webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  EXPECT_NE(app_browser, nullptr);
  EXPECT_THAT(tester.GetAllSamples("Launch.WebApp.DiyOrCrafted"),
              BucketsAre(base::Bucket(LaunchedAppType::kDiy, 1)));
  EXPECT_THAT(tester.GetAllSamples("Launch.Window.DiyApp.WebAppDisplayMode"),
              BucketsAre(base::Bucket(DisplayMode::kStandalone, 1)));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, DiyAppLaunchHistogramBrowser) {
  base::HistogramTester tester;

  auto web_app_info =
      WebAppInstallInfo::CreateWithStartUrlForTesting(GURL(kExampleURL));
  web_app_info->is_diy_app = true;
  web_app_info->user_display_mode = mojom::UserDisplayMode::kBrowser;
  web_app_info->display_mode = DisplayMode::kBrowser;
  webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  BrowserWindowInterface* app_browser = LaunchBrowserForWebAppInTab(app_id);
  EXPECT_NE(app_browser, nullptr);
  EXPECT_THAT(tester.GetAllSamples("Launch.WebApp.DiyOrCrafted"),
              BucketsAre(base::Bucket(LaunchedAppType::kDiy, 1)));
  EXPECT_THAT(
      tester.GetAllSamples("Launch.BrowserTab.DiyApp.WebAppDisplayMode"),
      BucketsAre(base::Bucket(DisplayMode::kBrowser, 1)));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, CraftedAppLaunchHistogramWindowed) {
  base::HistogramTester tester;

  auto web_app_info =
      WebAppInstallInfo::CreateWithStartUrlForTesting(GURL(kExampleURL));
  web_app_info->user_display_mode = mojom::UserDisplayMode::kStandalone;
  web_app_info->display_mode = DisplayMode::kStandalone;
  web_app_info->is_diy_app = false;
  webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  BrowserWindowInterface* app_browser = LaunchWebAppBrowser(app_id);
  EXPECT_NE(app_browser, nullptr);
  EXPECT_THAT(tester.GetAllSamples("Launch.WebApp.DiyOrCrafted"),
              BucketsAre(base::Bucket(LaunchedAppType::kCrafted, 1)));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, CraftedAppLaunchHistogramTabbed) {
  base::HistogramTester tester;

  auto web_app_info =
      WebAppInstallInfo::CreateWithStartUrlForTesting(GURL(kExampleURL));
  web_app_info->user_display_mode = mojom::UserDisplayMode::kBrowser;
  web_app_info->display_mode = DisplayMode::kBrowser;
  web_app_info->is_diy_app = false;
  webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  BrowserWindowInterface* app_browser = LaunchBrowserForWebAppInTab(app_id);
  EXPECT_NE(app_browser, nullptr);
  EXPECT_THAT(tester.GetAllSamples("Launch.WebApp.DiyOrCrafted"),
              BucketsAre(base::Bucket(LaunchedAppType::kCrafted, 1)));
}

// Check the 'Open in Chrome' menu button for web app windows.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, OpenInChrome) {
  const GURL app_url(kExampleURL);
  const webapps::AppId app_id = InstallPWA(app_url);

  {
    BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);

    EXPECT_EQ(1, app_browser->GetTabStripModel()->count());
    EXPECT_EQ(1, browser()->GetTabStripModel()->count());
    ASSERT_EQ(2u,
              ProfileBrowserCollection::GetForProfile(browser()->GetProfile())
                  ->GetSize());

    ui_test_utils::BrowserDestroyedObserver browser_destroyed_observer(
        app_browser);
    chrome::ExecuteCommand(app_browser, IDC_OPEN_IN_CHROME);

    // The browser frame is closed next event loop so it's still safe to access
    // here.
    EXPECT_EQ(0, app_browser->GetTabStripModel()->count());

    // Wait until the browser actually gets closed. This invalidates
    // |app_browser|.
    browser_destroyed_observer.Wait();
    EXPECT_EQ(2, browser()->GetTabStripModel()->count());
    EXPECT_EQ(1, browser()->GetTabStripModel()->active_index());
    EXPECT_EQ(
        app_url,
        browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL());
  }

  content::RunAllPendingInMessageLoop();
  ASSERT_EQ(1u, ProfileBrowserCollection::GetForProfile(browser()->GetProfile())
                    ->GetSize());
}

// Check the 'App info' menu button for web app windows.
#if BUILDFLAG(IS_LINUX)
// Disabled on Linux because the test only completes unless unrelated
// events are received to wake up the message loop.
#define MAYBE_AppInfoOpensPageInfo DISABLED_AppInfoOpensPageInfo
#else
#define MAYBE_AppInfoOpensPageInfo AppInfoOpensPageInfo
#endif
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, MAYBE_AppInfoOpensPageInfo) {
  const GURL app_url(kExampleURL);
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);

  base::RunLoop run_loop_dialog_created;
  GetPageInfoDialogCreatedCallbackForTesting() =
      run_loop_dialog_created.QuitClosure();
  chrome::ExecuteCommand(app_browser, IDC_WEB_APP_MENU_APP_INFO);
  // Wait for dialog to be created, timeout will trigger the test to fail.
  run_loop_dialog_created.Run();

  // The test closure should have run. But clear the global in case it hasn't.
  EXPECT_FALSE(GetPageInfoDialogCreatedCallbackForTesting());
  GetPageInfoDialogCreatedCallbackForTesting().Reset();
}

// Check that last launch time is set after launch.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, AppLastLaunchTime) {
  const GURL app_url(kExampleURL);
  const webapps::AppId app_id = InstallPWA(app_url);
  auto* provider = WebAppProvider::GetForTest(profile());

  // `last_launch_time` is not set before launch.
  EXPECT_FALSE(
      provider->registrar_unsafe().GetAppLastLaunchTime(app_id).has_value());

  auto before_launch = base::Time::Now();
  auto* browser = LaunchWebAppBrowser(app_id);
  EXPECT_FALSE(
      AppBrowserController::From(browser)->IsFirstLaunchAfterInstall());

  EXPECT_GE(provider->registrar_unsafe().GetAppLastLaunchTime(app_id),
            before_launch);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       FullScreenDisplayModeOpensInWindowedContainer) {
  auto web_app_info =
      WebAppInstallInfo::CreateWithStartUrlForTesting(GURL(kExampleURL));
  web_app_info->display_mode = DisplayMode::kFullscreen;
  webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  BrowserWindowInterface* app_browser = LaunchWebAppBrowserAndWait(app_id);
  EXPECT_NE(app_browser, nullptr);
  EXPECT_TRUE(web_app::AppBrowserController::From(app_browser));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       WithMinimalUiButtons_ManifestBrowser) {
  EXPECT_TRUE(
      HasMinimalUiButtons(/*install_display_mode=*/DisplayMode::kBrowser,
                          /*app_display_mode_override=*/std::nullopt,
                          /*open_as_window=*/true,
                          /*expected_launch_display=*/DisplayMode::kMinimalUi));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       WithMinimalUiButtons_Manifest_MinimalUi) {
  EXPECT_TRUE(
      HasMinimalUiButtons(DisplayMode::kMinimalUi, std::nullopt,
                          /*open_as_window=*/true,
                          /*expected_launch_display=*/DisplayMode::kMinimalUi));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       WithoutMinimalUiButtons_ManifestStandalone) {
  EXPECT_FALSE(HasMinimalUiButtons(
      /*install_display_mode=*/DisplayMode::kStandalone,
      /*app_display_mode_override=*/std::nullopt,
      /*open_as_window=*/true,
      /*expected_launch_display=*/DisplayMode::kStandalone));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       WithoutMinimalUiButtons_ManifestFullscreen) {
  EXPECT_FALSE(HasMinimalUiButtons(
      /*install_display_mode=*/DisplayMode::kFullscreen,
      /*app_display_mode_override=*/std::nullopt,
      /*open_as_window=*/true,
      /*expected_launch_display=*/DisplayMode::kStandalone));
}

IN_PROC_BROWSER_TEST_F(
    WebAppBrowserTest,
    WithoutMinimalUiButtons_ManifestStandalone_OpenInBrowser) {
  EXPECT_FALSE(
      HasMinimalUiButtons(/*install_display_mode=*/DisplayMode::kStandalone,
                          /*app_display_mode_override=*/std::nullopt,
                          /*open_as_window=*/false,
                          /*expected_launch_display=*/DisplayMode::kBrowser));
}

IN_PROC_BROWSER_TEST_F(
    WebAppBrowserTest,
    WithoutMinimalUiButtons_ManifestFullscreen_OpenInBrowser) {
  EXPECT_FALSE(
      HasMinimalUiButtons(/*install_display_mode=*/DisplayMode::kFullscreen,
                          /*app_display_mode_override=*/std::nullopt,
                          /*open_as_window=*/false,
                          /*expected_launch_display=*/DisplayMode::kBrowser));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       WithoutMinimalUiButtons_ManifestBrowser_OpenInBrowser) {
  EXPECT_FALSE(
      HasMinimalUiButtons(/*install_display_mode=*/DisplayMode::kBrowser,
                          /*app_display_mode_override=*/std::nullopt,
                          /*open_as_window=*/false,
                          /*expected_launch_display=*/DisplayMode::kBrowser));
}

IN_PROC_BROWSER_TEST_F(
    WebAppBrowserTest,
    WithoutMinimalUiButtons_ManifestMinimalUi_OpenInBrowser) {
  EXPECT_FALSE(
      HasMinimalUiButtons(/*install_display_mode=*/DisplayMode::kMinimalUi,
                          /*app_display_mode_override=*/std::nullopt,
                          /*open_as_window=*/false,
                          /*expected_launch_display=*/DisplayMode::kBrowser));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       WithMinimalUiButtons_DisplayOverride_MinimalUi) {
  EXPECT_TRUE(
      HasMinimalUiButtons(DisplayMode::kStandalone, DisplayMode::kMinimalUi,
                          /*open_as_window=*/true,
                          /*expected_launch_display=*/DisplayMode::kMinimalUi));
}
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       WithMinimalUiButtons_DisplayOverride_FullscreenNotUsed) {
  EXPECT_TRUE(
      HasMinimalUiButtons(DisplayMode::kMinimalUi, DisplayMode::kFullscreen,
                          /*open_as_window=*/true,
                          /*expected_launch_display=*/DisplayMode::kMinimalUi));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       WithoutMinimalUiButtons_DisplayOverride_Browser) {
  EXPECT_FALSE(HasMinimalUiButtons(
      DisplayMode::kStandalone, DisplayMode::kBrowser,
      /*open_as_window=*/true,
      /*expected_launch_display=*/DisplayMode::kStandalone));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       WithoutMinimalUiButtons_DisplayOverride_Standalone) {
  EXPECT_FALSE(HasMinimalUiButtons(
      DisplayMode::kMinimalUi, DisplayMode::kStandalone,
      /*open_as_window=*/true,
      /*expected_launch_display=*/DisplayMode::kStandalone));
}

IN_PROC_BROWSER_TEST_F(
    WebAppBrowserTest,
    WithoutMinimalUiButtons_DisplayOverride_Standalone_OpenInBrowser) {
  EXPECT_FALSE(
      HasMinimalUiButtons(DisplayMode::kMinimalUi, DisplayMode::kStandalone,
                          /*open_as_window=*/false,
                          /*expected_launch_display=*/DisplayMode::kBrowser));
}

IN_PROC_BROWSER_TEST_F(
    WebAppBrowserTest,
    WithoutMinimalUiButtons_DisplayOverride_FullscreenIgnored) {
  EXPECT_FALSE(
      HasMinimalUiButtons(DisplayMode::kMinimalUi, DisplayMode::kFullscreen,
                          /*open_as_window=*/false,
                          /*expected_launch_display=*/DisplayMode::kBrowser));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       WithoutMinimalUiButtons_DisplayOverride) {
  EXPECT_FALSE(
      HasMinimalUiButtons(DisplayMode::kStandalone, DisplayMode::kBrowser,
                          /*open_as_window=*/false,
                          /*expected_launch_display=*/DisplayMode::kBrowser));
}

IN_PROC_BROWSER_TEST_F(
    WebAppBrowserTest,
    WithoutMinimalUiButtons_DisplayOverride_MinimalUi_OpenInBrowser) {
  EXPECT_FALSE(
      HasMinimalUiButtons(DisplayMode::kStandalone, DisplayMode::kMinimalUi,
                          /*open_as_window=*/false,
                          /*expected_launch_display=*/DisplayMode::kBrowser));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, DisplayOverride) {
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_display_override.json");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  auto* provider = WebAppProvider::GetForTest(profile());

  std::vector<DisplayMode> app_display_mode_override =
      provider->registrar_unsafe().GetAppDisplayModeOverride(app_id);

  ASSERT_EQ(2u, app_display_mode_override.size());
  EXPECT_EQ(DisplayMode::kMinimalUi, app_display_mode_override[0]);
  EXPECT_EQ(DisplayMode::kStandalone, app_display_mode_override[1]);
}

// Tests that desktop PWAs open out-of-scope links with a custom toolbar.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, DesktopPWAsOpenLinksInApp) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);
  NavigateViaLinkClickToURLAndWait(app_browser, app_url);
  ASSERT_TRUE(web_app::AppBrowserController::From(app_browser));
  NavigateAndCheckForToolbar(app_browser, GURL(kExampleURL), true);
}

// Tests that desktop PWAs open links in a new tab at the end of the tabstrip of
// the last active browser.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, DesktopPWAsOpenLinksInNewTab) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);
  NavigateViaLinkClickToURLAndWait(app_browser, app_url);
  ui_test_utils::WaitForBrowserSetLastActive(app_browser);
  ASSERT_TRUE(web_app::AppBrowserController::From(app_browser));

  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 2u);
  BrowserWindowInterface* browser2 =
      ui_test_utils::OpenNewEmptyWindowAndWaitUntilActivated(
          app_browser->GetProfile());
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 3u);

  TabStripModel* model2 = browser2->GetTabStripModel();
  chrome::AddTabAt(browser2, GURL(), -1, true);
  EXPECT_EQ(model2->count(), 2);
  model2->SelectPreviousTab();
  EXPECT_EQ(model2->active_index(), 0);

  NavigateParams param(app_browser, GURL("http://www.google.com/"),
                       ui::PAGE_TRANSITION_LINK);
  param.window_action = NavigateParams::WindowAction::kShowWindow;
  param.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;

  ui_test_utils::NavigateToURL(&param);

  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 3u);
  EXPECT_EQ(model2->count(), 3);
  EXPECT_EQ(param.browser, browser2);
  EXPECT_EQ(model2->active_index(), 2);
  EXPECT_EQ(param.navigated_or_inserted_contents,
            model2->GetActiveWebContents());
}

// Tests that when a download is opened in a new window from within a PWA,
// the newly created PWA window automatically closes once the download starts.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, DownloadInNewWindowAutoCloses) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/web_apps/basic.html");
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);
  ASSERT_TRUE(app_browser);
  EXPECT_EQ(1, app_browser->GetTabStripModel()->count());
  EXPECT_TRUE(web_app::AppBrowserController::IsWebApp(app_browser));

  const GURL download_url =
      embedded_https_test_server().GetURL("app.com", "/download-test1.lib");

  content::DownloadTestObserverTerminal observer(
      app_browser->GetProfile()->GetDownloadManager(), 1,
      content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_ACCEPT);

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  NavigateParams params(app_browser, download_url, ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  ui_test_utils::NavigateToURL(&params);

  BrowserWindowInterface* download_browser = browser_created_observer.Wait();
  ASSERT_TRUE(download_browser);
  EXPECT_NE(app_browser, download_browser);
  EXPECT_TRUE(web_app::AppBrowserController::IsWebApp(download_browser));

  ui_test_utils::BrowserDestroyedObserver browser_destroyed_observer(
      download_browser);

  observer.WaitForFinished();
  browser_destroyed_observer.Wait();

  EXPECT_EQ(1, app_browser->GetTabStripModel()->count());
  EXPECT_EQ(app_url, app_browser->GetTabStripModel()
                         ->GetActiveWebContents()
                         ->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, DownloadInSameWindowDoesNotClose) {
  const GURL app_url =
      embedded_https_test_server().GetURL("app.com", "/web_apps/basic.html");
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);
  ASSERT_TRUE(app_browser);
  EXPECT_EQ(1, app_browser->GetTabStripModel()->count());

  const GURL download_url =
      embedded_https_test_server().GetURL("app.com", "/download-test1.lib");

  content::DownloadTestObserverTerminal observer(
      app_browser->GetProfile()->GetDownloadManager(), 1,
      content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_ACCEPT);

  EXPECT_TRUE(
      content::ExecJs(app_browser->GetTabStripModel()->GetActiveWebContents(),
                      "window.location.href = '" + download_url.spec() + "';"));

  observer.WaitForFinished();

  EXPECT_EQ(1, app_browser->GetTabStripModel()->count());
  EXPECT_EQ(app_url, app_browser->GetTabStripModel()
                         ->GetActiveWebContents()
                         ->GetLastCommittedURL());
}

// Tests that desktop PWAs are opened at the correct size.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, PWASizeIsCorrectlyRestored) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);

  EXPECT_TRUE(AppBrowserController::IsWebApp(app_browser));
  NavigateViaLinkClickToURLAndWait(app_browser, app_url);

  const gfx::Rect bounds = gfx::Rect(50, 50, 550, 500);
  ui_test_utils::SetAndWaitForBounds(*app_browser, bounds);
  CloseAndWait(app_browser);

  BrowserWindowInterface* const new_browser = LaunchWebAppBrowser(app_id);
  EXPECT_EQ(new_browser->GetWindow()->GetBounds(), bounds);
}

// Tests that using window.open to create a popup window out of scope results in
// a correctly sized window.
// TODO(crbug.com/40781381): Stabilize the test.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_OffScopePWAPopupsHaveCorrectSize \
  DISABLED_OffScopePWAPopupsHaveCorrectSize
#else
#define MAYBE_OffScopePWAPopupsHaveCorrectSize OffScopePWAPopupsHaveCorrectSize
#endif
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       MAYBE_OffScopePWAPopupsHaveCorrectSize) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);

  EXPECT_TRUE(AppBrowserController::IsWebApp(app_browser));

  const GURL offscope_url =
      embedded_https_test_server().GetURL("offscope.site.test", "/simple.html");
  const gfx::Size size(500, 500);

  BrowserWindowInterface* const popup_browser =
      OpenPopupAndWait(app_browser, offscope_url, size);

  // The navigation should have happened in a new window.
  EXPECT_NE(popup_browser, app_browser);

  // The popup browser should be a PWA.
  EXPECT_TRUE(AppBrowserController::IsWebApp(popup_browser));

  // Toolbar should be shown, as the popup is out of scope.
  EXPECT_TRUE(web_app::AppBrowserController::From(popup_browser)
                  ->ShouldShowCustomTabBar());

  // Skip animating the toolbar visibility.
  web_app::AppBrowserController::From(popup_browser)
      ->UpdateCustomTabBarVisibility(false);

  // The popup window should be the size we specified.
  EXPECT_EQ(size, BrowserWindow::FromBrowser(popup_browser)->GetContentsSize());
}

// Tests that using window.open to create a popup window in scope results in
// a correctly sized window.
// TODO(crbug.com/40781381): Stabilize the test.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_InScopePWAPopupsHaveCorrectSize \
  DISABLED_InScopePWAPopupsHaveCorrectSize
#else
#define MAYBE_InScopePWAPopupsHaveCorrectSize InScopePWAPopupsHaveCorrectSize
#endif
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       MAYBE_InScopePWAPopupsHaveCorrectSize) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);

  EXPECT_TRUE(AppBrowserController::IsWebApp(app_browser));

  const gfx::Size size(500, 500);
  BrowserWindowInterface* const popup_browser =
      OpenPopupAndWait(app_browser, app_url, size);

  // The navigation should have happened in a new window.
  EXPECT_NE(popup_browser, app_browser);

  // The popup browser should be a PWA.
  EXPECT_TRUE(AppBrowserController::IsWebApp(popup_browser));

  // Toolbar should not be shown, as the popup is in scope.
  EXPECT_FALSE(web_app::AppBrowserController::From(popup_browser)
                   ->ShouldShowCustomTabBar());

  // Skip animating the toolbar visibility.
  web_app::AppBrowserController::From(popup_browser)
      ->UpdateCustomTabBarVisibility(false);

  // The popup window should be the size we specified.
  EXPECT_EQ(size, BrowserWindow::FromBrowser(popup_browser)->GetContentsSize());
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, AboutBlankPWAPopup) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);

  EXPECT_TRUE(AppBrowserController::IsWebApp(app_browser));

  const gfx::Size size(500, 500);
  const GURL offscope_url =
      embedded_https_test_server().GetURL("offscope.site.test", "/simple.html");
  for (std::string_view url : kAboutBlankUrls) {
    SCOPED_TRACE(url);
    const GURL about_blank_url(url);
    BrowserWindowInterface* const popup_browser =
        OpenPopupAndWait(app_browser, about_blank_url, size);

    // The navigation should have happened in a new window.
    EXPECT_NE(popup_browser, app_browser);

    // The popup browser should be a PWA.
    EXPECT_TRUE(AppBrowserController::IsWebApp(popup_browser));

    // The popup browser's BrowserWindowInterface::Type should be
    // TYPE_APP_POPUP.
    EXPECT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_APP_POPUP);

    content::WebContents* const popup_contents =
        popup_browser->GetTabStripModel()->GetActiveWebContents();
    ASSERT_TRUE(popup_contents->GetPrimaryMainFrame()
                    ->GetLastCommittedOrigin()
                    .IsSameOriginWith(app_url));

    // Toolbar should not be shown, as about:blank app popups are a special
    // case.
    EXPECT_FALSE(web_app::AppBrowserController::From(popup_browser)
                     ->ShouldShowCustomTabBar());

#if !BUILDFLAG(IS_LINUX)
    // Match the platform restriction on InScopePWAPopupsHaveCorrectSize.
    web_app::AppBrowserController::From(popup_browser)
        ->UpdateCustomTabBarVisibility(false);
    EXPECT_EQ(size,
              BrowserWindow::FromBrowser(popup_browser)->GetContentsSize());
#endif

    // Navigate to out of scope URL.
    NavigateViaLinkClickToURLAndWait(popup_browser, offscope_url);

    // Toolbar should be shown as the popup window has navigated to a URL that
    // is out of scope relative to the start URL of the original app.
    EXPECT_TRUE(web_app::AppBrowserController::From(popup_browser)
                    ->ShouldShowCustomTabBar());

    // A subsequent about:blank navigation inherits the out-of-scope origin.
    ASSERT_TRUE(
        content::NavigateToURLFromRenderer(popup_contents, about_blank_url));
    ASSERT_TRUE(popup_contents->GetPrimaryMainFrame()
                    ->GetLastCommittedOrigin()
                    .IsSameOriginWith(offscope_url));
    EXPECT_TRUE(web_app::AppBrowserController::From(popup_browser)
                    ->ShouldShowCustomTabBar());

    // Navigate to in scope URL.
    NavigateViaLinkClickToURLAndWait(popup_browser, app_url);

    // Toolbar should not be shown.
    EXPECT_FALSE(web_app::AppBrowserController::From(popup_browser)
                     ->ShouldShowCustomTabBar());
    CloseAndWait(popup_browser);
  }
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       AboutBlankPWAPopupPendingOutOfScopeNavigation) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);
  const GURL offscope_url =
      embedded_https_test_server().GetURL("offscope.site.test", "/simple.html");

  for (std::string_view url : kAboutBlankUrls) {
    SCOPED_TRACE(url);
    const GURL about_blank_url(url);
    BrowserWindowInterface* const popup_browser =
        OpenPopupAndWait(app_browser, about_blank_url, gfx::Size(500, 500));
    ASSERT_EQ(popup_browser->GetType(),
              BrowserWindowInterface::Type::TYPE_APP_POPUP);
    AppBrowserController* const controller =
        AppBrowserController::From(popup_browser);
    ASSERT_TRUE(controller);
    EXPECT_FALSE(controller->ShouldShowCustomTabBar());

    content::WebContents* const popup_contents =
        popup_browser->GetTabStripModel()->GetActiveWebContents();
    content::TestNavigationManager navigation_manager(popup_contents,
                                                      offscope_url);
    // Browser-initiated navigations expose the pending destination as visible.
    ui_test_utils::NavigateToURLWithDisposition(
        popup_browser, offscope_url,
        ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui_test_utils::BROWSER_TEST_NO_WAIT);
    ASSERT_TRUE(navigation_manager.WaitForRequestStart());
    ASSERT_EQ(about_blank_url, popup_contents->GetLastCommittedURL());
    ASSERT_EQ(offscope_url, popup_contents->GetVisibleURL());
    ASSERT_TRUE(popup_contents->GetPrimaryMainFrame()
                    ->GetLastCommittedOrigin()
                    .IsSameOriginWith(app_url));
    EXPECT_TRUE(controller->ShouldShowCustomTabBar());

    ASSERT_TRUE(navigation_manager.WaitForNavigationFinished());
    EXPECT_TRUE(navigation_manager.was_successful());
    EXPECT_EQ(offscope_url, popup_contents->GetLastCommittedURL());
    EXPECT_TRUE(controller->ShouldShowCustomTabBar());
    CloseAndWait(popup_browser);
  }
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, PWANavigatedToAboutBlank) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);

  EXPECT_TRUE(AppBrowserController::IsWebApp(app_browser));

  // The app browser's BrowserWindowInterface::Type should be TYPE_APP.
  EXPECT_EQ(app_browser->GetType(), BrowserWindowInterface::Type::TYPE_APP);

  content::WebContents* const web_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  for (std::string_view url : kAboutBlankUrls) {
    SCOPED_TRACE(url);
    const GURL about_blank_url(url);
    ASSERT_TRUE(
        content::NavigateToURLFromRenderer(web_contents, about_blank_url));
    ASSERT_TRUE(web_contents->GetPrimaryMainFrame()
                    ->GetLastCommittedOrigin()
                    .IsSameOriginWith(app_url));

    // Toolbar should be shown as app windows navigated to about:blank is not
    // considered a special case.
    EXPECT_TRUE(web_app::AppBrowserController::From(app_browser)
                    ->ShouldShowCustomTabBar());
    NavigateViaLinkClickToURLAndWait(app_browser, app_url);
  }
}

// Test navigating to an out of scope url on the same origin causes the url
// to be shown to the user.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       LocationBarIsVisibleOffScopeOnSameOrigin) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);

  // Toolbar should not be visible in the app.
  ASSERT_FALSE(web_app::AppBrowserController::From(app_browser)
                   ->ShouldShowCustomTabBar());

  // The installed PWA's scope is app.com:{PORT}/ssl,
  // so app.com:{PORT}/accessibility_fail.html is out of scope.
  const GURL out_of_scope = GetURLForPath("/accessibility_fail.html");
  NavigateViaLinkClickToURLAndWait(app_browser, out_of_scope);

  // Location should be visible off scope.
  ASSERT_TRUE(web_app::AppBrowserController::From(app_browser)
                  ->ShouldShowCustomTabBar());
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, UpgradeWithoutCustomTabBar) {
  const GURL secure_app_url =
      embedded_https_test_server().GetURL("app.site.test", "/empty.html");
  GURL::Replacements rep;
  rep.SetSchemeStr(url::kHttpScheme);
  const GURL app_url = secure_app_url.ReplaceComponents(rep);

  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);
  NavigateViaLinkClickToURLAndWait(app_browser, secure_app_url);

  EXPECT_FALSE(web_app::AppBrowserController::From(app_browser)
                   ->ShouldShowCustomTabBar());

  const GURL off_origin_url =
      embedded_https_test_server().GetURL("example.org", "/empty.html");
  NavigateViaLinkClickToURLAndWait(app_browser, off_origin_url);
  EXPECT_EQ(web_app::AppBrowserController::From(app_browser)
                ->ShouldShowCustomTabBar(),
            true);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, OverscrollEnabled) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);

  // Overscroll is only enabled on Aura platforms currently.
#if defined(USE_AURA)
  EXPECT_TRUE(
      BrowserWebContentsDelegate::From(app_browser)->CanOverscrollContent());
#else
  EXPECT_FALSE(
      BrowserWebContentsDelegate::From(app_browser)->CanOverscrollContent());
#endif
}

// Check the 'Copy URL' menu button for Web App windows.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, CopyURL) {
  const GURL app_url(kExampleURL);
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);

  content::BrowserTestClipboardScope test_clipboard_scope;
  chrome::ExecuteCommand(app_browser, IDC_COPY_URL);

  ui::Clipboard* const clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string result = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, /* data_dst = */ nullptr);
  EXPECT_EQ(result, kExampleURL16);
}

// Tests that the command for popping a tab out to a PWA window is disabled in
// incognito.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, PopOutDisabledInIncognito) {
  const GURL app_url = GetSecureAppURL();
  InstallPWA(app_url);

  BrowserWindowInterface* const incognito_browser =
      OpenURLOffTheRecord(profile(), app_url);
  auto app_menu_model =
      std::make_unique<AppMenuModel>(nullptr, incognito_browser);
  app_menu_model->Init();
  ui::MenuModel* model = app_menu_model.get();
  size_t index = 0;
  EXPECT_FALSE(app_menu_model->GetModelAndIndexForCommandId(
      IDC_OPEN_IN_PWA_WINDOW, &model, &index));
}

// Tests that web app menus don't crash when no tabs are selected.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, NoTabSelectedMenuCrash) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);

  app_browser->GetTabStripModel()->CloseAllTabs();
  auto app_menu_model = std::make_unique<WebAppMenuModel>(
      /*provider=*/nullptr, app_browser);
  app_menu_model->Init();
}

// Tests that PWA menus have an uninstall option.
// TODO(crbug.com/40805374): Flaky on mac arm64.
#if BUILDFLAG(IS_MAC) && defined(ARCH_CPU_ARM64)
#define MAYBE_UninstallMenuOption DISABLED_UninstallMenuOption
#else
#define MAYBE_UninstallMenuOption UninstallMenuOption
#endif
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, MAYBE_UninstallMenuOption) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);

  auto app_menu_model = std::make_unique<WebAppMenuModel>(
      /*provider=*/nullptr, app_browser);
  app_menu_model->Init();
  ui::MenuModel* model = app_menu_model.get();
  size_t index = 0;
  const bool found = app_menu_model->GetModelAndIndexForCommandId(
      WebAppMenuModel::kUninstallAppCommandId, &model, &index);
#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_FALSE(found);
#else
  EXPECT_TRUE(found);
  EXPECT_TRUE(model->IsEnabledAt(index));

  base::HistogramTester tester;
  app_menu_model->ExecuteCommand(WebAppMenuModel::kUninstallAppCommandId,
                                 /*event_flags=*/0);
  tester.ExpectUniqueSample("WrenchMenu.MenuAction", MENU_ACTION_UNINSTALL_APP,
                            1);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

// Tests that both installing a PWA and creating a shortcut app are disabled for
// incognito windows.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ShortcutMenuOptionsInIncognito) {
  BrowserWindowInterface* const incognito_browser =
      CreateIncognitoBrowser(profile());
  EXPECT_EQ(webapps::AppBannerManagerDesktop::From(
                incognito_browser->GetTabStripModel()->GetActiveTab()),
            nullptr);
  NavigateViaLinkClickToURLAndWait(incognito_browser, GetInstallableAppURL());

  // Wait sufficient time for an installability check to occur.
  EXPECT_TRUE(
      NavigateAndAwaitInstallabilityCheck(browser(), GetInstallableAppURL()));

  EXPECT_EQ(GetAppMenuCommandState(IDC_CREATE_SHORTCUT, incognito_browser),
            kDisabled);
  EXPECT_EQ(GetAppMenuCommandState(IDC_INSTALL_PWA, incognito_browser),
            kNotPresent);
}

// Tests that both installing a PWA and creating a shortcut app are disabled for
// an error page.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ShortcutMenuOptionsForErrorPage) {
  EXPECT_FALSE(NavigateAndAwaitInstallabilityCheck(
      browser(), embedded_https_test_server().GetURL("/invalid_path.html")));

  EXPECT_EQ(GetAppMenuCommandState(IDC_CREATE_SHORTCUT, browser()), kDisabled);
  EXPECT_EQ(GetAppMenuCommandState(IDC_INSTALL_PWA, browser()), kNotPresent);
}

// Tests that both installing a PWA and creating a shortcut app are available
// for an installable PWA.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       ShortcutMenuOptionsForInstallablePWA) {
  EXPECT_TRUE(
      NavigateAndAwaitInstallabilityCheck(browser(), GetInstallableAppURL()));

  EXPECT_EQ(GetAppMenuCommandState(IDC_CREATE_SHORTCUT, browser()), kEnabled);
  EXPECT_EQ(GetAppMenuCommandState(IDC_INSTALL_PWA, browser()), kEnabled);
}

// Tests that both installing a PWA and creating a shortcut app are disabled
// when page crashes.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ShortcutMenuOptionsForCrashedTab) {
  EXPECT_TRUE(
      NavigateAndAwaitInstallabilityCheck(browser(), GetInstallableAppURL()));
  content::WebContents* tab_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  {
    content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
    content::RenderFrameDeletedObserver crash_observer(
        tab_contents->GetPrimaryMainFrame());
    tab_contents->GetPrimaryMainFrame()->GetProcess()->Shutdown(1);
    crash_observer.WaitUntilDeleted();
  }
  ASSERT_TRUE(tab_contents->IsCrashed());

  EXPECT_EQ(GetAppMenuCommandState(IDC_CREATE_SHORTCUT, browser()), kDisabled);
  EXPECT_EQ(GetAppMenuCommandState(IDC_INSTALL_PWA, browser()), kNotPresent);
}

// Tests that an installed PWA is not used when out of scope by one path level.
// TODO(crbug.com/572970174): Failing/flaky on Mac and Linux Wayland.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#define MAYBE_MenuOptionsOutsideInstalledPwaScope \
  DISABLED_MenuOptionsOutsideInstalledPwaScope
#else
#define MAYBE_MenuOptionsOutsideInstalledPwaScope \
  MenuOptionsOutsideInstalledPwaScope
#endif
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       MAYBE_MenuOptionsOutsideInstalledPwaScope) {
  NavigateViaLinkClickToURLAndWait(
      browser(), embedded_https_test_server().GetURL(
                     "/banners/scope_is_start_url/index.html"));
  test::InstallPwaForCurrentUrl(browser());

  // Open a page that is one directory up from the installed PWA.
  BrowserWindowInterface* const new_browser =
      NavigateInNewWindowAndAwaitInstallabilityCheck(
          embedded_https_test_server().GetURL(
              "/banners/no_manifest_test_page.html"));

  EXPECT_EQ(GetAppMenuCommandState(IDC_CREATE_SHORTCUT, new_browser), kEnabled);
  EXPECT_EQ(GetAppMenuCommandState(IDC_INSTALL_PWA, new_browser), kEnabled);
  EXPECT_EQ(GetAppMenuCommandState(IDC_OPEN_IN_PWA_WINDOW, new_browser),
            kNotPresent);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, InstallInstallableSite) {
  base::Time before_install_time = base::Time::Now();
  base::UserActionTester user_action_tester;
  NavigateViaLinkClickToURLAndWait(browser(), GetInstallableAppURL());

  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  auto* provider = WebAppProvider::GetForTest(profile());
  EXPECT_EQ(provider->registrar_unsafe().GetAppShortName(app_id),
            GetInstallableAppName());

  // Installed PWAs should launch in their own window.
  EXPECT_EQ(provider->registrar_unsafe().GetAppUserDisplayMode(app_id),
            web_app::mojom::UserDisplayMode::kStandalone);

  // Installed PWAs should have install time set.
  EXPECT_TRUE(provider->registrar_unsafe().GetAppFirstInstallTime(app_id) >=
              before_install_time);

  EXPECT_EQ(1, user_action_tester.GetActionCount("InstallWebAppFromMenu"));
  EXPECT_EQ(0, user_action_tester.GetActionCount("CreateShortcut"));

#if BUILDFLAG(IS_CHROMEOS)
  // Apps on Chrome OS are pinned by default after install.
  EXPECT_TRUE(ChromeShelfController::instance()->IsAppPinned(app_id));
#endif
}

#if BUILDFLAG(IS_CHROMEOS)
class WebAppBrowserCrOSEventsTest : public WebAppBrowserTest {
 protected:
  GURL GetUrlWithScreenshots() {
    return embedded_https_test_server().GetURL(
        "/banners/manifest_test_page_screenshots.html");
  }
};

IN_PROC_BROWSER_TEST_F(WebAppBrowserCrOSEventsTest,
                       CorrectEventsOnBrowserTabPwaInstall) {
  auto test_recorder =
      std::make_unique<metrics::structured::TestStructuredMetricsRecorder>();
  test_recorder->Initialize();

  base::Time before_install_time = base::Time::Now();
  NavigateViaLinkClickToURLAndWait(browser(), GetInstallableAppURL());

  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  auto* provider = WebAppProvider::GetForTest(profile());
  EXPECT_EQ(provider->registrar_unsafe().GetAppShortName(app_id),
            GetInstallableAppName());

  // Installed PWAs should launch in their own window.
  EXPECT_EQ(provider->registrar_unsafe().GetAppUserDisplayMode(app_id),
            web_app::mojom::UserDisplayMode::kStandalone);

  // Installed PWAs should have install time set.
  EXPECT_TRUE(provider->registrar_unsafe().GetAppFirstInstallTime(app_id) >=
              before_install_time);

  const std::vector<metrics::structured::Event>& events =
      test_recorder->GetEvents();
  ASSERT_EQ(events.size(), 3U);

  // Events that should be recorded will be ClickInstallAppFromMenu ->
  // AppInstallDialogShown -> AppInstallDialogResult (Accepted).
  cros_events::AppDiscovery_Browser_ClickInstallAppFromMenu event1;
  event1.SetAppId(app_id);

  EXPECT_EQ(events[0].event_name(), event1.event_name());
  EXPECT_EQ(events[0].metric_values(), event1.metric_values());

  cros_events::AppDiscovery_Browser_AppInstallDialogShown event2;
  event2.SetAppId(app_id);

  EXPECT_EQ(events[1].event_name(), event2.event_name());
  EXPECT_EQ(events[1].metric_values(), event2.metric_values());

  cros_events::AppDiscovery_Browser_AppInstallDialogResult event3;
  event3.SetAppId(app_id).SetWebAppInstallStatus(
      static_cast<int64_t>(web_app::WebAppInstallStatus::kAccepted));

  EXPECT_EQ(events[2].event_name(), event3.event_name());
  EXPECT_EQ(events[2].metric_values(), event3.metric_values());
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserCrOSEventsTest,
                       DetailedInstallDialogSupport) {
  auto test_recorder =
      std::make_unique<metrics::structured::TestStructuredMetricsRecorder>();
  test_recorder->Initialize();

  base::Time before_install_time = base::Time::Now();
  NavigateViaLinkClickToURLAndWait(browser(), GetUrlWithScreenshots());

  // Wait until the screenshots are in the app banner manager.
  // Information needed for the banner data is available at
  // `AppBannerManagerDesktop::ParamsToPerformInstallableWebAppCheck()`.
  webapps::AppBannerManager* app_banner_manager =
      webapps::AppBannerManager::FromWebContents(
          browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    std::optional<webapps::WebAppBannerData> banner_data =
        app_banner_manager->GetCurrentWebAppBannerData();
    return banner_data.has_value();
  })) << "Valid manifest with primary icon did not finish loading for showing "
         "of dialog";

  WebAppTestInstallWithOsHooksObserver observer(browser()->GetProfile());
  observer.BeginListening();
  WebAppProvider* provider =
      WebAppProvider::GetForTest(browser()->GetProfile());
  base::AutoReset<InstallDialogTestResponse> auto_accept =
      SetPwaInstallationAutoRespondForTesting(
          InstallDialogTestResponse::kAcceptAndLaunch);
  CHECK(chrome::ExecuteCommand(browser(), IDC_INSTALL_PWA));

  const webapps::AppId app_id = observer.Wait();

  EXPECT_EQ(provider->registrar_unsafe().GetAppShortName(app_id),
            "PWA Bottom Sheet");

  // Installed PWAs should launch in their own window.
  EXPECT_EQ(provider->registrar_unsafe().GetAppUserDisplayMode(app_id),
            web_app::mojom::UserDisplayMode::kStandalone);

  // Installed PWAs should have install time set.
  EXPECT_TRUE(provider->registrar_unsafe().GetAppFirstInstallTime(app_id) >=
              before_install_time);

  const std::vector<metrics::structured::Event>& events =
      test_recorder->GetEvents();
  ASSERT_EQ(events.size(), 3U);

  // Events that should be recorded will be ClickInstallAppFromMenu ->
  // AppInstallDialogShown -> AppInstallDialogResult (Accepted).
  cros_events::AppDiscovery_Browser_ClickInstallAppFromMenu event1;
  event1.SetAppId(app_id);

  EXPECT_EQ(events[0].event_name(), event1.event_name());
  EXPECT_EQ(events[0].metric_values(), event1.metric_values());

  cros_events::AppDiscovery_Browser_AppInstallDialogShown event2;
  event2.SetAppId(app_id);

  EXPECT_EQ(events[1].event_name(), event2.event_name());
  EXPECT_EQ(events[1].metric_values(), event2.metric_values());

  cros_events::AppDiscovery_Browser_AppInstallDialogResult event3;
  event3.SetAppId(app_id).SetWebAppInstallStatus(
      static_cast<int64_t>(web_app::WebAppInstallStatus::kAccepted));

  EXPECT_EQ(events[2].event_name(), event3.event_name());
  EXPECT_EQ(events[2].metric_values(), event3.metric_values());
}
#endif

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, CanInstallOverBrowserTabPwa) {
  NavigateViaLinkClickToURLAndWait(browser(), GetInstallableAppURL());
  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());

  // Change display mode to open in tab.
  auto* provider = WebAppProvider::GetForTest(profile());
  provider->sync_bridge_unsafe().SetAppUserDisplayModeForTesting(
      app_id, web_app::mojom::UserDisplayMode::kBrowser);

  BrowserWindowInterface* const new_browser =
      NavigateInNewWindowAndAwaitInstallabilityCheck(GetInstallableAppURL());

  EXPECT_EQ(GetAppMenuCommandState(IDC_CREATE_SHORTCUT, new_browser), kEnabled);
  EXPECT_EQ(GetAppMenuCommandState(IDC_INSTALL_PWA, new_browser), kEnabled);
  EXPECT_EQ(GetAppMenuCommandState(IDC_OPEN_IN_PWA_WINDOW, new_browser),
            kNotPresent);
}

// TODO(crbug.com/572970174): Failing/flaky on Mac and Linux Wayland.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#define MAYBE_CannotInstallOverWindowPwa DISABLED_CannotInstallOverWindowPwa
#else
#define MAYBE_CannotInstallOverWindowPwa CannotInstallOverWindowPwa
#endif
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, MAYBE_CannotInstallOverWindowPwa) {
  NavigateViaLinkClickToURLAndWait(browser(), GetInstallableAppURL());
  test::InstallPwaForCurrentUrl(browser());

  // Avoid any interference if active browser was changed by PWA install.
  BrowserWindowInterface* const new_browser =
      NavigateInNewWindowAndAwaitInstallabilityCheck(GetInstallableAppURL());

  EXPECT_EQ(GetAppMenuCommandState(IDC_CREATE_SHORTCUT, new_browser), kEnabled);
  EXPECT_EQ(GetAppMenuCommandState(IDC_INSTALL_PWA, new_browser), kNotPresent);
  EXPECT_EQ(GetAppMenuCommandState(IDC_OPEN_IN_PWA_WINDOW, new_browser),
            kEnabled);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, NoOpenInAppForBrowserTabPwa) {
  GURL app_url = embedded_https_test_server().GetURL(
      "/web_apps/get_manifest.html?display_browser.json");
  webapps::AppId app_id = InstallWebAppFromPage(browser(), app_url);

  // Change display mode to open in tab.
  auto* provider = WebAppProvider::GetForTest(profile());
  provider->sync_bridge_unsafe().SetAppUserDisplayModeForTesting(
      app_id, web_app::mojom::UserDisplayMode::kBrowser);

  NavigateViaLinkClickToURLAndWait(browser(), app_url);
  EXPECT_EQ(GetAppMenuCommandState(IDC_CREATE_SHORTCUT, browser()), kEnabled);

  // Even though the app doesn't meet promotability criteria (manifest has
  // display:browser), the installation option should still show up as `Install
  // Page as App`.
  EXPECT_EQ(GetAppMenuCommandState(IDC_INSTALL_PWA, browser()), kEnabled);
  EXPECT_EQ(GetAppMenuCommandState(IDC_OPEN_IN_PWA_WINDOW, browser()),
            kNotPresent);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, CanInstallWithPolicyPwa) {
  ExternalInstallOptions options = CreateInstallOptions(GetInstallableAppURL());
  options.install_source = ExternalInstallSource::kExternalPolicy;
  ExternallyManagedAppManagerInstall(profile(), options);

  // Avoid any interference if active browser was changed by PWA install.
  BrowserWindowInterface* const new_browser =
      NavigateInNewWindowAndAwaitInstallabilityCheck(GetInstallableAppURL());

  EXPECT_EQ(GetAppMenuCommandState(IDC_CREATE_SHORTCUT, new_browser), kEnabled);
  EXPECT_EQ(GetAppMenuCommandState(IDC_INSTALL_PWA, new_browser), kNotPresent);
  EXPECT_EQ(GetAppMenuCommandState(IDC_OPEN_IN_PWA_WINDOW, new_browser),
            kEnabled);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_DetailedInstallDialog,
                       OpenDetailedInstallDialogOnlyOnce) {
  base::UserActionTester user_action_tester;
  NavigateViaLinkClickToURLAndWait(
      browser(), embedded_https_test_server().GetURL(
                     "/banners/manifest_test_page_screenshots.html"));

  WebAppTestInstallObserver observer(profile());
  // The IDC_INSTALL_PWA is executed twice, but the dialog
  // must be shown only once.
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_INSTALL_PWA));
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_INSTALL_PWA));

  EXPECT_EQ(1u, provider()
                    .command_manager()
                    .GetCommandsInstallingForWebContentsForTesting());
}

// Test that a second web app window launches with similar size to the first.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, SecondWindowSizeMatches) {
  const webapps::AppId app_id = InstallPWA(GURL(kExampleURL));
  BrowserWindowInterface* first_browser = LaunchWebAppBrowserAndWait(app_id);
  const gfx::Size first_size = first_browser->GetWindow()->GetBounds().size();
  BrowserWindowInterface* second_browser = LaunchWebAppBrowserAndWait(app_id);
  const gfx::Size second_size = second_browser->GetWindow()->GetBounds().size();
  constexpr int kTolerance = 50;  // Empirically derived, should be reduced.
  EXPECT_LT(std::abs(first_size.width() - second_size.width()), kTolerance);
  EXPECT_LT(std::abs(first_size.height() - second_size.height()), kTolerance);
}

// Test that a second web app window launches with bounds offset from the first.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, SecondWindowOffset) {
  const webapps::AppId app_id = InstallPWA(GURL(kExampleURL));
  BrowserWindowInterface* first_browser = LaunchWebAppBrowserAndWait(app_id);
  BrowserWindowInterface* second_browser = LaunchWebAppBrowserAndWait(app_id);
  EXPECT_NE(first_browser->GetWindow()->GetBounds().OffsetFromOrigin(),
            second_browser->GetWindow()->GetBounds().OffsetFromOrigin());
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, SetBounds) {
  const webapps::AppId app_id = InstallPWA(GURL(kExampleURL));
  BrowserWindowInterface* browser = LaunchWebAppBrowserAndWait(app_id);
  ui::BaseWindow* window = browser->GetWindow();
  const gfx::Rect bounds = gfx::Rect(50, 50, 550, 500);
  ui_test_utils::SetAndWaitForBounds(*browser, bounds);
  // Expect that the window bounds roughly match the requested bounds.
  EXPECT_TRUE(WaitForBounds(window, bounds))
      << window->GetBounds().ToString() << " != " << bounds.ToString();
}

// Test that offsets for newly launched web app windows are clamped on-screen.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, WindowOffsetsClampedToScreen) {
  const webapps::AppId app_id = InstallPWA(GURL(kExampleURL));
  BrowserWindowInterface* browser = LaunchWebAppBrowserAndWait(app_id);
  ui::BaseWindow* window = browser->GetWindow();
  gfx::Rect bounds = display::Screen::Get()->GetPrimaryDisplay().work_area();
  // Make the window fill the display, so subsequent new windows quickly hit the
  // edge of the screen when offset.
  ui_test_utils::SetAndWaitForBounds(*browser, bounds);
  ASSERT_TRUE(WaitForBounds(window, bounds))
      << window->GetBounds().ToString() << " != " << bounds.ToString();

  // Open windows until they yield bounds that match the prior window's bounds,
  // which happens if windows start stacking at the bottom right of the screen.
  bool bounds_match = false;
  std::vector<ui::BaseWindow*> windows = {window};
  while (windows.size() < 10 && !bounds_match) {
    window = LaunchWebAppBrowserAndWait(app_id)->GetWindow();
    bounds_match |= CheckForBounds(window, windows.back()->GetBounds());
    windows.push_back(window);
  }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
  // On-screen clamping is not strictly enforced on these platforms.
  GTEST_SKIP() << "Skipping bounds stacking check on incompatible platforms";
#endif

  EXPECT_TRUE(bounds_match)
      << windows.back()->GetBounds().ToString()
      << " != " << (*std::prev(windows.end(), 2))->GetBounds().ToString();
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       CannotUninstallPolicyWebAppAfterUserInstall) {
  GURL install_url = GetInstallableAppURL();
  ExternalInstallOptions options = CreateInstallOptions(install_url);
  options.install_source = ExternalInstallSource::kExternalPolicy;
  ExternallyManagedAppManagerInstall(profile(), options);

  auto* provider = WebAppProvider::GetForTest(browser()->GetProfile());
  webapps::AppId app_id =
      provider->registrar_unsafe().LookupExternalAppId(install_url).value();

  EXPECT_FALSE(provider->registrar_unsafe().CanUserUninstallWebApp(app_id));

  InstallWebAppFromPage(browser(), install_url);

  // Performing a user install on the page should not override the "policy"
  // install source.
  EXPECT_FALSE(provider->registrar_unsafe().CanUserUninstallWebApp(app_id));
  const WebApp& web_app = *provider->registrar_unsafe().GetAppById(app_id);
  EXPECT_TRUE(web_app.GetSources().Has(WebAppManagement::kUserInstalled));
  EXPECT_TRUE(web_app.IsPolicyInstalledApp());
}

// Tests that the command for OpenActiveTabInPwaWindow is available for secure
// pages in an app's scope.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ReparentWebAppForSecureActiveTab) {
  const GURL app_url = GetSecureAppURL();
  InstallPWA(app_url);

  EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), app_url));
  content::WebContents* tab_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_EQ(tab_contents->GetLastCommittedURL(), app_url);

  EXPECT_EQ(GetAppMenuCommandState(IDC_OPEN_IN_PWA_WINDOW, browser()),
            kEnabled);
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ShortcutIconCorrectColor) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  EXPECT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_https_test_server().GetURL(
          "/banners/manifest_test_page.html?manifest=manifest_one_icon.json")));

  // Wait for OS hooks and installation to complete and the app to launch.
  base::RunLoop run_loop_install;
  WebAppInstallManagerObserverAdapter observer(profile());
  observer.SetWebAppInstalledWithOsHooksDelegate(
      base::BindLambdaForTesting([&](const webapps::AppId& installed_app_id) {
        run_loop_install.Quit();
      }));
  content::CreateAndLoadWebContentsObserver app_loaded_observer;
  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  run_loop_install.Run();
  app_loaded_observer.Wait();

  base::FilePath shortcut_path;
  auto* provider = WebAppProvider::GetForTest(profile());
  std::vector<SkColor> expected_pixel_colors = {SkColorSetRGB(92, 92, 92)};
  std::optional<SkColor> icon_pixel_color;
#if BUILDFLAG(IS_MAC)
  icon_pixel_color = os_integration_override().GetShortcutIconTopLeftColor(
      profile(), os_integration_override().chrome_apps_folder(), app_id,
      provider->registrar_unsafe().GetAppShortName(app_id));
#elif BUILDFLAG(IS_WIN)
  icon_pixel_color = os_integration_override().GetShortcutIconTopLeftColor(
      profile(), os_integration_override().application_menu(), app_id,
      provider->registrar_unsafe().GetAppShortName(app_id));
  expected_pixel_colors.push_back(SkColorSetRGB(91, 91, 91));
  expected_pixel_colors.push_back(SkColorSetRGB(90, 90, 90));
#endif
  EXPECT_TRUE(icon_pixel_color.has_value());
  EXPECT_THAT(expected_pixel_colors,
              testing::Contains(icon_pixel_color.value()))
      << "Actual color (RGB) is: "
      << color_utils::SkColorToRgbString(icon_pixel_color.value());

  base::test::TestFuture<webapps::UninstallResultCode> future;
  provider->scheduler().RemoveUserUninstallableManagements(
      app_id, webapps::WebappUninstallSource::kAppMenu, future.GetCallback());
  EXPECT_TRUE(UninstallSucceeded(future.Get()));
}
#endif

#if BUILDFLAG(IS_WIN)

struct ShortcutsMenuItem {
 public:
  ShortcutsMenuItem() : command_line(base::CommandLine::NO_PROGRAM) {}

  // The string to be displayed in a shortcut menu item.
  std::u16string title;

  // Used for storing and appending command-line arguments.
  base::CommandLine command_line;

  // The absolute path to an icon to be displayed in a shortcut menu item.
  base::FilePath icon_path;
};

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_ShortcutMenu, ShortcutsMenuSuccess) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  NavigateViaLinkClickToURLAndWait(
      browser(),
      embedded_https_test_server().GetURL(
          "/banners/"
          "manifest_test_page.html?manifest=manifest_with_shortcuts.json"));

  std::vector<ShortcutsMenuItem> shortcuts_menu_items;

  auto SaveJumpList = base::BindLambdaForTesting(
      [&](std::wstring,
          const std::vector<scoped_refptr<ShellLinkItem>>& link_items) -> bool {
        for (auto& shell_item : link_items) {
          ShortcutsMenuItem item;
          item.title = shell_item->title();
          item.icon_path = shell_item->icon_path();
          item.command_line = *shell_item->GetCommandLine();
          shortcuts_menu_items.push_back(item);
        }
        return true;
      });

  SetUpdateJumpListForTesting(SaveJumpList);

  // Wait for OS hooks and installation to complete and the app to launch.
  base::HistogramTester tester;
  base::RunLoop run_loop_install;
  WebAppInstallManagerObserverAdapter observer(profile());
  observer.SetWebAppInstalledWithOsHooksDelegate(
      base::BindLambdaForTesting([&](const webapps::AppId& installed_app_id) {
        EXPECT_THAT(
            tester.GetAllSamples("WebApp.ShortcutsMenuRegistration.Result"),
            BucketsAre(base::Bucket(true, 1)));
        run_loop_install.Quit();
      }));
  content::CreateAndLoadWebContentsObserver app_loaded_observer;
  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  run_loop_install.Run();
  app_loaded_observer.Wait();

  EXPECT_EQ(2U, shortcuts_menu_items.size());
  EXPECT_EQ(u"shortcut1", shortcuts_menu_items[0].title);
  EXPECT_EQ(u"shortcut2", shortcuts_menu_items[1].title);
  EXPECT_TRUE(base::PathExists(shortcuts_menu_items[0].icon_path));
  EXPECT_TRUE(base::PathExists(shortcuts_menu_items[1].icon_path));
  EXPECT_EQ(app_id, shortcuts_menu_items[0].command_line.GetSwitchValueASCII(
                        switches::kAppId));
  EXPECT_EQ(app_id, shortcuts_menu_items[1].command_line.GetSwitchValueASCII(
                        switches::kAppId));
  EXPECT_NE(
      std::string::npos,
      shortcuts_menu_items[0]
          .command_line
          .GetSwitchValueASCII(switches::kAppLaunchUrlForShortcutsMenuItem)
          .find("/banners/launch_url1"));
  EXPECT_NE(
      std::string::npos,
      shortcuts_menu_items[1]
          .command_line
          .GetSwitchValueASCII(switches::kAppLaunchUrlForShortcutsMenuItem)
          .find("/banners/launch_url2"));

  base::test::TestFuture<webapps::UninstallResultCode> future;
  provider().scheduler().RemoveUserUninstallableManagements(
      app_id, webapps::WebappUninstallSource::kAppMenu, future.GetCallback());
  EXPECT_TRUE(UninstallSucceeded(future.Get()));
  EXPECT_THAT(tester.GetAllSamples("WebApp.ShortcutsMenuUnregistered.Result"),
              BucketsAre(base::Bucket(true, 1)));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_ShortcutMenu,
                       ShortcutsMenuRegistrationWithNoShortcuts) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  NavigateViaLinkClickToURLAndWait(
      browser(), embedded_https_test_server().GetURL(
                     "/banners/"
                     "manifest_test_page.html?manifest=manifest.json"));

  std::vector<ShortcutsMenuItem> shortcuts_menu_items;

  auto SaveJumpList = base::BindLambdaForTesting(
      [&](std::wstring,
          const std::vector<scoped_refptr<ShellLinkItem>>& link_items) -> bool {
        for (auto& shell_item : link_items) {
          ShortcutsMenuItem item;
          item.title = shell_item->title();
          item.icon_path = shell_item->icon_path();
          item.command_line = *shell_item->GetCommandLine();
          shortcuts_menu_items.push_back(item);
        }
        return true;
      });

  SetUpdateJumpListForTesting(SaveJumpList);

  // Wait for OS hooks and installation to complete and the app to launch.
  base::HistogramTester tester;
  base::RunLoop run_loop_install;
  WebAppInstallManagerObserverAdapter observer(profile());
  observer.SetWebAppInstalledWithOsHooksDelegate(
      base::BindLambdaForTesting([&](const webapps::AppId& installed_app_id) {
        // Verify that since the shortcuts menu items are not registered,
        // none of the buckets are filled.
        EXPECT_THAT(
            tester.GetAllSamples("WebApp.ShortcutsMenuRegistered.Result"),
            BucketsAre(base::Bucket(true, 0), base::Bucket(false, 0)));
        run_loop_install.Quit();
      }));
  content::CreateAndLoadWebContentsObserver app_loaded_observer;
  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  run_loop_install.Run();
  app_loaded_observer.Wait();

  // No shortcuts should be read.
  EXPECT_TRUE(shortcuts_menu_items.empty());

  base::test::TestFuture<webapps::UninstallResultCode> future;
  provider().scheduler().RemoveUserUninstallableManagements(
      app_id, webapps::WebappUninstallSource::kAppMenu, future.GetCallback());
  EXPECT_TRUE(UninstallSucceeded(future.Get()));
  EXPECT_THAT(tester.GetAllSamples("WebApp.ShortcutsMenuUnregistered.Result"),
              BucketsAre(base::Bucket(true, 0), base::Bucket(false, 0)));
}

#endif

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, WebAppCreateAndDeleteShortcut) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  auto* provider = WebAppProvider::GetForTest(profile());

  NavigateViaLinkClickToURLAndWait(browser(), GetInstallableAppURL());

  // Wait for OS hooks and installation to complete and the app to launch.
  base::RunLoop run_loop_install;
  WebAppInstallManagerObserverAdapter observer(profile());
  observer.SetWebAppInstalledWithOsHooksDelegate(
      base::BindLambdaForTesting([&](const webapps::AppId& installed_app_id) {
        run_loop_install.Quit();
      }));
  content::CreateAndLoadWebContentsObserver app_loaded_observer;
  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  run_loop_install.Run();
  app_loaded_observer.Wait();

  EXPECT_TRUE(provider->registrar_unsafe().AppMatches(
      app_id, WebAppFilter::InstalledInOperatingSystemForTesting()));
  EXPECT_EQ(provider->registrar_unsafe().GetAppShortName(app_id),
            GetInstallableAppName());

  EXPECT_TRUE(os_integration_override().IsShortcutCreated(
      profile(), app_id, provider->registrar_unsafe().GetAppShortName(app_id)));

  // Uninstall the web app
  base::test::TestFuture<webapps::UninstallResultCode> future;
  provider->scheduler().RemoveUserUninstallableManagements(
      app_id, webapps::WebappUninstallSource::kAppMenu, future.GetCallback());
  EXPECT_TRUE(UninstallSucceeded(future.Get()));

#if BUILDFLAG(IS_WIN)
  base::FilePath desktop_shortcut_path =
      os_integration_override().GetShortcutPath(
          profile(), os_integration_override().desktop(), app_id,
          provider->registrar_unsafe().GetAppShortName(app_id));
  base::FilePath app_menu_shortcut_path =
      os_integration_override().GetShortcutPath(
          profile(), os_integration_override().application_menu(), app_id,
          provider->registrar_unsafe().GetAppShortName(app_id));
  EXPECT_FALSE(base::PathExists(desktop_shortcut_path));
  EXPECT_FALSE(base::PathExists(app_menu_shortcut_path));
#elif BUILDFLAG(IS_MAC)
  base::FilePath app_shortcut_path = os_integration_override().GetShortcutPath(
      profile(), os_integration_override().chrome_apps_folder(), app_id,
      provider->registrar_unsafe().GetAppShortName(app_id));
  EXPECT_FALSE(base::PathExists(app_shortcut_path));
#elif BUILDFLAG(IS_LINUX)
  base::FilePath desktop_shortcut_path =
      os_integration_override().GetShortcutPath(
          profile(), os_integration_override().desktop(), app_id,
          provider->registrar_unsafe().GetAppShortName(app_id));
  EXPECT_FALSE(base::PathExists(desktop_shortcut_path));
#endif
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, RunOnOsLoginMetrics) {
  GURL pwa_url("https://test-app.com");

  base::ScopedAllowBlockingForTesting allow_blocking;

  auto* provider = WebAppProvider::GetForTest(profile());
  const webapps::AppId& app_id = InstallPWA(pwa_url);

  EXPECT_TRUE(provider->registrar_unsafe().AppMatches(
      app_id, WebAppFilter::InstalledInOperatingSystemForTesting()));

  base::HistogramTester tester;
  base::RunLoop run_loop;
  provider->scheduler().SetRunOnOsLoginMode(
      app_id, RunOnOsLoginMode::kWindowed, base::BindLambdaForTesting([&]() {
        // Unregister happens before register.
        EXPECT_THAT(
            tester.GetAllSamples("WebApp.RunOnOsLogin.Unregistration.Result"),
            BucketsAre(base::Bucket(true, 1)));
        EXPECT_THAT(
            tester.GetAllSamples("WebApp.RunOnOsLogin.Registration.Result"),
            BucketsAre(base::Bucket(true, 1)));
        run_loop.Quit();
      }));
  run_loop.Run();
  EXPECT_TRUE(os_integration_override().IsRunOnOsLoginEnabled(
      profile(), app_id, provider->registrar_unsafe().GetAppShortName(app_id)));

  test::UninstallAllWebApps(profile());
  EXPECT_FALSE(os_integration_override().IsRunOnOsLoginEnabled(
      profile(), app_id, provider->registrar_unsafe().GetAppShortName(app_id)));
  EXPECT_THAT(tester.GetAllSamples("WebApp.RunOnOsLogin.Unregistration.Result"),
              BucketsAre(base::Bucket(true, 2)));
}
#endif

// Tests that reparenting the last browser tab doesn't close the browser window.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ReparentLastBrowserTab) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), app_url));

  BrowserWindowInterface* const app_browser =
      ReparentWebAppForActiveTab(browser());
  ASSERT_EQ(AppBrowserController::From(app_browser)->app_id(), app_id);

  ASSERT_TRUE(IsBrowserOpen(browser()));
  EXPECT_EQ(browser()->tab_strip_model()->count(), 1);
}

// Tests that omnibox state is cleared when reparenting a tab to a PWA window.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ReparentWebAppClearsOmniboxState) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), app_url));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  // Simulate omnibox state being stored on the WebContents.
  web_contents->SetUserData(OmniboxTabHelper::kOmniboxStateKey,
                            std::make_unique<base::SupportsUserData::Data>());
  ASSERT_NE(web_contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey),
            nullptr);

  BrowserWindowInterface* const app_browser =
      ReparentWebAppForActiveTab(browser());
  ASSERT_EQ(AppBrowserController::From(app_browser)->app_id(), app_id);

  // Verify the omnibox state was cleared during reparenting.
  EXPECT_EQ(web_contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey),
            nullptr);
}

using WebAppBrowserTestUpdateShortcutResult = WebAppBrowserTest;

IN_PROC_BROWSER_TEST_F(WebAppBrowserTestUpdateShortcutResult, UpdateShortcut) {
  NavigateViaLinkClickToURLAndWait(browser(), GetInstallableAppURL());

  WebAppProvider* provider = WebAppProvider::GetForTest(profile());

  base::test::TestFuture<const webapps::AppId&, webapps::InstallResultCode>
      install_future;
  provider->scheduler().FetchManifestAndInstall(
      webapps::WebappInstallSource::OMNIBOX_INSTALL_ICON,
      browser()->tab_strip_model()->GetActiveWebContents()->GetWeakPtr(),
      base::BindOnce(test::TestAcceptDialogCallback),
      install_future.GetCallback(), FallbackBehavior::kCraftedManifestOnly);

  const webapps::AppId& app_id = install_future.Get<0>();
  provider->command_manager().AwaitAllCommandsCompleteForTesting();
  EXPECT_EQ(provider->registrar_unsafe().GetAppShortName(app_id),
            GetInstallableAppName());

  {
    ScopedRegistryUpdate update = provider->sync_bridge_unsafe().BeginUpdate();
    update->UpdateApp(app_id)->SetName("test_app_2");
  }

  base::HistogramTester tester;
  base::test::TestFuture<void> test_future;
  provider->os_integration_manager().Synchronize(app_id,
                                                 test_future.GetCallback());
  ASSERT_TRUE(test_future.Wait());
  EXPECT_THAT(tester.GetAllSamples("WebApp.Shortcuts.Update.Result"),
              BucketsAre(base::Bucket(true, 1)));

  base::test::TestFuture<std::unique_ptr<ShortcutInfo>> shortcut_future;
  provider->os_integration_manager().GetShortcutInfoForAppFromRegistrar(
      app_id, shortcut_future.GetCallback());
  auto shortcut_info = shortcut_future.Take();
  EXPECT_NE(shortcut_info, nullptr);
  EXPECT_EQ(shortcut_info->title, u"test_app_2");

  test::UninstallAllWebApps(profile());
  EXPECT_FALSE(
      provider->registrar_unsafe().GetInstallState(app_id).has_value());
}

// Tests that reparenting a display: browser app tab results in a minimal-ui
// app window.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ReparentDisplayBrowserApp) {
  const GURL app_url = GetSecureAppURL();
  auto web_app_info = WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
  web_app_info->scope = app_url.GetWithoutFilename();
  web_app_info->display_mode = DisplayMode::kBrowser;
  web_app_info->user_display_mode = mojom::UserDisplayMode::kStandalone;
  web_app_info->title = u"A Non installable App";
  const webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  base::HistogramTester tester;
  EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), app_url));
  content::WebContents* tab_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_EQ(tab_contents->GetLastCommittedURL(), app_url);

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  EXPECT_EQ(GetAppMenuCommandState(IDC_OPEN_IN_PWA_WINDOW, browser()),
            kEnabled);
  EXPECT_TRUE(chrome::ExecuteCommand(browser(), IDC_OPEN_IN_PWA_WINDOW));
  ui_test_utils::WaitForBrowserSetLastActive(browser_created_observer.Wait());

  BrowserWindowInterface* const app_browser =
      GetLastActiveBrowserWindowInterfaceWithAnyProfile();
  ASSERT_EQ(AppBrowserController::From(app_browser)->app_id(), app_id);
  EXPECT_TRUE(AppBrowserController::From(app_browser)->HasMinimalUiButtons());

  auto* provider = WebAppProvider::GetForTest(profile());
  EXPECT_EQ(provider->registrar_unsafe().GetAppUserDisplayMode(app_id),
            mojom::UserDisplayMode::kStandalone);
  EXPECT_EQ(provider->registrar_unsafe().GetAppEffectiveDisplayMode(app_id),
            DisplayMode::kMinimalUi);
  provider->command_manager().AwaitAllCommandsCompleteForTesting();
  EXPECT_TRUE(
      provider->registrar_unsafe().GetAppLastLaunchTime(app_id).has_value());
  tester.ExpectUniqueSample("WebApp.LaunchContainer",
                            apps::LaunchContainer::kLaunchContainerWindow, 1);
  tester.ExpectUniqueSample("WebApp.LaunchSource",
                            apps::LaunchSource::kFromReparenting, 1);
}

// Tests that the manifest name of the current installable site is used in the
// installation menu text.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, InstallToShelfContainsAppName) {
  EXPECT_TRUE(
      NavigateAndAwaitInstallabilityCheck(browser(), GetInstallableAppURL()));

  auto app_menu_model = std::make_unique<AppMenuModel>(nullptr, browser());
  app_menu_model->Init();
  ui::MenuModel* model = app_menu_model.get();
  size_t index = 0;
  EXPECT_TRUE(app_menu_model->GetModelAndIndexForCommandId(IDC_INSTALL_PWA,
                                                           &model, &index));

  // PWA install entry is in the Save and Share submenu in CR2023.
  ui::MenuModel* save_and_share_submenu = app_menu_model.get();
  size_t save_and_share_index = 0;
  EXPECT_TRUE(app_menu_model->GetModelAndIndexForCommandId(
      AppMenuModel::kSaveAndShareMenuPlaceholder, &save_and_share_submenu,
      &save_and_share_index));
  save_and_share_submenu =
      save_and_share_submenu->GetSubmenuModelAt(save_and_share_index);
  EXPECT_EQ(save_and_share_submenu, model);

  const std::u16string label = model->GetLabelAt(index);
  EXPECT_NE(std::u16string::npos, label.find(u"Manifest test"));
}

// Check that no assertions are hit when showing a permission request bubble.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, PermissionBubble) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);

  content::RenderFrameHost* const render_frame_host =
      app_browser->GetTabStripModel()
          ->GetActiveWebContents()
          ->GetPrimaryMainFrame();
  EXPECT_TRUE(content::ExecJs(
      render_frame_host,
      "navigator.geolocation.getCurrentPosition(function(){});"));
}

using WebAppBrowserTest_PrefixInTitle = WebAppBrowserTest;

// Ensure that web app windows don't duplicate the app name in the title, when
// the page's title already starts with the app name.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_PrefixInTitle, PrefixExistsInTitle) {
  const GURL app_url = embedded_https_test_server().GetURL(
      "app.com", "/web_apps/title_appname_prefix.html");
  const std::u16string app_title = u"A Web App";

  auto web_app_info = WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
  web_app_info->scope = app_url.GetWithoutFilename();
  web_app_info->title = app_title;
  const webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);
  content::WebContents* const web_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  // The window title should not repeat "A Web App".
  EXPECT_EQ(u"A Web App - funny cat video",
            WindowMetadataController::From(app_browser)
                ->GetWindowTitleForCurrentTab(false));
}

// Ensure that web app windows with blank titles don't display the URL as a
// default window title.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_PrefixInTitle,
                       WebAppWindowTitleForEmptyAndSimpleWebContentTitles) {
  // Ensure web app windows show the expected title when the contents have an
  // empty or simple title.
  const GURL app_url =
      embedded_https_test_server().GetURL("app.site.test", "/empty.html");
  const std::u16string app_title = u"A Web App";
  auto web_app_info = WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
  web_app_info->scope = app_url.GetWithoutFilename();
  web_app_info->title = app_title;
  const webapps::AppId app_id = InstallWebApp(std::move(web_app_info));
  BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);
  content::WebContents* const web_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));
  EXPECT_EQ(app_title, WindowMetadataController::From(app_browser)
                           ->GetWindowTitleForCurrentTab(false));
  NavigateViaLinkClickToURLAndWait(
      app_browser,
      embedded_https_test_server().GetURL("app.site.test", "/simple.html"));
  EXPECT_EQ(app_title, WindowMetadataController::From(app_browser)
                           ->GetWindowTitleForCurrentTab(false));
}

// Ensure that web app windows display the app title instead of the page
// title when off scope.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_PrefixInTitle,
                       OffScopeUrlsDisplayAppTitle) {
  const GURL app_url = GetSecureAppURL();
  const std::u16string app_title = u"A Web App";

  auto web_app_info = WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
  web_app_info->scope = app_url.GetWithoutFilename();
  web_app_info->title = app_title;
  const webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);
  content::WebContents* const web_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  // When we are within scope, show the app title if there is only one window.
  EXPECT_EQ(app_title, WindowMetadataController::From(app_browser)
                           ->GetWindowTitleForCurrentTab(false));
  NavigateViaLinkClickToURLAndWait(
      app_browser,
      embedded_https_test_server().GetURL("app.site.test", "/simple.html"));

  // When we are off scope, show the app title.
  EXPECT_EQ(app_title, WindowMetadataController::From(app_browser)
                           ->GetWindowTitleForCurrentTab(false));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_PrefixInTitle,
                       MultipleAppWindowTitleTest) {
  const GURL app_url = GetSecureAppURL();
  const std::u16string app_title = u"A Web App";

  auto web_app_info = WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
  web_app_info->scope = app_url.GetWithEmptyPath();
  web_app_info->title = app_title;
  const webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  BrowserWindowInterface* const first_app_browser = LaunchWebAppBrowser(app_id);
  content::WebContents* const first_web_contents =
      first_app_browser->GetTabStripModel()->GetActiveWebContents();
  EXPECT_TRUE(content::WaitForLoadStop(first_web_contents));

  // When there is only one window, the title should be the app name.
  EXPECT_EQ(app_title, WindowMetadataController::From(first_app_browser)
                           ->GetWindowTitleForCurrentTab(false));

  BrowserWindowInterface* const second_app_browser =
      LaunchWebAppBrowser(app_id);
  content::WebContents* const second_web_contents =
      second_app_browser->GetTabStripModel()->GetActiveWebContents();
  EXPECT_TRUE(content::WaitForLoadStop(second_web_contents));

  // With two windows, the title should include the page title to differentiate
  // them.
  EXPECT_EQ(u"A Web App - Google",
            WindowMetadataController::From(second_app_browser)
                ->GetWindowTitleForCurrentTab(false));

  // Navigate the first window to trigger a title update and check its title.
  NavigateViaLinkClickToURLAndWait(
      first_app_browser,
      embedded_https_test_server().GetURL("app.com", "/simple.html"));
  EXPECT_EQ(u"A Web App - OK", WindowMetadataController::From(first_app_browser)
                                   ->GetWindowTitleForCurrentTab(false));

  // Close the second window and navigate the first window to verify it reverts
  // to showing only the app title.
  CloseAndWait(second_app_browser);
  NavigateViaLinkClickToURLAndWait(first_app_browser, app_url);
  EXPECT_EQ(app_title, WindowMetadataController::From(first_app_browser)
                           ->GetWindowTitleForCurrentTab(false));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_Tabbed,
                       TabbedAppSingleWindowTitleTest) {
  const GURL app_url = GetSecureAppURL();
  const std::u16string app_title = u"A Web App";

  auto web_app_info = WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
  web_app_info->scope = app_url.GetWithoutFilename();
  web_app_info->title = app_title;
  web_app_info->display_mode = DisplayMode::kStandalone;
  web_app_info->user_display_mode = mojom::UserDisplayMode::kStandalone;
  web_app_info->display_override.push_back(
      DisplayOverride::Create(DisplayMode::kTabbed));
  const webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);
  content::WebContents* const web_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));
  EXPECT_TRUE(
      web_app::AppBrowserController::From(app_browser)->has_tab_strip());

  // Tabbed web apps should still include the active tab's page title even when
  // only a single window is open.
  EXPECT_EQ(u"A Web App - Google", WindowMetadataController::From(app_browser)
                                       ->GetWindowTitleForCurrentTab(false));
}

// Ensure that web app windows display the app title instead of the page
// title when using http.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, InScopeHttpUrlsDisplayAppTitle) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL app_url =
      embedded_test_server()->GetURL("app.site.test", "/simple.html");
  const std::u16string app_title = u"A Web App";

  auto web_app_info = WebAppInstallInfo::CreateWithStartUrlForTesting(app_url);
  web_app_info->title = app_title;
  const webapps::AppId app_id = InstallWebApp(std::move(web_app_info));

  BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);
  content::WebContents* const web_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  // The page title is "OK" but the page is being served over HTTP, so the app
  // title should be used instead.
  EXPECT_EQ(app_title, WindowMetadataController::From(app_browser)
                           ->GetWindowTitleForCurrentTab(false));
}

// WebApps should have origin text.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, OriginTextRemoved) {
  const GURL app_url = GetInstallableAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);
  EXPECT_TRUE(web_app::AppBrowserController::From(app_browser)
                  ->HasTitlebarAppOriginText());
}

// Check that a subframe on a regular web page can navigate to a URL that
// redirects to a web app.  https://crbug.com/41319247.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, SubframeRedirectsToWebApp) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Set up a web app which covers app.com URLs.
  GURL app_url = embedded_test_server()->GetURL("app.com", "/title1.html");
  InstallPWA(app_url);

  // Navigate a regular tab to a page with a subframe.
  const GURL url = embedded_test_server()->GetURL("foo.com", "/iframe.html");
  content::WebContents* const tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  NavigateViaLinkClickToURLAndWait(browser(), url);

  // Navigate the subframe to a URL that redirects to a URL in the web app's
  // web extent.
  const GURL redirect_url = embedded_test_server()->GetURL(
      "bar.com", "/server-redirect?" + app_url.spec());
  EXPECT_TRUE(NavigateIframeToURL(tab, "test", redirect_url));

  // Ensure that the frame navigated successfully and that it has correct
  // content.
  content::RenderFrameHost* const subframe =
      content::ChildFrameAt(tab->GetPrimaryMainFrame(), 0);
  EXPECT_EQ(app_url, subframe->GetLastCommittedURL());
  EXPECT_EQ(
      "This page has no title.",
      EvalJs(subframe, "document.body.innerText.trim();").ExtractString());
}

#if BUILDFLAG(IS_MAC)
// TODO(crbug.com/402249843): Flaky on Mac. Debug and re-enable.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, DISABLED_NewAppWindow) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);

  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 2U);

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  EXPECT_TRUE(chrome::ExecuteCommand(app_browser, IDC_NEW_WINDOW));
  BrowserWindowInterface* const new_browser = browser_created_observer.Wait();

  EXPECT_EQ(new_browser, GetLastActiveBrowserWindowInterfaceWithAnyProfile());
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 3U);
  EXPECT_NE(new_browser, browser());
  EXPECT_NE(new_browser, app_browser);
  EXPECT_EQ(new_browser->GetType(), BrowserWindowInterface::Type::TYPE_APP);
  EXPECT_EQ(AppBrowserController::From(new_browser)->app_id(), app_id);

  WebAppProvider::GetForTest(profile())
      ->sync_bridge_unsafe()
      .SetAppUserDisplayModeForTesting(
          app_id, web_app::mojom::UserDisplayMode::kBrowser);
  EXPECT_EQ(browser()->tab_strip_model()->count(), 1);

  ui_test_utils::AllBrowserTabAddedWaiter tab_waiter;
  EXPECT_TRUE(chrome::ExecuteCommand(app_browser, IDC_NEW_WINDOW));
  content::WebContents* new_tab = tab_waiter.Wait();

  ASSERT_TRUE(new_tab);
  EXPECT_EQ(GetLastActiveBrowserWindowInterfaceWithAnyProfile(), browser());
  EXPECT_EQ(browser()->tab_strip_model()->count(), 2);
  EXPECT_EQ(new_tab, browser()->tab_strip_model()->GetActiveWebContents());
  EXPECT_EQ(new_tab->GetVisibleURL(), app_url);
}

#endif

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, PopupLocationBar) {
#if BUILDFLAG(IS_MAC)
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen;
#endif
  const GURL app_url = GetSecureAppURL();
  const GURL in_scope = embedded_https_test_server().GetURL(
      "app.com", "/ssl/page_with_subresource.html");
  const webapps::AppId app_id = InstallPWA(app_url);

  BrowserWindowCreateParams params = web_app::CreateParamsForApp(
      app_id,
      /*is_popup=*/true,
      /*trusted_source=*/true, /*window_bounds=*/gfx::Rect(), profile(),
      /*user_gesture=*/true);
  BrowserWindowInterface* popup_browser =
      web_app::CreateWebAppWindowMaybeWithHomeTab(app_id, std::move(params));
  popup_browser->GetWindow()->Show();
  ui_test_utils::WaitUntilBrowserBecomeActive(popup_browser);

  EXPECT_TRUE(
      WindowFeatureController::From(popup_browser)
          ->CanSupportWindowFeature(
              WindowFeatureController::WindowFeature::kFeatureLocationBar));
  EXPECT_TRUE(
      WindowFeatureController::From(popup_browser)
          ->SupportsWindowFeature(
              WindowFeatureController::WindowFeature::kFeatureLocationBar));

  ui_test_utils::ToggleFullscreenModeAndWait(popup_browser);

  EXPECT_TRUE(
      WindowFeatureController::From(popup_browser)
          ->CanSupportWindowFeature(
              WindowFeatureController::WindowFeature::kFeatureLocationBar));
}

// Make sure chrome://web-app-internals page loads fine.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, WebAppInternalsPage) {
  // Loads with no web app.
  NavigateViaLinkClickToURLAndWait(browser(),
                                   GURL("chrome://web-app-internals"));

  const GURL app_url = GetSecureAppURL();
  InstallPWA(app_url);
  // Loads with one web app.
  NavigateViaLinkClickToURLAndWait(browser(),
                                   GURL("chrome://web-app-internals"));

  // Install a non-promotable web app.
  NavigateViaLinkClickToURLAndWait(browser(),
                                   embedded_https_test_server().GetURL(
                                       "/banners/no_manifest_test_page.html"));

  // Install as DIY App.
  base::AutoReset<InstallDialogTestResponse> auto_accept =
      SetPwaInstallationAutoRespondForTesting(
          InstallDialogTestResponse::kAcceptAndLaunch);
  WebAppTestInstallObserver observer(profile());
  observer.BeginListening();
  CHECK(chrome::ExecuteCommand(browser(), IDC_INSTALL_PWA));
  observer.Wait();

  // Loads with two apps.
  NavigateViaLinkClickToURLAndWait(browser(),
                                   GURL("chrome://web-app-internals"));
}

// TODO(crbug.com/583956316): Re-enable this flaky test.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       DISABLED_BrowserDisplayNotInstallable) {
  GURL url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_display_browser.json");
  NavigateAndAwaitInstallabilityCheck(browser(), url);

  EXPECT_EQ(GetAppMenuCommandState(IDC_INSTALL_PWA, browser()), kEnabled);

  // Install as DIY App.
  base::AutoReset<InstallDialogTestResponse> auto_accept =
      SetPwaInstallationAutoRespondForTesting(
          InstallDialogTestResponse::kAcceptAndLaunch);
  WebAppTestInstallObserver observer(profile());
  observer.BeginListening();
  CHECK(chrome::ExecuteCommand(browser(), IDC_INSTALL_PWA));
  observer.Wait();

  // Navigate to this site again and install should not show up since universal
  // install is enabled.
  BrowserWindowInterface* new_browser =
      NavigateInNewWindowAndAwaitInstallabilityCheck(url);
  EXPECT_EQ(GetAppMenuCommandState(IDC_INSTALL_PWA, new_browser), kNotPresent);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, WindowControlsOverlay) {
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_window_controls_overlay.json");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  auto* provider = WebAppProvider::GetForTest(profile());

  std::vector<DisplayMode> app_display_mode_override =
      provider->registrar_unsafe().GetAppDisplayModeOverride(app_id);

  ASSERT_EQ(1u, app_display_mode_override.size());
  EXPECT_EQ(DisplayMode::kWindowControlsOverlay, app_display_mode_override[0]);

  BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);
  EXPECT_EQ(true, web_app::AppBrowserController::From(app_browser)
                      ->AppUsesWindowControlsOverlay());
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ManifestShareTarget) {
  base::HistogramTester histogram_tester;
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_with_share_targets.json");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);
  test::WaitForLoadCompleteAndMaybeManifestSeen(
      *browser()->tab_strip_model()->GetActiveWebContents());

  test::InstallPwaForCurrentUrl(browser());

  content::FetchHistogramsFromChildProcesses();
  histogram_tester.ExpectBucketCount(
      "Blink.UseCounter.WebDXFeatures",
      blink::mojom::WebDXFeature::kAppShareTargets, 1);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ManifestShortcut) {
  base::HistogramTester histogram_tester;
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_with_shortcuts.json");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  test::InstallPwaForCurrentUrl(browser());

  content::FetchHistogramsFromChildProcesses();
  histogram_tester.ExpectBucketCount("Blink.UseCounter.WebDXFeatures",
                                     blink::mojom::WebDXFeature::kAppShortcuts,
                                     1);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ManifestWithUseCounterFields) {
  WebFeatureHistogramTester web_feature_histogram_tester;
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_with_use_counter_fields.json");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  test::InstallPwaForCurrentUrl(browser());

  web_feature_histogram_tester.ExpectCounts({
      {blink::mojom::WebFeature::kWebAppManifestStartUrl, 1},
      {blink::mojom::WebFeature::kWebAppManifestIdField, 1},
      {blink::mojom::WebFeature::kWebAppManifestDisplay, 1},
      {blink::mojom::WebFeature::kWebAppManifestIcons, 1},
      {blink::mojom::WebFeature::kWebAppManifestScreenshots, 1},
      {blink::mojom::WebFeature::kWebAppManifestScope, 1},
      {blink::mojom::WebFeature::kWebAppManifestNoteTaking, 1},
      {blink::mojom::WebFeature::kWebAppManifestPrefer_Related_Applications, 1},
      {blink::mojom::WebFeature::kWebAppManifestThemeColor, 1},
      {blink::mojom::WebFeature::kWebAppManifestBackgroundColor, 1},
      {blink::mojom::WebFeature::kWebAppManifestVersion, 1},
      {blink::mojom::WebFeature::kWebAppManifestRelated_Applications, 1},
  });
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ManifestWithNoUseCounterFields) {
  base::HistogramTester histogram_tester;
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_with_no_use_counter_fields."
      "json");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  test::InstallPwaForCurrentUrl(browser());

  content::FetchHistogramsFromChildProcesses();
  histogram_tester.ExpectBucketCount(
      "Blink.UseCounter.Features",
      blink::mojom::WebFeature::kWebAppManifestStartUrl, 0);
  histogram_tester.ExpectBucketCount(
      "Blink.UseCounter.Features",
      blink::mojom::WebFeature::kWebAppManifestIdField, 0);
  histogram_tester.ExpectBucketCount(
      "Blink.UseCounter.Features",
      blink::mojom::WebFeature::kWebAppManifestScope, 0);
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ManifestWithDisplayBrowser) {
  WebFeatureHistogramTester web_feature_histogram_tester;
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_display_browser."
      "json");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  test::InstallPwaForCurrentUrl(browser());

  web_feature_histogram_tester.ExpectCounts(
      {{blink::mojom::WebFeature::kWebAppManifestDisplay, 1},
       {blink::mojom::WebFeature::kWebAppManifestDisplayBrowser, 1}});
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ManifestWithDisplayMinimalUI) {
  WebFeatureHistogramTester web_feature_histogram_tester;
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=minimal-ui."
      "json");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  test::InstallPwaForCurrentUrl(browser());

  web_feature_histogram_tester.ExpectCounts(
      {{blink::mojom::WebFeature::kWebAppManifestDisplay, 1},
       {blink::mojom::WebFeature::kWebAppManifestDisplayMinimalUI, 1}});
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ManifestWithDisplayFullscreen) {
  WebFeatureHistogramTester web_feature_histogram_tester;
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=fullscreen."
      "json");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  test::InstallPwaForCurrentUrl(browser());

  web_feature_histogram_tester.ExpectCounts(
      {{blink::mojom::WebFeature::kWebAppManifestDisplay, 1},
       {blink::mojom::WebFeature::kWebAppManifestDisplayFullscreen, 1}});
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, ManifestWithDisplayStandalone) {
  WebFeatureHistogramTester web_feature_histogram_tester;
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  test::InstallPwaForCurrentUrl(browser());

  web_feature_histogram_tester.ExpectCounts(
      {{blink::mojom::WebFeature::kWebAppManifestDisplay, 1},
       {blink::mojom::WebFeature::kWebAppManifestDisplayStandalone, 1}});
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, UnframedIgnoredForNonIsolatedPwa) {
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_unframed.json");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  auto* provider = WebAppProvider::GetForTest(profile());

  EXPECT_TRUE(
      provider->registrar_unsafe().GetAppDisplayModeOverride(app_id).empty());
  EXPECT_EQ(DisplayMode::kStandalone,
            provider->registrar_unsafe().GetAppEffectiveDisplayMode(app_id));

  BrowserWindowInterface* const app_browser = LaunchWebAppBrowser(app_id);
  EXPECT_FALSE(
      web_app::AppBrowserController::From(app_browser)->AppUsesUnframedMode());
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_Tabbed, TabbedDisplayOverride) {
  GURL test_url = embedded_https_test_server().GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_tabbed_display_override.json");
  NavigateViaLinkClickToURLAndWait(browser(), test_url);

  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  auto* provider = WebAppProvider::GetForTest(profile());

  std::vector<DisplayMode> app_display_mode_override =
      provider->registrar_unsafe().GetAppDisplayModeOverride(app_id);

  ASSERT_EQ(1u, app_display_mode_override.size());
  EXPECT_EQ(DisplayMode::kTabbed, app_display_mode_override[0]);
  EXPECT_EQ(true,
            provider->registrar_unsafe().IsTabbedWindowModeEnabled(app_id));
}

class WebAppBrowserTest_NoDestroyProfile : public WebAppBrowserTest {
 public:
  WebAppBrowserTest_NoDestroyProfile() {
    // This test only makes sense when DestroyProfileOnBrowserClose is
    // disabled.
    feature_list_.InitAndDisableFeature(
        features::kDestroyProfileOnBrowserClose);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Check that no web app is launched during shutdown.
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_NoDestroyProfile, Shutdown) {
  Profile* profile = browser()->GetProfile();
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);
  apps::AppLaunchParams params(app_id,
                               apps::LaunchContainer::kLaunchContainerWindow,
                               ui::mojom::WindowOpenDisposition::kNewWindow,
                               apps::LaunchSource::kFromTest);

  BrowserHandler handler(nullptr, std::string());
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  handler.Close();
  observer.Wait();

  web_app::WebAppProvider* provider =
      web_app::WebAppProvider::GetForLocalAppsUnchecked(profile);
  base::test::TestFuture<base::WeakPtr<BrowserWindowInterface>,
                         base::WeakPtr<content::WebContents>,
                         apps::LaunchContainer>
      future;
  provider->scheduler().LaunchAppWithCustomParams(std::move(params),
                                                  future.GetCallback());
  EXPECT_FALSE(future.template Get<1>().get());
}

using WebAppBrowserTest_ManifestId = WebAppBrowserTest;

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_ManifestId, NoManifestId) {
  NavigateViaLinkClickToURLAndWait(browser(), GetInstallableAppURL());

  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  auto* provider = WebAppProvider::GetForTest(profile());
  auto* app = provider->registrar_unsafe().GetAppById(app_id);

  EXPECT_EQ(web_app::GenerateAppId(
                /*manifest_id_path=*/std::nullopt,
                provider->registrar_unsafe().GetAppStartUrl(app_id)),
            app_id);
  EXPECT_EQ(app->start_url(), app->manifest_id().value());
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_ManifestId, ManifestIdSpecified) {
  NavigateAndAwaitInstallabilityCheck(
      browser(),
      embedded_https_test_server().GetURL(
          "/banners/manifest_test_page.html?manifest=manifest_with_id.json"));

  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  auto* provider = WebAppProvider::GetForTest(profile());
  auto* app = provider->registrar_unsafe().GetAppById(app_id);

  EXPECT_EQ(web_app::GenerateAppIdFromManifestId(app->manifest_id()), app_id);
  EXPECT_NE(web_app::GenerateAppId(/*manifest_id_path=*/std::nullopt,
                                   app->start_url()),
            app_id);
}

#if !BUILDFLAG(IS_CHROMEOS)
using WebAppBrowserTest_FileHandler = WebAppBrowserTest;

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_FileHandler, FileAssociation) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::HistogramTester tester;
  std::vector<std::string> expected_extensions{"bar", "baz", "foo", "foobar"};

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL app_url(embedded_test_server()->GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_with_file_handlers.json"));

  NavigateViaLinkClickToURLAndWait(browser(), app_url);

  // Wait for OS hooks and installation to complete.
  webapps::AppId app_id;
  {
    base::AutoReset<web_app::InstallDialogTestResponse> auto_accept =
        web_app::SetPwaInstallationAutoRespondForTesting(
            web_app::InstallDialogTestResponse::kAcceptAndLaunch);
    base::AutoReset<web_app::CreateShortcutDialogCheckState> auto_check =
        web_app::SetCreateShortcutDialogCheckStateForTesting(
            web_app::CreateShortcutDialogCheckState::kChecked);
    base::RunLoop run_loop_install;
    WebAppInstallManagerObserverAdapter observer(profile());
    observer.SetWebAppInstalledWithOsHooksDelegate(
        base::BindLambdaForTesting([&](const webapps::AppId& installed_app_id) {
          EXPECT_THAT(
              tester.GetAllSamples("WebApp.FileHandlersRegistration.Result"),
              BucketsAre(base::Bucket(true, 1)));
          run_loop_install.Quit();
        }));
    app_id = test::InstallPwaForCurrentUrl(browser());
    run_loop_install.Run();
    content::RunAllTasksUntilIdle();
  }

  for (auto extension : expected_extensions) {
    EXPECT_TRUE(os_integration_override().IsFileExtensionHandled(
        browser()->GetProfile(), app_id, "Manifest with file handlers",
        "." + extension));
  }
#if BUILDFLAG(IS_WIN)
  const std::wstring prog_id =
      GetProgIdForApp(browser()->GetProfile()->GetPath(), app_id);
  const std::vector<std::wstring> file_handler_prog_ids =
      ShellUtil::GetFileHandlerProgIdsForAppId(prog_id);
  base::flat_map<std::wstring, std::wstring> reg_key_prog_id_map;

  base::win::RegKey key;
  for (const auto& file_handler_prog_id : file_handler_prog_ids) {
    const std::vector<std::wstring> file_extensions =
        GetFileExtensionsForProgId(file_handler_prog_id);
    for (const auto& file_extension : file_extensions) {
      const std::string extension = base::WideToUTF8(file_extension.substr(1));
      EXPECT_TRUE(std::ranges::contains(expected_extensions, extension))
          << "Missing file extension: " << extension;
      const std::wstring reg_key =
          L"Software\\Classes\\" + file_extension + L"\\OpenWithProgids";
      reg_key_prog_id_map[reg_key] = file_handler_prog_id;
      ASSERT_EQ(ERROR_SUCCESS,
                key.Open(HKEY_CURRENT_USER, reg_key.data(), KEY_READ));
      EXPECT_TRUE(key.HasValue(file_handler_prog_id.data()));
    }
  }
#endif

  // Uninstall the web app
  base::test::TestFuture<webapps::UninstallResultCode> future;
  provider().scheduler().RemoveUserUninstallableManagements(
      app_id, webapps::WebappUninstallSource::kAppsPage, future.GetCallback());
  EXPECT_TRUE(UninstallSucceeded(future.Get()));
  EXPECT_THAT(tester.GetAllSamples("WebApp.FileHandlersUnregistration.Result"),
              BucketsAre(base::Bucket(true, 1)));

#if BUILDFLAG(IS_WIN)
  // Check file associations after the web app is uninstalled.
  // Check that HKCU/Software Classes/<filext>/ doesn't have the ProgId.
  for (const auto& reg_key_prog_id : reg_key_prog_id_map) {
    ASSERT_EQ(ERROR_SUCCESS, key.Open(HKEY_CURRENT_USER,
                                      reg_key_prog_id.first.data(), KEY_READ));
    EXPECT_FALSE(key.HasValue(reg_key_prog_id.second.data()));
  }
#endif
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_FileHandler,
                       UserDenyFileHandlingPermission) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  std::vector<std::string> expected_extensions{"bar", "baz", "foo", "foobar"};

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL app_url(embedded_test_server()->GetURL(
      "/banners/"
      "manifest_test_page.html?manifest=manifest_with_file_handlers.json"));

  NavigateViaLinkClickToURLAndWait(browser(), app_url);

  // Wait for OS hooks and installation to complete.
  webapps::AppId app_id;
  {
    base::AutoReset<web_app::InstallDialogTestResponse> auto_accept =
        web_app::SetPwaInstallationAutoRespondForTesting(
            web_app::InstallDialogTestResponse::kAcceptAndLaunch);
    base::AutoReset<web_app::CreateShortcutDialogCheckState> auto_check =
        web_app::SetCreateShortcutDialogCheckStateForTesting(
            web_app::CreateShortcutDialogCheckState::kChecked);
    base::RunLoop run_loop_install;
    WebAppInstallManagerObserverAdapter observer(profile());
    observer.SetWebAppInstalledWithOsHooksDelegate(
        base::BindLambdaForTesting([&](const webapps::AppId& installed_app_id) {
          run_loop_install.Quit();
        }));
    app_id = test::InstallPwaForCurrentUrl(browser());
    run_loop_install.Run();
    content::RunAllTasksUntilIdle();
  }

  auto is_handling_extension = [&](const std::string& extension) {
    return os_integration_override().IsFileExtensionHandled(
        browser()->GetProfile(), app_id, "Manifest with file handlers",
        "." + extension);
  };
  // Sanity check that the app is in fact currently handling a file type,
  // and is_handling_extension doesn't already return false.
  ASSERT_TRUE(is_handling_extension(expected_extensions[0]));

  // Simulate the user permanently denying file handling permission. Regression
  // test for crbug.com/40205010
  base::RunLoop run_loop_remove_file_handlers;
  provider().scheduler().PersistFileHandlersUserChoice(
      app_id, /*allowed=*/false, run_loop_remove_file_handlers.QuitClosure());
  run_loop_remove_file_handlers.Run();

  for (auto extension : expected_extensions) {
    while (is_handling_extension(extension)) {
      base::RunLoop delay_loop;
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE, delay_loop.QuitClosure(), base::Milliseconds(100));
      delay_loop.Run();
    }
  }
  // Uninstall the web app
  base::test::TestFuture<webapps::UninstallResultCode> future;
  provider().scheduler().RemoveUserUninstallableManagements(
      app_id, webapps::WebappUninstallSource::kAppsPage, future.GetCallback());
  EXPECT_TRUE(UninstallSucceeded(future.Get()));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, PRE_UninstallIncompleteUninstall) {
  auto* provider = WebAppProvider::GetForTest(profile());

  NavigateViaLinkClickToURLAndWait(browser(), GetInstallableAppURL());

  // Wait for OS hooks and installation to complete and the app to launch.
  base::RunLoop run_loop_install;
  WebAppInstallManagerObserverAdapter observer(profile());
  observer.SetWebAppInstalledWithOsHooksDelegate(
      base::BindLambdaForTesting([&](const webapps::AppId& installed_app_id) {
        run_loop_install.Quit();
      }));
  const webapps::AppId app_id = test::InstallPwaForCurrentUrl(browser());
  run_loop_install.Run();

  EXPECT_TRUE(provider->registrar_unsafe().AppMatches(
      app_id, WebAppFilter::InstalledInOperatingSystemForTesting()));
  EXPECT_EQ(provider->registrar_unsafe().GetAppShortName(app_id),
            GetInstallableAppName());
  // This does NOT uninstall the web app, it just flags it for uninstall on
  // startup.
  {
    ScopedRegistryUpdate update = provider->sync_bridge_unsafe().BeginUpdate();
    WebApp* web_app = update->UpdateApp(app_id);
    ASSERT_TRUE(web_app);
    web_app->SetIsUninstalling(true);
  }
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest, UninstallIncompleteUninstall) {
  auto* provider = WebAppProvider::GetForTest(profile());
  // The uninstall-on-startup code schedules tasks to uninstall flagged apps on
  // startup. For this test, either:
  // 1) The webapp was uninstalled during test startup, when it is waiting for
  //    the WebAppProvider to be ready, or
  // 2) It hasn't been uninstalled yet.
  // The test body here handles both cases, and ensures that the app has been
  // uninstalled.
  std::set<webapps::AppId> apps;
  for (const auto& web_app :
       provider->registrar_unsafe().GetAppsIncludingStubs()) {
    EXPECT_TRUE(web_app.is_uninstalling());
    apps.insert(web_app.app_id());
  }
  EXPECT_TRUE(apps.size() == 0 || apps.size() == 1);
  if (apps.size() != 0) {
    WebAppTestUninstallObserver observer(profile());
    observer.BeginListeningAndWait(apps);
  }
  // TODO(dmurph): Remove AppSet, it's too hard to use.
  int app_count = 0;
  const web_app::WebAppRegistrar::AppSet& app_set =
      provider->registrar_unsafe().GetAppsIncludingStubs();
  for (auto it = app_set.begin(); it != app_set.end(); ++it) {
    ++app_count;
  }
  EXPECT_EQ(app_count, 0);
}

// Runs `close_callback` on `browser_to_close` when another browser is created.
class CloseBrowserOnBrowserCreated : public BrowserCollectionObserver {
 public:
  CloseBrowserOnBrowserCreated(
      BrowserWindowInterface* browser_to_close,
      base::OnceCallback<void(BrowserWindowInterface*)> close_callback)
      : browser_to_close_(browser_to_close->GetWeakPtr()),
        close_callback_(std::move(close_callback)) {
    observation_.Observe(GlobalBrowserCollection::GetInstance());
  }

  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override {
    observation_.Reset();
    created_browser_ = browser->GetWeakPtr();
    std::move(close_callback_).Run(browser_to_close_.get());
  }

  base::WeakPtr<BrowserWindowInterface> browser_to_close() {
    return browser_to_close_;
  }
  base::WeakPtr<BrowserWindowInterface> created_browser() {
    return created_browser_;
  }

 private:
  base::WeakPtr<BrowserWindowInterface> browser_to_close_;
  base::OnceCallback<void(BrowserWindowInterface*)> close_callback_;
  base::WeakPtr<BrowserWindowInterface> created_browser_;
  base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
      observation_{this};
};

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       OpenInChromeAppBrowserDestroyedDuringBrowserCreation) {
  // Keep a window open so that closing the others doesn't exit Chrome.
  ASSERT_TRUE(CreateIncognitoBrowser(profile()));

  const webapps::AppId app_id = InstallPWA(GetSecureAppURL());
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);
  ASSERT_TRUE(app_browser);
  // Close the tabbed browser so that `OpenInChrome()` creates a new one.
  CloseBrowserSynchronously(browser());

  CloseBrowserOnBrowserCreated closer(
      app_browser,
      base::BindOnce(&BrowserManagerService::SynchronouslyDestroyBrowser));
  EXPECT_FALSE(chrome::OpenInChrome(app_browser));
  EXPECT_FALSE(closer.browser_to_close());

  // The new browser has no tabs, so it should be closed.
  EXPECT_TRUE(base::test::RunUntil([&] { return !closer.created_browser(); }));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       OpenInChromeAppBrowserClosedDuringBrowserCreation) {
  // Keep a window open so that closing the others doesn't exit Chrome.
  ASSERT_TRUE(CreateIncognitoBrowser(profile()));

  const webapps::AppId app_id = InstallPWA(GetSecureAppURL());
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);
  ASSERT_TRUE(app_browser);
  // Close the tabbed browser so that `OpenInChrome()` creates a new one.
  CloseBrowserSynchronously(browser());

  CloseBrowserOnBrowserCreated closer(
      app_browser, base::BindOnce([](BrowserWindowInterface* browser) {
        browser->GetWindow()->Close();
        // The browser has no tabs left, but is deleted asynchronously.
        EXPECT_TRUE(browser->IsDeleteScheduled());
      }));
  EXPECT_FALSE(chrome::OpenInChrome(app_browser));

  // Both browsers should be closed: neither has any tabs.
  EXPECT_TRUE(base::test::RunUntil([&] { return !closer.browser_to_close(); }));
  EXPECT_TRUE(base::test::RunUntil([&] { return !closer.created_browser(); }));
}

// On Mac and ChromeOS, regular downloads don't block closing the last window.
#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(WebAppBrowserTest,
                       OpenInChromeAppBrowserClosedWithDownloadInProgress) {
  net::EmbeddedTestServer download_server;
  download_server.RegisterRequestHandler(base::BindRepeating(
      &content::SlowDownloadHttpResponse::HandleSlowDownloadRequest));
  ASSERT_TRUE(download_server.Start());

  const webapps::AppId app_id = InstallPWA(GetSecureAppURL());
  BrowserWindowInterface* const app_browser =
      LaunchWebAppBrowserAndWait(app_id);
  ASSERT_TRUE(app_browser);

  content::DownloadTestObserverInProgress download_observer(
      profile()->GetDownloadManager(), 1);
  ui_test_utils::NavigateToURLWithDisposition(
      browser(),
      download_server.GetURL(content::SlowDownloadHttpResponse::kKnownSizeUrl),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);
  download_observer.WaitForFinished();
  // Close the tabbed browser so that `OpenInChrome()` creates a new one.
  CloseBrowserSynchronously(browser());

  CloseBrowserOnBrowserCreated closer(
      app_browser, base::BindOnce([](BrowserWindowInterface* browser) {
        browser->GetWindow()->Close();
      }));
  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey{},
                                       "DownloadInProgressDialogView");
  EXPECT_FALSE(chrome::OpenInChrome(app_browser));

  // The new browser is the last one, so the user has to confirm closing it.
  views::Widget* const dialog = waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(closer.created_browser());
  EXPECT_TRUE(closer.created_browser()->GetWindow()->IsVisible());
  EXPECT_TRUE(dialog->IsVisible());
  dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();
  EXPECT_TRUE(base::test::RunUntil([&] { return !closer.created_browser(); }));
}
#endif  // !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_CHROMEOS)

// Verifies the behavior of the App/site settings link in the page info bubble.
class WebAppBrowserTest_PageInfoManagementLink : public WebAppBrowserTest {
 public:
  bool ShowingAppManagementLink(BrowserWindowInterface* browser) {
    int unused_id, unused_id2;
    return GetLabelIdsForAppManagementLinkInPageInfo(
        browser->GetTabStripModel()->GetActiveWebContents(), &unused_id,
        &unused_id2);
  }
};

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_PageInfoManagementLink, Reparenting) {
  const GURL app_url = GetSecureAppURL();
  InstallPWA(app_url);

  EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), app_url));
  content::WebContents* tab_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_EQ(tab_contents->GetLastCommittedURL(), app_url);

  // After a normal (e.g. typed) navigation, should show the app settings
  // link.
  EXPECT_TRUE(ShowingAppManagementLink(browser()));
  // Reparent into app browser window.
  BrowserWindowInterface* const app_browser =
      ReparentWebAppForActiveTab(browser());
  // The leftover tab in the tabbed browser window should not be appy.
  EXPECT_FALSE(ShowingAppManagementLink(browser()));
  // After reparenting into an app browser, should show the app settings link.
  EXPECT_TRUE(ShowingAppManagementLink(app_browser));

  // Move back into tabbed browser: should keep showing the app settings link.
  BrowserWindowInterface* tabbed_browser = chrome::OpenInChrome(app_browser);
  EXPECT_TRUE(ShowingAppManagementLink(tabbed_browser));
}

IN_PROC_BROWSER_TEST_F(WebAppBrowserTest_PageInfoManagementLink, LaunchAsTab) {
  const GURL app_url = GetSecureAppURL();
  const webapps::AppId app_id = InstallPWA(app_url);

  // A non appy tab is showing, so the app settings link should not be visible.
  EXPECT_FALSE(ShowingAppManagementLink(browser()));

  // *Launch* the app as a tab in a normal browser window. The app settings link
  // should be visible.
  BrowserWindowInterface* tabbed_browser = LaunchBrowserForWebAppInTab(app_id);
  EXPECT_EQ(browser(), tabbed_browser);
  EXPECT_TRUE(ShowingAppManagementLink(tabbed_browser));
}

}  // namespace web_app
