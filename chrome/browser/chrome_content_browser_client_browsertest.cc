// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chrome_content_browser_client.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/containers/fixed_flat_map.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "chrome/browser/accessibility/page_colors_controller.h"
#include "chrome/browser/accessibility/page_colors_controller_factory.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/custom_handlers/protocol_handler_registry_factory.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/connectors/test/fake_clipboard_request_handler.h"
#include "chrome/browser/external_protocol/external_protocol_handler.h"
#include "chrome/browser/external_protocol/features.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/policy/chrome_policy_blocklist_service_factory.h"
#include "chrome/browser/privacy_sandbox/privacy_sandbox_settings_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/instant_service.h"
#include "chrome/browser/search/instant_service_factory.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/search/instant_test_base.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/side_panel/reading_list/reading_list_ui.h"
#include "chrome/browser/ui/webui/webui_url_utils.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/custom_handlers/protocol_handler.h"
#include "components/custom_handlers/protocol_handler_registry.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/clipboard_request_handler.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/common.h"
#include "components/enterprise/data_controls/core/browser/test_utils.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/guest_view/browser/guest_view_base.h"
#include "components/guest_view/browser/guest_view_manager.h"
#include "components/guest_view/browser/guest_view_manager_delegate.h"
#include "components/guest_view/browser/test_guest_view_manager.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/policy/core/browser/url_list/policy_blocklist_service.h"
#include "components/policy/core/browser/url_list/url_list_policy_pref_names.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/privacy_sandbox/privacy_sandbox_features.h"
#include "components/privacy_sandbox/privacy_sandbox_settings.h"
#include "components/safe_browsing/buildflags.h"
#include "components/search_engines/template_url_service.h"
#include "components/site_isolation/site_isolation_policy.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/buildflags.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_utils.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/frame_test_utils.h"
#include "content/public/test/scoped_page_focus_override.h"
#include "content/public/test/test_devtools_protocol_client.h"
#include "content/public/test/test_frame_navigation_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/url_loader_interceptor.h"
#include "content/public/test/web_ui_browsertest_util.h"
#include "extensions/browser/api/extensions_api_client.h"
#include "extensions/buildflags/buildflags.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/url_loader_factory_builder.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/webpreferences/web_preferences.mojom.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/clipboard_monitor.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_provider_manager.h"
#include "ui/color/color_provider_source.h"
#include "ui/color/color_provider_utils.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#include "ui/webui/buildflags.h"
#include "ui/webui/webui_allowlist.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "extensions/common/constants.h"
#include "extensions/common/extension_urls.h"
#include "url/url_constants.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/common/extension_features.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/test/base/launchservices_utils_mac.h"
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
#include "third_party/blink/public/common/features.h"
#endif  //  BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
#include "base/files/scoped_temp_dir.h"
#include "base/test/bind.h"
#include "base/threading/scoped_blocking_call.h"
#include "chrome/browser/enterprise/connectors/connectors_service.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"  // nogncheck
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_delegate.h"  // nogncheck
#include "ui/base/clipboard/clipboard_format_type.h"

#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_sdk_manager.h"  // nogncheck
#endif  // BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)

#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)

namespace {

std::vector<uint8_t> StringToVector(const std::string& str) {
  return std::vector<uint8_t>(str.begin(), str.end());
}

// Use a test class with SetUpCommandLine to ensure the flag is sent to the
// first renderer process.
class ChromeContentBrowserClientBrowserTest : public InProcessBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    content::IsolateAllSitesForTesting(command_line);
  }
};

// Test that a basic navigation works in --site-per-process mode.  This prevents
// regressions when that mode calls out into the ChromeContentBrowserClient,
// such as http://crbug.com/40956638.
IN_PROC_BROWSER_TEST_F(ChromeContentBrowserClientBrowserTest,
                       SitePerProcessNavigation) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url(embedded_test_server()->GetURL("/title1.html"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  content::NavigationEntry* entry = browser()
                                        ->tab_strip_model()
                                        ->GetWebContentsAt(0)
                                        ->GetController()
                                        .GetLastCommittedEntry();

  ASSERT_TRUE(entry != nullptr);
  EXPECT_EQ(url, entry->GetURL());
  EXPECT_EQ(url, entry->GetVirtualURL());
}

// Test that chrome://omnibox, the former name of chrome://omnibox-internals,
// loads chrome://omnibox-internals and displays the new URL.
IN_PROC_BROWSER_TEST_F(ChromeContentBrowserClientBrowserTest,
                       LegacyOmniboxURLRedirectsToOmniboxInternals) {
  g_browser_process->local_state()->SetBoolean(
      chrome_urls::kInternalOnlyUisEnabled, true);

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://omnibox/")));
  content::NavigationEntry* entry = browser()
                                        ->tab_strip_model()
                                        ->GetActiveWebContents()
                                        ->GetController()
                                        .GetLastCommittedEntry();

  ASSERT_TRUE(entry != nullptr);
  const GURL expected_url(chrome::kChromeUIOmniboxInternalsURL);
  EXPECT_EQ(expected_url, entry->GetURL());
  EXPECT_EQ(expected_url, entry->GetVirtualURL());
}

// Helper class to mark "https://ntp.com/" as an isolated origin.
class IsolatedOriginNTPBrowserTest : public InProcessBrowserTest,
                                     public InstantTestBase {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    https_test_server().SetCertHostnames({"ntp.com"});
    ASSERT_TRUE(https_test_server().InitializeAndListen());

    // Mark ntp.com (with an appropriate port from the test server) as an
    // isolated origin.
    GURL isolated_url(https_test_server().GetURL("ntp.com", "/"));
    command_line->AppendSwitchASCII(switches::kIsolateOrigins,
                                    isolated_url.spec());
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    https_test_server().StartAcceptingConnections();
  }
};

// Verifies that when the remote NTP URL has an origin which is also marked as
// an isolated origin (i.e., requiring a dedicated process), the NTP URL
// still loads successfully, and the resulting process is marked as an Instant
// process.  See https://crbug.com/41339429.
IN_PROC_BROWSER_TEST_F(IsolatedOriginNTPBrowserTest,
                       IsolatedOriginDoesNotInterfereWithNTP) {
  GURL base_url =
      https_test_server().GetURL("ntp.com", "/instant_extended.html");
  GURL ntp_url =
      https_test_server().GetURL("ntp.com", "/instant_extended_ntp.html");
  SetupInstant(browser()->GetProfile(), base_url, ntp_url);

  // Sanity check that a SiteInstance for a generic ntp.com URL requires a
  // dedicated process.
  content::BrowserContext* context = browser()->GetProfile();
  GURL isolated_url(https_test_server().GetURL("ntp.com", "/title1.html"));
  scoped_refptr<content::SiteInstance> site_instance =
      content::SiteInstance::CreateForURL(context, isolated_url);
  EXPECT_TRUE(site_instance->RequiresDedicatedProcess());
  // Verify the isolated origin does not receive an NTP site URL scheme.
  EXPECT_FALSE(site_instance->GetSecurityPrincipal().SchemeIs(
      chrome::kChromeSearchScheme));

  // The site URL for the NTP URL should resolve to a chrome-search:// URL via
  // GetEffectiveURL(), even if the NTP URL matches an isolated origin.
  scoped_refptr<content::SiteInstance> ntp_site_instance =
      content::SiteInstance::CreateForURL(context, ntp_url);
  EXPECT_TRUE(ntp_site_instance->GetSecurityPrincipal().SchemeIs(
      chrome::kChromeSearchScheme));

  // Navigate to the NTP URL and verify that the resulting process is marked as
  // an Instant process.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), ntp_url));
  content::WebContents* contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  InstantService* instant_service =
      InstantServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(instant_service->IsInstantProcess(
      contents->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID()));
  const content::SecurityPrincipal& ntp_principal =
      contents->GetPrimaryMainFrame()
          ->GetSiteInstance()
          ->GetSecurityPrincipal();
  EXPECT_TRUE(ntp_principal.SchemeIs(chrome::kChromeSearchScheme));
  EXPECT_EQ(ntp_site_instance->GetSecurityPrincipal().GetHost(),
            ntp_principal.GetHost());

  // Navigating to a non-NTP URL on ntp.com should not result in an Instant
  // process.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), isolated_url));
  EXPECT_FALSE(instant_service->IsInstantProcess(
      contents->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID()));
  const content::SecurityPrincipal& isolated_principal =
      contents->GetPrimaryMainFrame()
          ->GetSiteInstance()
          ->GetSecurityPrincipal();
  EXPECT_TRUE(isolated_principal.SchemeIs(isolated_url.scheme()));
  EXPECT_EQ(site_instance->GetSecurityPrincipal().GetHost(),
            isolated_principal.GetHost());
}

// Helper class to test window creation from NTP.
class OpenWindowFromNTPBrowserTest : public InProcessBrowserTest,
                                     public InstantTestBase {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    https_test_server().SetCertHostnames({"ntp.com"});
    ASSERT_TRUE(https_test_server().InitializeAndListen());
    https_test_server().StartAcceptingConnections();
  }
};

// Test checks that navigations from NTP tab to URLs with same host as NTP but
// different path do not reuse NTP SiteInstance. See https://crbug.com/40583115
// for details.
IN_PROC_BROWSER_TEST_F(OpenWindowFromNTPBrowserTest,
                       TransferFromNTPCreateNewTab) {
  GURL search_url =
      https_test_server().GetURL("ntp.com", "/instant_extended.html");
  GURL ntp_url =
      https_test_server().GetURL("ntp.com", "/instant_extended_ntp.html");
  SetupInstant(browser()->GetProfile(), search_url, ntp_url);

  // Navigate to the NTP URL and verify that the resulting process is marked as
  // an Instant process.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), ntp_url));
  content::WebContents* ntp_tab =
      browser()->tab_strip_model()->GetActiveWebContents();
  InstantService* instant_service =
      InstantServiceFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(instant_service->IsInstantProcess(
      ntp_tab->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID()));

  // Execute script that creates new window from ntp tab with
  // ntp.com/title1.html as target url. Host is same as remote-ntp host, yet
  // path is different.
  GURL generic_url(https_test_server().GetURL("ntp.com", "/title1.html"));
  content::TestNavigationObserver opened_tab_observer(nullptr);
  opened_tab_observer.StartWatchingNewWebContents();
  EXPECT_TRUE(ExecJs(ntp_tab, "window.open('" + generic_url.spec() + "');"));
  opened_tab_observer.Wait();
  ASSERT_EQ(2, browser()->tab_strip_model()->count());

  content::WebContents* opened_tab =
      browser()->tab_strip_model()->GetActiveWebContents();

  // Wait until newly opened tab is fully loaded.
  EXPECT_TRUE(WaitForLoadStop(opened_tab));

  EXPECT_NE(opened_tab, ntp_tab);
  EXPECT_EQ(generic_url, opened_tab->GetLastCommittedURL());
  // New created tab should not reside in an Instant process.
  EXPECT_FALSE(instant_service->IsInstantProcess(
      opened_tab->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID()));
}

// Test for the state of Forced Colors Mode for a given WebContents across
// various scenarios.
class ForcedColorsTest : public testing::WithParamInterface<bool>,
                         public InProcessBrowserTest {
 protected:
  static bool ForcedColorsActive() { return GetParam(); }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(switches::kEnableBlinkFeatures,
                                    "ForcedColors");
  }

  ui::MockOsSettingsProvider& os_settings_provider() {
    return os_settings_provider_;
  }

 private:
  ui::MockOsSettingsProvider os_settings_provider_;
};

IN_PROC_BROWSER_TEST_P(ForcedColorsTest, ForcedColors) {
  os_settings_provider().SetForcedColorsActive(ForcedColorsActive());
  browser()
      ->tab_strip_model()
      ->GetActiveWebContents()
      ->OnWebPreferencesChanged();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), chrome_test_utils::GetTestUrl(
                     base::FilePath(base::FilePath::kCurrentDirectory),
                     base::FilePath(FILE_PATH_LITERAL("forced-colors.html")))));
  std::u16string tab_title;
  const char* expected = ForcedColorsActive() ? "active" : "none";
  ASSERT_TRUE(ui_test_utils::GetCurrentTabTitle(browser(), &tab_title));
  EXPECT_EQ(base::ASCIIToUTF16(expected), tab_title);
}

IN_PROC_BROWSER_TEST_P(ForcedColorsTest, ForcedColorsWithBlockList) {
  os_settings_provider().SetForcedColorsActive(ForcedColorsActive());

  const char* url = "https://foo.com";
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(url)));

  // Add url to the page colors block list.
  base::ListValue list;
  list.Append(url);
  Profile* profile = browser()->GetProfile();
  profile->GetPrefs()->SetList(prefs::kPageColorsBlockList, list.Clone());
  browser()
      ->tab_strip_model()
      ->GetActiveWebContents()
      ->OnWebPreferencesChanged();

  // Forced colors should be `none` when a site is added to the block list.
  EXPECT_EQ(true, EvalJs(browser()->tab_strip_model()->GetActiveWebContents(),
                         base::StringPrintf(
                             "window.matchMedia('(forced-colors: %s)').matches",
                             "none")));

  // Remove url from the page colors block list.
  list.EraseValue(base::Value(url));
  profile->GetPrefs()->SetList(prefs::kPageColorsBlockList, list.Clone());
  browser()
      ->tab_strip_model()
      ->GetActiveWebContents()
      ->OnWebPreferencesChanged();

  // Forced colors should respect the OS when a site is removed from the block
  // list.
  const char* expected = ForcedColorsActive() ? "active" : "none";
  EXPECT_EQ(true, EvalJs(browser()->tab_strip_model()->GetActiveWebContents(),
                         base::StringPrintf(
                             "window.matchMedia('(forced-colors: %s)').matches",
                             expected)));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ForcedColorsTest,
    testing::Bool(),
    [](const ::testing::TestParamInfo<ForcedColorsTest::ParamType>& info) {
      return base::StrCat({"ForcedColors", info.param ? "Active" : "Inactive"});
    });

// Helper class to test the Page colors feature. Page colors is a feature that
// simulates Forced colors mode via a browser setting.
using PageColorsBrowserClientTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(PageColorsBrowserClientTest,
                       PageColorsAffectsWebContents) {
  PageColorsControllerFactory::GetForProfile(browser()->GetProfile())
      ->SetRequestedPageColors(PageColors::kDusk);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("http://foo.com")));

  // Check that the page colors are applied when Forced Colors is enabled. For
  // the Dusk theme, the color value for Window is 0x2D3236 which corresponds to
  // rgb(45, 50, 54).
  std::string expected_bg_color = "rgb(45, 50, 54)";
  EXPECT_EQ(expected_bg_color,
            EvalJs(browser()->tab_strip_model()->GetActiveWebContents(),
                   "window.getComputedStyle(document.body).getPropertyValue('"
                   "background-color').toString()"));
}

IN_PROC_BROWSER_TEST_F(PageColorsBrowserClientTest,
                       PageColorsAffectsCssPseudoElements) {
  PageColorsControllerFactory::GetForProfile(browser()->GetProfile())
      ->SetRequestedPageColors(PageColors::kDesert);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), chrome_test_utils::GetTestUrl(
                     base::FilePath(base::FilePath::kCurrentDirectory),
                     base::FilePath(FILE_PATH_LITERAL("system-colors.html")))));

  // Check that the right system color is applied for Pseudo elements when
  // Forced Colors is enabled. For the Desert theme, the color value for
  // WindowText is 0x3D3D3D which corresponds to rgb(61, 61, 61).
  std::string expected_element_color = "rgb(61, 61, 61)";
  EXPECT_EQ(expected_element_color,
            EvalJs(browser()->tab_strip_model()->GetActiveWebContents(),
                   "window.getComputedStyle(document.getElementById('icon'), "
                   "'::before')."
                   "getPropertyValue('color').toString()"));
}

using PrefersColorSchemeTestBase = glic::GlicBrowserTest;

// Tests for the preferred color scheme for a given WebContents. The first param
// controls whether the web NativeTheme is light or dark the second controls
// whether the color mode on the associated color provider is light or dark.
class PrefersColorSchemeTest
    : public testing::WithParamInterface<std::tuple<bool, bool>>,
      public PrefersColorSchemeTestBase {
 public:
  using PlatformBrowserTest::CreateIncognitoBrowser;

  void SetUpOnMainThread() override {
    PrefersColorSchemeTestBase::SetUpOnMainThread();

    os_settings_provider_.SetPreferredColorScheme(
        DarkOs() ? ui::NativeTheme::PreferredColorScheme::kDark
                 : ui::NativeTheme::PreferredColorScheme::kLight);

    guest_view_manager_ =
        guest_view_manager_factory_.GetOrCreateTestGuestViewManager(
            GetBrowser()->GetProfile(), extensions::ExtensionsAPIClient::Get()
                                            ->CreateGuestViewManagerDelegate());
    ApplyColorProvider(*GetTabListInterface()->GetActiveTab()->GetContents());
  }

  void TearDownOnMainThread() override {
    guest_view_manager_ = nullptr;
    PrefersColorSchemeTestBase::TearDownOnMainThread();
  }

 protected:
  std::string_view ExpectedColorScheme() {
    // Most web content should follow the browser theme, with the exception of
    // non-WebUI incognito pages, which follow the device theme directly.
    const auto* const web_contents =
        GetTabListInterface()->GetActiveTab()->GetContents();
    const bool use_os_theme =
        GetBrowser()->GetProfile()->IsIncognitoProfile() &&
        !web_contents->GetLastCommittedURL().SchemeIs(content::kChromeUIScheme);
    const bool dark_mode = use_os_theme ? DarkOs() : DarkColorProvider();
    return dark_mode ? "dark" : "light";
  }

  guest_view::TestGuestViewManager* guest_view_manager() const {
    return guest_view_manager_;
  }

  void ApplyColorProvider(content::WebContents& web_contents) {
    web_contents.SetColorProviderSource(&color_provider_source_);
    web_contents.OnWebPreferencesChanged();
  }

 private:
  class MockColorProviderSource : public ui::ColorProviderSource {
   public:
    explicit MockColorProviderSource(bool is_dark) {
      key_.color_mode = is_dark ? ui::ColorProviderKey::ColorMode::kDark
                                : ui::ColorProviderKey::ColorMode::kLight;
    }
    MockColorProviderSource(const MockColorProviderSource&) = delete;
    MockColorProviderSource& operator=(const MockColorProviderSource&) = delete;
    ~MockColorProviderSource() override = default;

    // ui::ColorProviderSource:
    const ui::ColorProvider* GetColorProvider() const override {
      return &provider_;
    }

    ui::RendererColorMap GetRendererColorMap(
        ui::ColorProviderKey::ColorMode color_mode,
        ui::ColorProviderKey::ForcedColors forced_colors) const override {
      ui::ColorProviderKey key = GetColorProviderKey();
      key.color_mode = color_mode;
      key.forced_colors = forced_colors;
      return ui::CreateRendererColorMap(
          *ui::ColorProviderManager::Get().GetColorProviderFor(key));
    }

    ui::ColorProviderKey GetColorProviderKey() const override { return key_; }

   private:
    ui::ColorProvider provider_;
    ui::ColorProviderKey key_;
  };

  static bool DarkOs() { return std::get<0>(GetParam()); }
  static bool DarkColorProvider() { return std::get<1>(GetParam()); }

  ui::MockOsSettingsProvider os_settings_provider_;
  MockColorProviderSource color_provider_source_{DarkColorProvider()};
  guest_view::TestGuestViewManagerFactory guest_view_manager_factory_;
  raw_ptr<guest_view::TestGuestViewManager> guest_view_manager_ = nullptr;
};

IN_PROC_BROWSER_TEST_P(PrefersColorSchemeTest, PrefersColorScheme) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      chrome_test_utils::GetTestUrl(
          base::FilePath(base::FilePath::kCurrentDirectory),
          base::FilePath(FILE_PATH_LITERAL("prefers-color-scheme.html")))));
  EXPECT_EQ(base::ASCIIToUTF16(ExpectedColorScheme()),
            GetTabListInterface()->GetActiveTab()->GetContents()->GetTitle());
}

IN_PROC_BROWSER_TEST_P(PrefersColorSchemeTest, FeatureOverridesChromeSchemes) {
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(),
      GURL(chrome::kChromeUIDownloadsURL)));

  EXPECT_EQ(
      true,
      EvalJs(GetTabListInterface()->GetActiveTab()->GetContents(),
             base::StringPrintf(
                 "window.matchMedia('(prefers-color-scheme: %s)').matches",
                 ExpectedColorScheme())));
}

IN_PROC_BROWSER_TEST_P(PrefersColorSchemeTest, PrefersColorSchemeGlic) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  content::WebContents* webui_contents = instance->host().active_web_contents();
  ASSERT_TRUE(webui_contents);
  ApplyColorProvider(*webui_contents);

  content::RenderFrameHost* frame = instance->host().GetGuestMainFrame();
  ASSERT_TRUE(frame);

  EXPECT_EQ(
      true,
      EvalJs(frame,
             base::StringPrintf(
                 "window.matchMedia('(prefers-color-scheme: %s)').matches",
                 ExpectedColorScheme())));
}

// chrome-search:// is now recognized as WebUI by SecurityPrincipal::IsWebUI(),
// so incognito pages with this scheme should follow the browser incognito mode
// theme - always dark for incognito, not the OS theme(dark or light) or
// browser theme.
IN_PROC_BROWSER_TEST_P(PrefersColorSchemeTest, ChromeSearchTheme) {
  // Open an incognito browser and navigate to search scheme.
  BrowserWindowInterface* incognito_browser =
      CreateIncognitoBrowser(GetBrowser()->GetProfile());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      incognito_browser, GURL("chrome-search://most-visited/title.html")));

  auto* tab_list = TabListInterface::From(incognito_browser);
  ASSERT_TRUE(tab_list);
  auto* incognito_ntp_web_contents = tab_list->GetActiveTab()->GetContents();
  auto& security_principal = incognito_ntp_web_contents->GetPrimaryMainFrame()
                                 ->GetSiteInstance()
                                 ->GetSecurityPrincipal();

  ASSERT_TRUE(security_principal.SchemeIs(chrome::kChromeSearchScheme));
  ASSERT_TRUE(security_principal.IsWebUI());

  EXPECT_EQ(
      true,
      EvalJs(incognito_ntp_web_contents,
             "window.matchMedia('(prefers-color-scheme: dark)').matches"));
}

// Incognito error pages follow the incognito theme, not the device.
IN_PROC_BROWSER_TEST_P(PrefersColorSchemeTest, IncognitoErrorPage) {
  BrowserWindowInterface* incognito_browser =
      CreateIncognitoBrowser(GetBrowser()->GetProfile());
  const GURL url("https://error.test/");
  auto interceptor = content::URLLoaderInterceptor::SetupRequestFailForURL(
      url, net::ERR_NAME_NOT_RESOLVED);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(incognito_browser, url));

  auto* web_contents =
      TabListInterface::From(incognito_browser)->GetActiveTab()->GetContents();
  ASSERT_TRUE(web_contents->GetPrimaryMainFrame()
                  ->GetSiteInstance()
                  ->GetSecurityPrincipal()
                  .SchemeIs(content::kChromeErrorScheme));
  EXPECT_EQ(
      true,
      EvalJs(web_contents,
             "window.matchMedia('(prefers-color-scheme: dark)').matches"));
}

#if BUILDFLAG(ENABLE_EXTENSIONS)
IN_PROC_BROWSER_TEST_P(PrefersColorSchemeTest, FeatureOverridesPdfUI) {
  std::string pdf_extension_url(extensions::kExtensionScheme);
  pdf_extension_url.append(url::kStandardSchemeSeparator);
  pdf_extension_url.append(extension_misc::kPdfExtensionId);
  GURL pdf_index = GURL(pdf_extension_url).Resolve("/index.html");
  ASSERT_TRUE(content::NavigateToURL(
      GetTabListInterface()->GetActiveTab()->GetContents(), pdf_index));

  EXPECT_EQ(
      true,
      EvalJs(GetTabListInterface()->GetActiveTab()->GetContents(),
             base::StringPrintf(
                 "window.matchMedia('(prefers-color-scheme: %s)').matches",
                 ExpectedColorScheme())));
}
#endif

INSTANTIATE_TEST_SUITE_P(
    All,
    PrefersColorSchemeTest,
    testing::Combine(testing::Bool(), testing::Bool()),
    [](const ::testing::TestParamInfo<PrefersColorSchemeTest::ParamType>&
           info) {
      return base::StrCat({std::get<0>(info.param) ? "Dark" : "Light", "OS_",
                           std::get<1>(info.param) ? "Dark" : "Light",
                           "ColorProvider"});
    });

class PrefersColorSchemeEnterpriseIsolatedTest : public InProcessBrowserTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

IN_PROC_BROWSER_TEST_F(PrefersColorSchemeEnterpriseIsolatedTest,
                       PrefersColorSchemeLightInIsolatedMode) {
  BrowserWindowInterface* isolated_browser =
      CreateIncognitoBrowser(browser()->GetProfile());
  ASSERT_TRUE(
      isolated_browser->GetProfile()->IsEnterpriseIsolatedModeProfile());

  auto* tab_list = TabListInterface::From(isolated_browser);
  ASSERT_TRUE(tab_list);
  auto* web_contents = tab_list->GetActiveTab()->GetContents();

  ASSERT_TRUE(content::NavigateToURL(
      web_contents,
      chrome_test_utils::GetTestUrl(
          base::FilePath(base::FilePath::kCurrentDirectory),
          base::FilePath(FILE_PATH_LITERAL("prefers-color-scheme.html")))));

  EXPECT_EQ(u"light", web_contents->GetTitle());
  EXPECT_EQ(
      true,
      EvalJs(web_contents,
             "window.matchMedia('(prefers-color-scheme: light)').matches"));
}

class PreferredRootScrollbarColorSchemeChromeClientTest
    : public testing::WithParamInterface<std::tuple<bool, bool>>,
      public InProcessBrowserTest {
 public:
  PreferredRootScrollbarColorSchemeChromeClientTest()
      : theme_color_(DarkMode() ? SK_ColorDKGRAY : SK_ColorLTGRAY) {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
    feature_list_.InitAndEnableFeature(
        blink::features::kRootScrollbarFollowsBrowserTheme);
#endif  //  BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    os_settings_provider_.SetPreferredColorScheme(
        DarkMode() ? ui::NativeTheme::PreferredColorScheme::kDark
                   : ui::NativeTheme::PreferredColorScheme::kLight);
    ThemeService* const theme_service =
        ThemeServiceFactory::GetForProfile(browser()->GetProfile());
    if (UsesCustomTheme()) {
      // Browser themes adapt their hue to match the used color scheme (light
      // or dark), however autogenerated themes don't take color schemes into
      // consideration. So we select which color to use based on the color
      // scheme to simulate this behavior.
      theme_service->BuildAutogeneratedThemeFromColor(theme_color_);
    } else {
      theme_service->UseDefaultTheme();
    }
  }

 protected:
  blink::mojom::PreferredColorScheme ExpectedColorScheme() const {
    return DarkMode() ? blink::mojom::PreferredColorScheme::kDark
                      : blink::mojom::PreferredColorScheme::kLight;
  }

  bool ThemeColorMatches() const {
    const std::optional<SkColor> root_scrollbar_pref =
        browser()
            ->tab_strip_model()
            ->GetActiveWebContents()
            ->GetOrCreateWebPreferences()
            .root_scrollbar_theme_color;
    // If not using a custom theme, `root_scrollbar_theme_color` shouldn't be
    // set.
    if (!UsesCustomTheme()) {
      return !root_scrollbar_pref.has_value();
    }
    if (!root_scrollbar_pref.has_value()) {
      return false;
    }
    const SkColor root_scrollbar_color = root_scrollbar_pref.value();
    // `root_scrollbar_theme_color` is set based off the toolbar color, which is
    // generated using the theme's color. Because of this, we can't directly
    // compare equality between the two colors and we check that they are
    // similar enough.
    const double r_diff =
        std::abs(SkColorGetR(root_scrollbar_color) -
                 static_cast<double>(SkColorGetR(theme_color_)));
    const double g_diff =
        std::abs(SkColorGetG(root_scrollbar_color) -
                 static_cast<double>(SkColorGetG(theme_color_)));
    const double b_diff =
        std::abs(SkColorGetB(root_scrollbar_color) -
                 static_cast<double>(SkColorGetB(theme_color_)));

    const int kMaxDiff = 20;
    return r_diff < kMaxDiff && b_diff < kMaxDiff && g_diff < kMaxDiff;
  }

 private:
  static bool DarkMode() { return std::get<0>(GetParam()); }
  static bool UsesCustomTheme() { return std::get<1>(GetParam()); }

  ui::MockOsSettingsProvider os_settings_provider_;
  const SkColor theme_color_;
  base::test::ScopedFeatureList feature_list_;
};

// This test verifies that the preferred color scheme for root scrollbars is set
// appropriately following the web content's color scheme and the presence of
// a custom theme.
IN_PROC_BROWSER_TEST_P(PreferredRootScrollbarColorSchemeChromeClientTest,
                       ScrollbarFollowsPreferredColorScheme) {
  auto* const web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return web_contents->GetOrCreateWebPreferences()
               .preferred_root_scrollbar_color_scheme == ExpectedColorScheme();
  }));
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
// This test verifies that the root scrollbar color theme is set correctly only
// when using a custom theme.
IN_PROC_BROWSER_TEST_P(PreferredRootScrollbarColorSchemeChromeClientTest,
                       VerifyRootScrollbarColorTheme) {
  ASSERT_TRUE(base::test::RunUntil([&]() { return ThemeColorMatches(); }));
}
#endif  //  BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

INSTANTIATE_TEST_SUITE_P(
    All,
    PreferredRootScrollbarColorSchemeChromeClientTest,
    testing::Combine(testing::Bool(), testing::Bool()),
    [](const ::testing::TestParamInfo<
        PreferredRootScrollbarColorSchemeChromeClientTest::ParamType>& info) {
      return base::StrCat({std::get<0>(info.param) ? "Dark" : "Light", "Mode_",
                           std::get<1>(info.param) ? "Custom" : "Default",
                           "Theme"});
    });

class PrefersContrastTest
    : public testing::WithParamInterface<ui::NativeTheme::PreferredContrast>,
      public InProcessBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(switches::kEnableBlinkFeatures,
                                    "PrefersContrast");
    command_line->AppendSwitchASCII(switches::kEnableBlinkFeatures,
                                    "ForcedColors");
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    os_settings_provider_.SetPreferredContrast(PreferredContrast());
  }

 protected:
  std::string_view ExpectedPrefersContrast() const {
    switch (PreferredContrast()) {
      case ui::NativeTheme::PreferredContrast::kNoPreference:
        return "no-preference";
      case ui::NativeTheme::PreferredContrast::kMore:
        return "more";
      case ui::NativeTheme::PreferredContrast::kLess:
        return "less";
      case ui::NativeTheme::PreferredContrast::kCustom:
        return "custom";
    }
  }

 private:
  static ui::NativeTheme::PreferredContrast PreferredContrast() {
    return GetParam();
  }

  ui::MockOsSettingsProvider os_settings_provider_;
};

IN_PROC_BROWSER_TEST_P(PrefersContrastTest, PrefersContrast) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      chrome_test_utils::GetTestUrl(
          base::FilePath(base::FilePath::kCurrentDirectory),
          base::FilePath(FILE_PATH_LITERAL("prefers-contrast.html")))));
  std::u16string tab_title;
  ASSERT_TRUE(ui_test_utils::GetCurrentTabTitle(browser(), &tab_title));
  EXPECT_EQ(base::ASCIIToUTF16(ExpectedPrefersContrast()), tab_title);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PrefersContrastTest,
    testing::Values(ui::NativeTheme::PreferredContrast::kNoPreference,
                    ui::NativeTheme::PreferredContrast::kMore,
                    ui::NativeTheme::PreferredContrast::kLess,
                    ui::NativeTheme::PreferredContrast::kCustom),
    ([](const ::testing::TestParamInfo<PrefersContrastTest::ParamType>& info) {
      using enum ui::NativeTheme::PreferredContrast;
      static constexpr auto kContrastValues =
          base::MakeFixedFlatMap<ui::NativeTheme::PreferredContrast,
                                 std::string_view>({{kNoPreference, "Default"},
                                                    {kMore, "More"},
                                                    {kLess, "Less"},
                                                    {kCustom, "Custom"}});
      return base::StrCat({kContrastValues.at(info.param), "Contrast"});
    }));

class ProtocolHandlerTest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  void AddProtocolHandler(const std::string& scheme,
                          const std::string& redirect_template) {
    protocol_handler_registry()->OnAcceptRegisterProtocolHandler(
        custom_handlers::ProtocolHandler::CreateProtocolHandler(
            scheme, GURL(redirect_template)));
  }

  custom_handlers::ProtocolHandlerRegistry* protocol_handler_registry() {
    return ProtocolHandlerRegistryFactory::GetInstance()->GetForBrowserContext(
        browser()->GetProfile());
  }
};

class ProtocolHandlerLocalOnlyBaseTest : public ProtocolHandlerTest {
 public:
  ProtocolHandlerLocalOnlyBaseTest() {
    feature_list_.InitWithFeatures(
        {features::kLocalOnlyAppProtocolPrefix,
#if BUILDFLAG(IS_WIN)
         features::kLocalOnlyAppProtocolWindows,
#endif  // BUILDFLAG(IS_WIN)
         policy::features::kUseManagementServiceForSensitivePolicies},
        {});
  }

  void SetUpOnMainThread() override {
    ProtocolHandlerTest::SetUpOnMainThread();
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL("/empty.html")));
  }

 protected:
  void SetURLAllowlistAndWait(const GURL& url) {
    base::ListValue allowlist;
    allowlist.Append(base::StrCat({url.GetScheme(), ":*"}));
    browser()->GetProfile()->GetPrefs()->SetList(
        policy::policy_prefs::kUrlAllowlist, std::move(allowlist));
    PolicyBlocklistService* policy_service =
        ChromePolicyBlocklistServiceFactory::GetForProfile(
            browser()->GetProfile());
    ASSERT_TRUE(base::test::RunUntil([&] {
      return policy_service->GetURLBlocklistState(url) ==
             policy::URLBlocklist::URL_IN_ALLOWLIST;
    }));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class ProtocolHandlerLocalOnlyTest : public ProtocolHandlerLocalOnlyBaseTest {
 private:
  policy::ScopedManagementServiceOverrideForTesting platform_management_{
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::DOMAIN_LOCAL};
};

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
// URLAllowlist is ignored on unmanaged Windows and macOS. Other platforms do
// not gate this policy on the platform management service.
class ProtocolHandlerLocalOnlyUnmanagedTest
    : public ProtocolHandlerLocalOnlyBaseTest {
 private:
  policy::ScopedManagementServiceOverrideForTesting platform_management_{
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::NONE};
};
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

// TODO(crbug.com/40917055): Enable test when MacOS flake is fixed.
#if BUILDFLAG(IS_MAC)
#define MAYBE_CustomHandler DISABLED_CustomHandler
#else
#define MAYBE_CustomHandler CustomHandler
#endif
IN_PROC_BROWSER_TEST_F(ProtocolHandlerTest, MAYBE_CustomHandler) {
#if BUILDFLAG(IS_MAC)
  ASSERT_TRUE(test::RegisterAppWithLaunchServices());
#endif
  AddProtocolHandler("news", "https://abc.xyz/?url=%s");

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("news:something")));

  std::u16string expected_title = u"abc.xyz";
  content::TitleWatcher title_watcher(
      browser()->tab_strip_model()->GetActiveWebContents(), expected_title);
  EXPECT_EQ(expected_title, title_watcher.WaitAndGetTitle());
}

// This is a regression test for crbug.com/41462097.
IN_PROC_BROWSER_TEST_F(ProtocolHandlerTest, HandlersIgnoredWhenDisabled) {
  AddProtocolHandler("bitcoin", "https://abc.xyz/?url=%s");
  protocol_handler_registry()->Disable();

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("bitcoin:something")));

  std::u16string tab_title;
  ASSERT_TRUE(ui_test_utils::GetCurrentTabTitle(browser(), &tab_title));
  EXPECT_EQ(u"about:blank", tab_title);
}

#if BUILDFLAG(IS_CHROMEOS)
// Tests that if a protocol handler is registered for a scheme, an external
// program (another Chrome tab in this case) is not launched to handle the
// navigation. This is a regression test for crbug.com/40627419.
IN_PROC_BROWSER_TEST_F(ProtocolHandlerTest, ExternalProgramNotLaunched) {
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("mailto:bob@example.com")));

  // If an external program (Chrome) was launched, it will result in a second
  // tab being opened.
  EXPECT_EQ(1, browser()->tab_strip_model()->count());
  // Make sure the protocol handler redirected the navigation.
  std::u16string expected_title = u"mail.google.com";
  content::TitleWatcher title_watcher(
      browser()->tab_strip_model()->GetActiveWebContents(), expected_title);
  EXPECT_EQ(expected_title, title_watcher.WaitAndGetTitle());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {
class FakeExternalProtocolHandlerWorker
    : public shell_integration::DefaultSchemeClientWorker {
 public:
  FakeExternalProtocolHandlerWorker(
      const GURL& url,
      shell_integration::DefaultWebClientState os_state,
      const std::u16string& program_name)
      : shell_integration::DefaultSchemeClientWorker(url),
        os_state_(os_state),
        program_name_(program_name) {}

 protected:
  ~FakeExternalProtocolHandlerWorker() override = default;

 private:
  shell_integration::DefaultWebClientState CheckIsDefaultImpl() override {
    return os_state_;
  }

  std::u16string GetDefaultClientNameImpl() override { return program_name_; }

#if BUILDFLAG(IS_WIN)
  shell_integration::LocalOnlyAppProtocolState
  GetLocalOnlyAppProtocolStateImpl() override {
    return shell_integration::LocalOnlyAppProtocolState::kLocalOnly;
  }
#endif

  void SetAsDefaultImpl(base::OnceClosure on_finished_callback) override {
    std::move(on_finished_callback).Run();
  }

  shell_integration::DefaultWebClientState os_state_;
  std::u16string program_name_;
};

class ScopedFakeExternalProtocolHandlerDelegate
    : public ExternalProtocolHandler::Delegate {
 public:
  ScopedFakeExternalProtocolHandlerDelegate() {
    ExternalProtocolHandler::SetDelegateForTesting(this);
  }
  ~ScopedFakeExternalProtocolHandlerDelegate() override {
    ExternalProtocolHandler::SetDelegateForTesting(nullptr);
  }

  scoped_refptr<shell_integration::DefaultSchemeClientWorker> CreateShellWorker(
      const GURL& url) override {
    return new FakeExternalProtocolHandlerWorker(
        url, shell_integration::UNKNOWN_DEFAULT, program_name_);
  }

  ExternalProtocolHandler::BlockState GetBlockState(const std::string& scheme,
                                                    Profile* profile) override {
    return ExternalProtocolHandler::UNKNOWN;
  }

  void BlockRequest() override {
    blocked_ = true;
    launch_url_run_loop_.Quit();
  }

  void RunExternalProtocolDialog(
      const GURL& url,
      content::WebContents* web_contents,
      ui::PageTransition page_transition,
      bool has_user_gesture,
      const std::optional<url::Origin>& initiating_origin,
      const std::u16string& program_name) override {
    EXPECT_EQ(program_name_, program_name);
    external_protocol_dialog_called_ = true;
    launched_url_with_security_check_ = url.spec();
    initiating_origin_ = initiating_origin;
  }

  void LaunchUrlWithoutSecurityCheck(
      const GURL& url,
      content::WebContents* web_contents) override {
    launched_url_without_security_check_ = url.spec();
    launch_url_run_loop_.Quit();
  }

  void FinishedProcessingCheck() override { launch_url_run_loop_.Quit(); }

  void WaitExternalUrlLaunchCompleted() { launch_url_run_loop_.Run(); }

  bool external_protocol_dialog_called() const {
    return external_protocol_dialog_called_;
  }
  bool blocked() const { return blocked_; }
  std::string_view launched_url_without_security_check() const {
    return launched_url_without_security_check_;
  }
  std::string_view launched_url_with_security_check() const {
    return launched_url_with_security_check_;
  }
  const std::optional<url::Origin>& initiating_origin() const {
    return initiating_origin_;
  }

 private:
  base::RunLoop launch_url_run_loop_;
  const std::u16string program_name_ = u"custom";
  bool external_protocol_dialog_called_ = false;
  bool blocked_ = false;
  std::string launched_url_without_security_check_;
  std::string launched_url_with_security_check_;
  std::optional<url::Origin> initiating_origin_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(ProtocolHandlerLocalOnlyTest,
                       URLAllowlistOverridesLocalOnlyBlock) {
  const GURL local_only_url("local+custom:test");
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  {
    content::WebContentsConsoleObserver observer(web_contents);
    observer.SetPattern("Not allowed to launch 'local+custom:'.");
    ASSERT_TRUE(
        content::ExecJs(web_contents, "location.href = 'local+custom:test';"));
    ASSERT_TRUE(observer.Wait());
    ASSERT_EQ(1u, observer.messages().size());
  }

  SetURLAllowlistAndWait(local_only_url);

  ScopedFakeExternalProtocolHandlerDelegate delegate;
  ASSERT_TRUE(
      content::ExecJs(web_contents, "location.href = 'local+custom:test';"));
  delegate.WaitExternalUrlLaunchCompleted();

  EXPECT_FALSE(delegate.external_protocol_dialog_called());
  EXPECT_EQ(local_only_url.spec(),
            delegate.launched_url_without_security_check());
  EXPECT_EQ("", delegate.launched_url_with_security_check());
}

#if BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(ProtocolHandlerLocalOnlyTest,
                       URLAllowlistOverridesWindowsLocalOnlyBlock) {
  const GURL local_only_url("custom:test");
  content::WebContents* const web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  {
    ScopedFakeExternalProtocolHandlerDelegate delegate;
    ASSERT_TRUE(
        content::ExecJs(web_contents, "location.href = 'custom:test';"));
    delegate.WaitExternalUrlLaunchCompleted();

    EXPECT_TRUE(delegate.blocked());
    EXPECT_FALSE(delegate.external_protocol_dialog_called());
    EXPECT_EQ("", delegate.launched_url_without_security_check());
    EXPECT_EQ("", delegate.launched_url_with_security_check());
  }

  SetURLAllowlistAndWait(local_only_url);

  ScopedFakeExternalProtocolHandlerDelegate delegate;
  ASSERT_TRUE(content::ExecJs(web_contents, "location.href = 'custom:test';"));
  delegate.WaitExternalUrlLaunchCompleted();

  EXPECT_FALSE(delegate.blocked());
  EXPECT_FALSE(delegate.external_protocol_dialog_called());
  EXPECT_EQ(local_only_url.spec(),
            delegate.launched_url_without_security_check());
  EXPECT_EQ("", delegate.launched_url_with_security_check());
}
#endif  // BUILDFLAG(IS_WIN)

IN_PROC_BROWSER_TEST_F(ProtocolHandlerLocalOnlyTest,
                       AllowsBrowserInitiatedNavigation) {
  const GURL local_only_url("local+custom:test");
  EXPECT_EQ(ExternalProtocolHandler::UNKNOWN,
            ExternalProtocolHandler::GetBlockState(
                local_only_url.GetScheme(), nullptr, browser()->GetProfile()));

  ScopedFakeExternalProtocolHandlerDelegate delegate;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), local_only_url));
  delegate.WaitExternalUrlLaunchCompleted();

  EXPECT_TRUE(delegate.external_protocol_dialog_called());
  EXPECT_EQ("", delegate.launched_url_without_security_check());
  EXPECT_EQ(local_only_url.spec(), delegate.launched_url_with_security_check());
  EXPECT_FALSE(delegate.initiating_origin().has_value());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(ProtocolHandlerLocalOnlyUnmanagedTest,
                       URLAllowlistDoesNotOverrideLocalOnlyBlock) {
  const GURL local_only_url("local+custom:test");
  SetURLAllowlistAndWait(local_only_url);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::WebContentsConsoleObserver observer(web_contents);
  observer.SetPattern("Not allowed to launch 'local+custom:'.");

  ASSERT_TRUE(
      content::ExecJs(web_contents, "location.href = 'local+custom:test';"));
  ASSERT_TRUE(observer.Wait());
  ASSERT_EQ(1u, observer.messages().size());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(ProtocolHandlerLocalOnlyUnmanagedTest,
                       URLAllowlistDoesNotOverrideWindowsLocalOnlyBlock) {
  const GURL local_only_url("custom:test");
  SetURLAllowlistAndWait(local_only_url);

  content::WebContents* const web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ScopedFakeExternalProtocolHandlerDelegate delegate;
  ASSERT_TRUE(content::ExecJs(web_contents, "location.href = 'custom:test';"));
  delegate.WaitExternalUrlLaunchCompleted();

  EXPECT_TRUE(delegate.blocked());
  EXPECT_FALSE(delegate.external_protocol_dialog_called());
  EXPECT_EQ("", delegate.launched_url_without_security_check());
  EXPECT_EQ("", delegate.launched_url_with_security_check());
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_CHROMEOS)
// URLs which are explicitly allowlisted by policy can bypass security checks.
// TODO: https://crbug.com/434758587 - Re-enable this test.
IN_PROC_BROWSER_TEST_F(ProtocolHandlerTest,
                       DISABLED_SecurityCheckExceptionForAllowlistedUrls) {
  ProtocolHandlerRegistryFactory::GetInstance()
      ->GetForBrowserContext(browser()->GetProfile())
      ->OnAcceptRegisterProtocolHandler(
          custom_handlers::ProtocolHandler::CreateProtocolHandler(
              "map", GURL("geo://%s")));

  ScopedFakeExternalProtocolHandlerDelegate delegate;

  base::ListValue allowlist;
  allowlist.Append("geo://*");
  browser()->GetProfile()->GetPrefs()->SetList(
      policy::policy_prefs::kUrlAllowlist, std::move(allowlist));
  // The call to update the internal allowlist value is async.
  base::RunLoop().RunUntilIdle();

  const char kGeoUrl[] = "geo:48.2082,16.3738";

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(kGeoUrl)));
  delegate.WaitExternalUrlLaunchCompleted();

  EXPECT_FALSE(delegate.external_protocol_dialog_called());
  EXPECT_EQ(delegate.launched_url_without_security_check(), kGeoUrl);
  EXPECT_EQ(delegate.launched_url_with_security_check(), "");
}

// Regardless of the value of the UrlAllowlist policy, intent:// URLs should
// always be deferred to the external protocol dialog (which currently defers
// the call to ARC).
IN_PROC_BROWSER_TEST_F(ProtocolHandlerTest,
                       IntentSchemeBypassSecurityExceptions) {
  ProtocolHandlerRegistryFactory::GetInstance()
      ->GetForBrowserContext(browser()->GetProfile())
      ->OnAcceptRegisterProtocolHandler(
          custom_handlers::ProtocolHandler::CreateProtocolHandler(
              "search", GURL("intent://%s")));

  ScopedFakeExternalProtocolHandlerDelegate delegate;

  base::ListValue allowlist;
  allowlist.Append("intent://*");
  browser()->GetProfile()->GetPrefs()->SetList(
      policy::policy_prefs::kUrlAllowlist, std::move(allowlist));
  // The call to update the internal allowlist value is async.
  base::RunLoop().RunUntilIdle();

  const char kIntentUrl[] =
      "intent://www.google.com/"
      "#Intent;scheme=http;package=com.android.chrome;end";

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(kIntentUrl)));
  delegate.WaitExternalUrlLaunchCompleted();

  EXPECT_TRUE(delegate.external_protocol_dialog_called());
  // intent:// URLs should not skip security checks.
  EXPECT_EQ(delegate.launched_url_without_security_check(), "");
  EXPECT_EQ(delegate.launched_url_with_security_check(), kIntentUrl);
}
#endif

#if !BUILDFLAG(IS_ANDROID)
class KeepaliveDurationOnShutdownTest : public InProcessBrowserTest,
                                        public InstantTestBase {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    client_ = static_cast<ChromeContentBrowserClient*>(
        content::GetContentClientForTesting()->browser());
  }

  void TearDownOnMainThread() override {
    client_ = nullptr;
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  ChromeContentBrowserClient* client() const { return client_; }

 private:
  raw_ptr<ChromeContentBrowserClient> client_ = nullptr;
};

IN_PROC_BROWSER_TEST_F(KeepaliveDurationOnShutdownTest, DefaultValue) {
  Profile* profile = browser()->GetProfile();
  EXPECT_EQ(client()->GetKeepaliveTimerTimeout(profile), base::TimeDelta());
}

IN_PROC_BROWSER_TEST_F(KeepaliveDurationOnShutdownTest, PolicySettings) {
  Profile* profile = browser()->GetProfile();
  profile->GetPrefs()->SetInteger(prefs::kFetchKeepaliveDurationOnShutdown, 2);

  EXPECT_EQ(client()->GetKeepaliveTimerTimeout(profile), base::Seconds(2));
}

IN_PROC_BROWSER_TEST_F(KeepaliveDurationOnShutdownTest, DynamicUpdate) {
  Profile* profile = browser()->GetProfile();
  profile->GetPrefs()->SetInteger(prefs::kFetchKeepaliveDurationOnShutdown, 2);

  EXPECT_EQ(client()->GetKeepaliveTimerTimeout(profile), base::Seconds(2));

  profile->GetPrefs()->SetInteger(prefs::kFetchKeepaliveDurationOnShutdown, 3);

  EXPECT_EQ(client()->GetKeepaliveTimerTimeout(profile), base::Seconds(3));
}

IN_PROC_BROWSER_TEST_F(KeepaliveDurationOnShutdownTest,
                       DoesNotStartTimerAfterShutdownStarts) {
  Profile* profile = browser()->GetProfile();
  profile->GetPrefs()->SetInteger(prefs::kFetchKeepaliveDurationOnShutdown, 2);
  const auto shutdown = browser_shutdown::SetShutdownTypeForTesting(
      browser_shutdown::ShutdownType::kBrowserExit);

  client()->OnKeepaliveRequestStarted(profile);

  EXPECT_FALSE(client()->IsKeepaliveTimerRunningForTesting());
  client()->OnKeepaliveRequestFinished();
}

#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)

class ClipboardTestContentAnalysisDelegate
    : public enterprise_connectors::test::FakeContentAnalysisDelegate {
 public:
  static std::unique_ptr<ContentAnalysisDelegate> Create(
      base::RepeatingClosure delete_closure,
      StatusCallback status_callback,
      std::string dm_token,
      content::WebContents* web_contents,
      Data data,
      CompletionCallback callback,
      enterprise_connectors::DeepScanAccessPoint access_point) {
    auto ret = std::make_unique<ClipboardTestContentAnalysisDelegate>(
        delete_closure, std::move(status_callback), std::move(dm_token),
        web_contents, std::move(data), std::move(callback), access_point);
    enterprise_connectors::FilesRequestHandler::SetFactoryForTesting(
        base::BindRepeating(
            &enterprise_connectors::test::FakeFilesRequestHandler::Create,
            base::BindRepeating(&ClipboardTestContentAnalysisDelegate::
                                    FakeUploadFileForDeepScanning,
                                base::Unretained(ret.get()))));
    enterprise_connectors::ClipboardRequestHandler::SetFactoryForTesting(
        base::BindRepeating(
            &enterprise_connectors::test::FakeClipboardRequestHandler::Create,
            base::Unretained(ret.get())));
    return ret;
  }

  using FakeContentAnalysisDelegate::FakeContentAnalysisDelegate;

 protected:
  void FakeUploadFileForDeepScanning(
      enterprise_connectors::ScanRequestUploadResult result,
      const base::FilePath& path,
      std::unique_ptr<enterprise_connectors::BinaryUploadRequest> request,
      enterprise_connectors::test::FakeFilesRequestHandler::
          FakeFileRequestCallback callback) override {
    ASSERT_EQ(request->reason(),
              enterprise_connectors::ContentAnalysisRequest::CLIPBOARD_PASTE);

    enterprise_connectors::test::FakeContentAnalysisDelegate::
        FakeUploadFileForDeepScanning(result, path, std::move(request),
                                      std::move(callback));
  }
};

class IsClipboardPasteAllowedTest : public InProcessBrowserTest {
 public:
  IsClipboardPasteAllowedTest() {
    EXPECT_TRUE(temp_dir_.CreateUniqueTempDir());
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    // Make sure enterprise policies are set to turn on content analysis.
    enterprise_connectors::test::SetAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::BULK_DATA_ENTRY, kBulkDataEntryPolicyValue);
    enterprise_connectors::test::SetAnalysisConnector(
        browser()->GetProfile()->GetPrefs(),
        enterprise_connectors::FILE_ATTACHED, kFileAttachedPolicyValue);

    enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
        base::BindRepeating(
            &ClipboardTestContentAnalysisDelegate::Create, base::DoNothing(),
            base::BindRepeating([](const std::string& contents,
                                   const base::FilePath& path) {
              bool success = false;
              if (!contents.empty()) {
                success = contents.substr(0, 5) == "allow";
              } else {
                success =
                    path.BaseName().AsUTF8Unsafe().substr(0, 5) == "allow";
              }
              return success
                         ? enterprise_connectors::test::
                               FakeContentAnalysisDelegate::SuccessfulResponse(
                                   {"dlp"})
                         : enterprise_connectors::test::
                               FakeContentAnalysisDelegate::DlpResponse(
                                   enterprise_connectors::
                                       ContentAnalysisResponse::Result::SUCCESS,
                                   "rule-name",
                                   enterprise_connectors::
                                       ContentAnalysisResponse::Result::
                                           TriggeredRule::BLOCK);
            }),
            /*dm_token=*/std::string()));

    client_ = static_cast<ChromeContentBrowserClient*>(
        content::GetContentClientForTesting()->browser());
  }

  void TearDownOnMainThread() override {
    client_ = nullptr;
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  ChromeContentBrowserClient* client() { return client_; }

  base::FilePath CreateTestFile(const base::FilePath::StringType& filename,
                                const std::string& content) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    base::FilePath path = temp_dir_.GetPath().Append(filename);
    base::File file(path, base::File::FLAG_CREATE | base::File::FLAG_WRITE);
    file.WriteAtCurrentPos(base::as_byte_span(content));
    return path;
  }

 private:
  static constexpr char kBulkDataEntryPolicyValue[] = R"(
  {
    "service_provider": "local_system_agent",
    "enable": [
      {
        "url_list": ["*"],
        "tags": ["dlp"]
      }
    ],
    "block_until_verdict": 1,
    "minimum_data_size": 1
  })";

  static constexpr char kFileAttachedPolicyValue[] = R"(
  {
    "service_provider": "local_system_agent",
    "enable": [
      {
        "url_list": ["*"],
        "tags": ["dlp"]
      }
    ],
    "block_until_verdict": 1
  })";

  base::ScopedTempDir temp_dir_;
  raw_ptr<ChromeContentBrowserClient> client_ = nullptr;
#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
  // This installs a fake SDK manager that creates fake SDK clients when
  // its GetClient() method is called. This is needed so that calls to
  // ContentAnalysisSdkManager::Get()->GetClient() do not fail.
  enterprise_connectors::FakeContentAnalysisSdkManager sdk_manager_;
#endif
};

IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, BitmapAllowed) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.png = StringToVector("allowed");

  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .size = clipboard_paste_data.png.size(),
          .format_type = ui::ClipboardFormatType::BitmapType(),
      },
      clipboard_paste_data,
      base::BindOnce(
          [](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                 clipboard_paste_data) {
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->png, StringToVector("allowed"));
          }));
}

IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, BitmapBlocked) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.png = StringToVector("blocked");

  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .size = clipboard_paste_data.png.size(),
          .format_type = ui::ClipboardFormatType::BitmapType(),
      },
      clipboard_paste_data,
      base::BindOnce(
          [](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                 clipboard_paste_data) {
#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
            EXPECT_FALSE(clipboard_paste_data.has_value());
#else
            // Platforms that don't support local content analysis shouldn't
            // block anything, even when the policy is set to a local service
            // provider value.
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->png, StringToVector("blocked"));
#endif
          }));
}

IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, TextAllowed) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.text = u"allowed";

  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .size = clipboard_paste_data.text.size(),
          .format_type = ui::ClipboardFormatType::PlainTextType(),
      },
      clipboard_paste_data,
      base::BindOnce(
          [](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                 clipboard_paste_data) {
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->text, u"allowed");
          }));
}

IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, TextBlocked) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.text = u"blocked";

  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .size = clipboard_paste_data.text.size(),
          .format_type = ui::ClipboardFormatType::PlainTextType(),
      },
      clipboard_paste_data,
      base::BindOnce(
          [](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                 clipboard_paste_data) {
#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
            EXPECT_FALSE(clipboard_paste_data.has_value());
#else
            // Platforms that don't support local content analysis shouldn't
            // block anything, even when the policy is set to a local service
            // provider value.
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->text, u"blocked");
#endif
          }));
}

IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, HtmlAllowed) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.html = u"allowed";

  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .size = clipboard_paste_data.html.size(),
          .format_type = ui::ClipboardFormatType::HtmlType(),
      },
      clipboard_paste_data,
      base::BindOnce(
          [](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                 clipboard_paste_data) {
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->html, u"allowed");
          }));
}

IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, HtmlBlocked) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.html = u"blocked";

  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .size = clipboard_paste_data.html.size(),
          .format_type = ui::ClipboardFormatType::HtmlType(),
      },
      clipboard_paste_data,
      base::BindOnce(
          [](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                 clipboard_paste_data) {
#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
            EXPECT_FALSE(clipboard_paste_data.has_value());
#else
            // Platforms that don't support local content analysis shouldn't
            // block anything, even when the policy is set to a local service
            // provider value.
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->html, u"blocked");
#endif
          }));
}

IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, SvgAllowed) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.svg = u"allowed";

  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .size = clipboard_paste_data.svg.size(),
          .format_type = ui::ClipboardFormatType::SvgType(),
      },
      clipboard_paste_data,
      base::BindOnce(
          [](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                 clipboard_paste_data) {
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->svg, u"allowed");
          }));
}

IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, SvgBlocked) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.svg = u"blocked";

  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .size = clipboard_paste_data.svg.size(),
          .format_type = ui::ClipboardFormatType::SvgType(),
      },
      clipboard_paste_data,
      base::BindOnce(
          [](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                 clipboard_paste_data) {
#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
            EXPECT_FALSE(clipboard_paste_data.has_value());
#else
            // Platforms that don't support local content analysis shouldn't
            // block anything, even when the policy is set to a local service
            // provider value.
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->svg, u"blocked");
#endif
          }));
}
IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, RtfAllowed) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.rtf = "allowed";

  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .size = clipboard_paste_data.rtf.size(),
          .format_type = ui::ClipboardFormatType::RtfType(),
      },
      clipboard_paste_data,
      base::BindOnce(
          [](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                 clipboard_paste_data) {
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->rtf, "allowed");
          }));
}

IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, RtfBlocked) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.rtf = "blocked";

  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .size = clipboard_paste_data.rtf.size(),
          .format_type = ui::ClipboardFormatType::RtfType(),
      },
      clipboard_paste_data,
      base::BindOnce(
          [](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                 clipboard_paste_data) {
#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
            EXPECT_FALSE(clipboard_paste_data.has_value());
#else
            // Platforms that don't support local content analysis shouldn't
            // block anything, even when the policy is set to a local service
            // provider value.
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->rtf, "blocked");
#endif
          }));
}

IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, CustomDataAllowed) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.custom_data[u"custom/data"] = u"allowed";

  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .size = clipboard_paste_data.custom_data[u"custom/data"].size(),
          .format_type = ui::ClipboardFormatType::DataTransferCustomType(),
      },
      clipboard_paste_data,
      base::BindOnce(
          [](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                 clipboard_paste_data) {
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->custom_data.size(), 1u);
            EXPECT_TRUE(
                clipboard_paste_data->custom_data.count(u"custom/data"));
            EXPECT_EQ(clipboard_paste_data->custom_data[u"custom/data"],
                      u"allowed");
          }));
}

IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, CustomDataBlocked) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.custom_data[u"custom/data"] = u"blocked";

  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .size = clipboard_paste_data.custom_data[u"custom/data"].size(),
          .format_type = ui::ClipboardFormatType::DataTransferCustomType(),
      },
      clipboard_paste_data,
      base::BindOnce(
          [](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                 clipboard_paste_data) {
#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
            EXPECT_FALSE(clipboard_paste_data.has_value());
#else
            // Platforms that don't support local content analysis shouldn't
            // block anything, even when the policy is set to a local service
            // provider value.
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->custom_data.size(), 1u);
            EXPECT_TRUE(
                clipboard_paste_data->custom_data.count(u"custom/data"));
            EXPECT_EQ(clipboard_paste_data->custom_data[u"custom/data"],
                      u"blocked");
#endif
          }));
}

// TODO(crbug.com/391682998): Enable.
IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, DISABLED_AllFilesAllowed) {
  std::vector<base::FilePath> paths;
  paths.push_back(CreateTestFile(FILE_PATH_LITERAL("allow0"), "data"));
  paths.push_back(CreateTestFile(FILE_PATH_LITERAL("allow1"), "data"));
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.file_paths = paths;

  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .format_type = ui::ClipboardFormatType::FilenamesType(),
      },
      clipboard_paste_data,
      base::BindLambdaForTesting(
          [paths](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                      clipboard_paste_data) {
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(paths[0], clipboard_paste_data->file_paths[0]);
            EXPECT_EQ(paths[1], clipboard_paste_data->file_paths[1]);
          }));
}

// TODO(crbug.com/391682998): Enable.
IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, DISABLED_AllFilesBlocked) {
  std::vector<base::FilePath> paths;
  paths.push_back(CreateTestFile(FILE_PATH_LITERAL("block0"), "data"));
  paths.push_back(CreateTestFile(FILE_PATH_LITERAL("block1"), "data"));

  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.file_paths = paths;

  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .format_type = ui::ClipboardFormatType::FilenamesType(),
      },
      clipboard_paste_data,
      base::BindLambdaForTesting(
          [paths](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                      clipboard_paste_data) {
#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
            EXPECT_FALSE(clipboard_paste_data.has_value());
#else
            // Platforms that don't support local content analysis shouldn't
            // block anything, even when the policy is set to a local service
            // provider value.
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->file_paths[0], paths[0]);
            EXPECT_EQ(clipboard_paste_data->file_paths[1], paths[1]);
#endif
          }));
}

// TODO(crbug.com/391682998): Re-enable this test
IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest, DISABLED_SomeFilesBlocked) {
  std::vector<base::FilePath> paths;
  paths.push_back(CreateTestFile(FILE_PATH_LITERAL("allow0"), "data"));
  paths.push_back(CreateTestFile(FILE_PATH_LITERAL("block1"), "data"));
  ChromeContentBrowserClient::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.file_paths = paths;

  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);
  client()->IsClipboardPasteAllowedByPolicy(
      content::ClipboardEndpoint::ForOutsideChrome(
          ui::DataTransferEndpoint(GURL("https://google.com"))),
      content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [contents] { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      {
          .format_type = ui::ClipboardFormatType::FilenamesType(),
      },
      clipboard_paste_data,
      base::BindLambdaForTesting(
          [paths](std::optional<ChromeContentBrowserClient::ClipboardPasteData>
                      clipboard_paste_data) {
            EXPECT_TRUE(clipboard_paste_data.has_value());
            EXPECT_EQ(clipboard_paste_data->file_paths[0], paths[0]);
          }));
}

// Verifies that the available clipboard types are correctly reported when
// clipboard data is replaced by a Data Controls policy.
IN_PROC_BROWSER_TEST_F(IsClipboardPasteAllowedTest,
                       GetClipboardTypesIfPolicyApplied) {
  content::WebContents* contents =
      browser()->tab_strip_model()->GetWebContentsAt(0);

  // Set policy that blocks copying to the OS clipboard for a specific source.
  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
      "name": "test rule",
      "sources": {
        "urls": ["https://google.com"]
      },
      "destinations": {
        "os_clipboard": true
      },
      "restrictions": [
        {"class": "CLIPBOARD", "level": "BLOCK"}
      ]
    })"});

  content::ClipboardPasteData clipboard_paste_data;
  clipboard_paste_data.text = u"foo";
  clipboard_paste_data.custom_data[u"custom/data"] = u"custom data";

  base::test::TestFuture<const ui::ClipboardFormatType&,
                         const content::ClipboardPasteData&,
                         std::optional<std::u16string>>
      future;

  // Initiates a copy request and verify that replacement is written as per the
  // policy.
  client()->IsClipboardCopyAllowedByPolicy(
      /*source=*/content::ClipboardEndpoint::ForFrame(
          ui::DataTransferEndpoint(GURL("https://google.com")),
          base::BindLambdaForTesting(
              [&contents]() { return contents->GetBrowserContext(); }),
          *contents->GetPrimaryMainFrame()),
      /*metadata=*/{.size = 1234}, clipboard_paste_data, future.GetCallback());
  auto replacement = future.Get<std::optional<std::u16string>>();
  EXPECT_TRUE(replacement.has_value());

  // Triggers the clipboard observer started by `IsClipboardCopyAllowedByPolicy`
  // so that it's aware of the new seqno.
  ui::ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();

  // Verifies that the last replaced clipboard types are retrieved correctly.
  auto types = client()->GetClipboardTypesIfPolicyApplied(
      ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
          ui::ClipboardBuffer::kCopyPaste));

  ASSERT_TRUE(types.has_value());
  ASSERT_EQ(types->size(), 2u);
  EXPECT_EQ((*types)[0], u"text/plain");
  EXPECT_EQ((*types)[1], u"custom/data");
}

#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)

class ChromeContentBrowserClientClipboardTest : public InProcessBrowserTest {
 public:
  static constexpr std::string_view kPastedText =
      "text copied from another app";

  ChromeContentBrowserClientClipboardTest() = default;

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->ServeFilesFromSourceDirectory("content/test/data");
  }

  void SetPermission(const GURL& url,
                     ContentSettingsType type,
                     ContentSetting setting) {
    HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->SetContentSettingDefaultScope(url, url, type, setting);
  }

  bool IsClipboardPasteAllowed(content::RenderFrameHost* rfh) {
    return content::GetContentClientForTesting()
        ->browser()
        ->IsClipboardPasteAllowed(rfh);
  }

  void NavigateToPageWithCrossOriginIframe(
      content::RenderFrameHost** parent_rfh,
      content::RenderFrameHost** child_rfh) {
    NavigateToCrossOriginFrameTree("a(b)");
    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    *parent_rfh = web_contents->GetPrimaryMainFrame();
    *child_rfh = content::ChildFrameAt(*parent_rfh, 0);
    ASSERT_TRUE(*child_rfh);
  }

  void NavigateToCrossOriginFrameTree(std::string_view frame_tree) {
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(),
        embedded_test_server()->GetURL(
            "a.com",
            base::StrCat({"/cross_site_iframe_factory.html?", frame_tree}))));
  }

  // Navigates to a page whose main frame, returned in `rfh`, has a focused
  // textarea added by AddFocusedTextarea().
  void NavigateToPageWithFocusedTextarea(content::RenderFrameHost** rfh) {
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL("/empty.html")));
    *rfh = browser()
               ->tab_strip_model()
               ->GetActiveWebContents()
               ->GetPrimaryMainFrame();
    (*rfh)->GetRenderWidgetHost()->Focus();
    ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(*rfh));
  }

  // Appends a focused textarea to `rfh`'s document without giving `rfh` user
  // activation. Sets `window.pastedText` to a promise that resolves to the
  // textarea's value once the next paste command has been handled, whether or
  // not reading the clipboard was allowed.
  void AddFocusedTextarea(content::RenderFrameHost* rfh) {
    // The paste event is dispatched before the clipboard text is inserted, so
    // read the textarea's value in a later task.
    ASSERT_TRUE(content::ExecJs(rfh, R"(
          const textarea = document.createElement('textarea');
          document.body.appendChild(textarea);
          window.pastedText = new Promise(resolve => {
            document.addEventListener('paste', () => {
              setTimeout(() => resolve(textarea.value));
            }, {once: true});
          });
          textarea.focus();
        )",
                                content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  }

  // Waits for the paste command to be handled in `rfh`, and returns the text
  // pasted into the textarea added by AddFocusedTextarea().
  content::EvalJsResult GetPastedText(content::RenderFrameHost* rfh) {
    // Don't use a user gesture, as activating `rfh` before it handles the
    // paste command could authorize reading the clipboard.
    return content::EvalJs(rfh, "pastedText",
                           content::EXECUTE_SCRIPT_NO_USER_GESTURE);
  }

  // Gives the page containing `rfh` focus again without changing which of its
  // frames is focused, since the page loses focus whenever its browser window
  // is deactivated, e.g. by another test's window when tests run in parallel.
  void FocusPage(content::RenderFrameHost* rfh) {
    rfh->GetRenderWidgetHost()->Focus();
  }
};

// Verify that a frame still needs to be focused in order to read the
// clipboard even if it has transient user activation.
//
// TODO(https://crbug.com/553327084): Disabled to land a revert for a related
// fix (https://crbug.com/544222453)
IN_PROC_BROWSER_TEST_F(ChromeContentBrowserClientClipboardTest,
                       DISABLED_PasteAllowedByActivation_RequiresFrameFocus) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_url));

  content::RenderFrameHost* rfh = browser()
                                      ->tab_strip_model()
                                      ->GetActiveWebContents()
                                      ->GetPrimaryMainFrame();

  // Arm transient user activation via ExecJs's synthetic user gesture.
  ASSERT_TRUE(content::ExecJs(rfh, "// no-op"));
  rfh->GetRenderWidgetHost()->Focus();
  ASSERT_TRUE(rfh->HasTransientUserActivation());

  // Activation on a focused frame is allowed.
  EXPECT_TRUE(rfh->IsFocused());
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));

  // Blur does not clear transient activation, but an unfocused frame must not
  // be allowed to read the clipboard on activation alone.
  rfh->GetRenderWidgetHost()->Blur();
  EXPECT_FALSE(rfh->IsFocused());
  EXPECT_TRUE(rfh->HasTransientUserActivation());
  EXPECT_FALSE(IsClipboardPasteAllowed(rfh));

  // Restoring focus allows clipboard access again.
  rfh->GetRenderWidgetHost()->Focus();
  EXPECT_TRUE(rfh->IsFocused());
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));
}

// Verifies that even when persistent clipboard permission is granted,
// IsClipboardPasteAllowed requires the requesting frame to be focused.
// If a page loses focus (e.g., when a popup window is opened), clipboard
// access is disallowed until focus is restored.
IN_PROC_BROWSER_TEST_F(ChromeContentBrowserClientClipboardTest,
                       PasteAllowedByPermission_RequiresFrameFocus) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_url));

  content::RenderFrameHost* rfh = browser()
                                      ->tab_strip_model()
                                      ->GetActiveWebContents()
                                      ->GetPrimaryMainFrame();
  SetPermission(test_url, ContentSettingsType::CLIPBOARD_READ_WRITE,
                CONTENT_SETTING_ALLOW);
  rfh->GetRenderWidgetHost()->Focus();

  // Active, focused foreground tab with permission granted returns true.
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));

  // Even with permission granted, clipboard access is disallowed while
  // unfocused.
  rfh->GetRenderWidgetHost()->Blur();
  EXPECT_FALSE(rfh->IsFocused());
  EXPECT_FALSE(IsClipboardPasteAllowed(rfh));

  // Restoring focus allows clipboard access again.
  rfh->GetRenderWidgetHost()->Focus();
  EXPECT_TRUE(rfh->IsFocused());
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));
}

IN_PROC_BROWSER_TEST_F(ChromeContentBrowserClientClipboardTest,
                       PasteAllowedByPermission_FocusEmulation) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/iframe.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_url));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* parent_rfh = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_rfh = content::ChildFrameAt(parent_rfh, 0);
  ASSERT_TRUE(child_rfh);

  SetPermission(test_url, ContentSettingsType::CLIPBOARD_READ_WRITE,
                CONTENT_SETTING_ALLOW);
  parent_rfh->GetRenderWidgetHost()->Blur();
  EXPECT_FALSE(parent_rfh->IsFocused());
  EXPECT_FALSE(IsClipboardPasteAllowed(parent_rfh));

  {
    content::ScopedPageFocusOverride focus_override(web_contents);
    EXPECT_TRUE(parent_rfh->IsFocused());
    EXPECT_TRUE(IsClipboardPasteAllowed(parent_rfh));
    EXPECT_FALSE(child_rfh->IsFocused());
  }

  EXPECT_FALSE(parent_rfh->IsFocused());
  EXPECT_FALSE(IsClipboardPasteAllowed(parent_rfh));
}

IN_PROC_BROWSER_TEST_F(ChromeContentBrowserClientClipboardTest,
                       FocusEmulationDoesNotPropagateToCrossProcessFrame) {
  content::RenderFrameHost* parent_rfh = nullptr;
  content::RenderFrameHost* child_rfh = nullptr;
  ASSERT_NO_FATAL_FAILURE(
      NavigateToPageWithCrossOriginIframe(&parent_rfh, &child_rfh));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  parent_rfh->GetRenderWidgetHost()->Focus();
  ASSERT_TRUE(content::ExecJs(parent_rfh,
                              "document.querySelector('iframe').focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_NE(parent_rfh->GetRenderWidgetHost(),
            child_rfh->GetRenderWidgetHost());
  ASSERT_TRUE(child_rfh->IsFocused());

  parent_rfh->GetRenderWidgetHost()->Blur();
  EXPECT_FALSE(parent_rfh->IsFocused());
  EXPECT_FALSE(child_rfh->IsFocused());

  {
    content::ScopedPageFocusOverride focus_override(web_contents);
    EXPECT_TRUE(parent_rfh->IsFocused());
    EXPECT_FALSE(child_rfh->IsFocused());
  }

  EXPECT_FALSE(parent_rfh->IsFocused());
  EXPECT_FALSE(child_rfh->IsFocused());
}

// Verifies that IsClipboardPasteAllowed mirrors Blink's Document::hasFocus()
// for subframes:
// - Unfocused child iframes are blocked from reading the clipboard.
// - Focused child iframes are allowed to read the clipboard.
// - When a child iframe is focused, its ancestor main frame is also allowed.
// - When the top-level tab loses focus, all frames are blocked.
IN_PROC_BROWSER_TEST_F(ChromeContentBrowserClientClipboardTest,
                       PasteAllowedByPermission_Subframes) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/iframe.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), test_url));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* parent_rfh = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_rfh = content::ChildFrameAt(parent_rfh, 0);
  ASSERT_TRUE(child_rfh);

  SetPermission(test_url, ContentSettingsType::CLIPBOARD_READ_WRITE,
                CONTENT_SETTING_ALLOW);
  parent_rfh->GetRenderWidgetHost()->Focus();

  // An unfocused child iframe is not allowed to read the clipboard.
  EXPECT_FALSE(child_rfh->IsFocused());
  EXPECT_FALSE(IsClipboardPasteAllowed(child_rfh));

  // Focusing the child iframe in the frame tree allows clipboard access.
  ASSERT_TRUE(content::ExecJs(parent_rfh,
                              "document.getElementById('test').focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(content::ExecJs(child_rfh, "window.focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_TRUE(child_rfh->IsFocused());
  EXPECT_TRUE(IsClipboardPasteAllowed(child_rfh));

  // When a child iframe is focused, its ancestor main frame is also allowed.
  EXPECT_TRUE(parent_rfh->IsFocused());
  EXPECT_TRUE(IsClipboardPasteAllowed(parent_rfh));

  // When the top-level tab loses focus, both child and parent are blocked.
  child_rfh->GetRenderWidgetHost()->Blur();
  EXPECT_FALSE(child_rfh->IsFocused());
  EXPECT_FALSE(IsClipboardPasteAllowed(child_rfh));
  EXPECT_FALSE(parent_rfh->IsFocused());
  EXPECT_FALSE(IsClipboardPasteAllowed(parent_rfh));
}

// Verifies that chrome-untrusted:// pages holding an auto-granted clipboard
// permission are subject to the same frame focus requirement as standard web
// pages. chrome-untrusted:// pages render untrustworthy content and must not
// get more clipboard access than an ordinary page with the same grant
// (see docs/webui/chrome_untrusted.md).
IN_PROC_BROWSER_TEST_F(
    ChromeContentBrowserClientClipboardTest,
    PasteAllowedByPermission_UntrustedWebUIRequiresFrameFocus) {
  content::AddUntrustedDataSource(browser()->GetProfile(), "test-host");
  GURL untrusted_url =
      content::GetChromeUntrustedUIURL("test-host/title1.html");

  // Grant the clipboard permission the same way production untrusted WebUIs
  // receive it (e.g. TerminalSource): auto-granted via WebUIAllowlist.
  WebUIAllowlist::GetOrCreate(browser()->GetProfile())
      ->RegisterAutoGrantedPermission(
          url::Origin::Create(untrusted_url),
          ContentSettingsType::CLIPBOARD_READ_WRITE);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), untrusted_url));
  content::RenderFrameHost* rfh = browser()
                                      ->tab_strip_model()
                                      ->GetActiveWebContents()
                                      ->GetPrimaryMainFrame();
  ASSERT_FALSE(rfh->HasTransientUserActivation());

  // The granted permission allows clipboard access while focused.
  rfh->GetRenderWidgetHost()->Focus();
  EXPECT_TRUE(rfh->IsFocused());
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));

  // Unlike trusted WebUI pages, chrome-untrusted:// pages are not exempt from
  // the focus requirement, so clipboard access is disallowed while unfocused.
  rfh->GetRenderWidgetHost()->Blur();
  EXPECT_FALSE(rfh->IsFocused());
  EXPECT_FALSE(IsClipboardPasteAllowed(rfh));

  // Restoring focus allows clipboard access again.
  rfh->GetRenderWidgetHost()->Focus();
  EXPECT_TRUE(rfh->IsFocused());
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));
}

// Verifies that trusted WebUI pages (chrome://) with a granted clipboard
// permission may access clipboard data without frame focus. Trusted WebUI
// system apps invoke clipboard commands via context menus, background UIs,
// or standalone windows where the page lacks focus.
IN_PROC_BROWSER_TEST_F(
    ChromeContentBrowserClientClipboardTest,
    PasteAllowedByPermission_TrustedWebUIDoesNotRequireFrameFocus) {
  GURL webui_url(chrome::kChromeUIVersionURL);
  WebUIAllowlist::GetOrCreate(browser()->GetProfile())
      ->RegisterAutoGrantedPermission(
          url::Origin::Create(webui_url),
          ContentSettingsType::CLIPBOARD_READ_WRITE);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), webui_url));
  content::RenderFrameHost* rfh = browser()
                                      ->tab_strip_model()
                                      ->GetActiveWebContents()
                                      ->GetPrimaryMainFrame();
  ASSERT_FALSE(rfh->HasTransientUserActivation());

  // Trusted WebUI pages may access the clipboard even while unfocused.
  rfh->GetRenderWidgetHost()->Blur();
  EXPECT_FALSE(rfh->IsFocused());
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));
}

#if BUILDFLAG(ENABLE_DEVTOOLS_FRONTEND)
// Verifies that local DevTools frontends have auto-granted clipboard permission
// and may access clipboard data without frame focus.
IN_PROC_BROWSER_TEST_F(
    ChromeContentBrowserClientClipboardTest,
    PasteAllowedByPermission_LocalDevToolsDoesNotRequireFrameFocus) {
  GURL local_devtools_url("devtools://devtools/blank");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), local_devtools_url));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  ASSERT_FALSE(rfh->HasTransientUserActivation());

  EXPECT_TRUE(web_contents->GetOrCreateWebPreferences().clipboard_focus_exempt);
  EXPECT_EQ(
      "granted",
      content::EvalJs(rfh,
                      "navigator.permissions.query({name: 'clipboard-read'})"
                      ".then(status => status.state)",
                      content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  rfh->GetRenderWidgetHost()->Blur();
  EXPECT_FALSE(rfh->IsFocused());
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));
}

// Verifies that remote DevTools frontends do not receive auto-granted clipboard
// permission and are subject to the frame focus requirement even when clipboard
// permission is explicitly granted.
IN_PROC_BROWSER_TEST_F(
    ChromeContentBrowserClientClipboardTest,
    PasteAllowedByPermission_RemoteDevToolsRequiresFrameFocus) {
  ASSERT_TRUE(embedded_test_server()->Start());
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kCustomDevtoolsFrontend,
      embedded_test_server()->GetURL("/").spec());

  const GURL remote_url(
      "devtools://devtools-remote/remote/serve_rev/@12345/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), remote_url));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  ASSERT_FALSE(rfh->HasTransientUserActivation());

  EXPECT_FALSE(
      web_contents->GetOrCreateWebPreferences().clipboard_focus_exempt);
  EXPECT_EQ(
      "prompt",
      content::EvalJs(rfh,
                      "navigator.permissions.query({name: 'clipboard-read'})"
                      ".then(status => status.state)",
                      content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  // Without an explicit grant, clipboard paste is disallowed even when
  // focused.
  rfh->GetRenderWidgetHost()->Focus();
  EXPECT_TRUE(rfh->IsFocused());
  EXPECT_FALSE(IsClipboardPasteAllowed(rfh));

  // With an explicit grant, clipboard paste is allowed while focused, but
  // disallowed while unfocused.
  SetPermission(remote_url, ContentSettingsType::CLIPBOARD_READ_WRITE,
                CONTENT_SETTING_ALLOW);
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));

  rfh->GetRenderWidgetHost()->Blur();
  EXPECT_FALSE(rfh->IsFocused());
  EXPECT_FALSE(IsClipboardPasteAllowed(rfh));
  EXPECT_EQ("NotAllowedError",
            content::EvalJs(rfh,
                            "navigator.clipboard.readText().then("
                            "() => 'allowed', e => e.name)",
                            content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  rfh->GetRenderWidgetHost()->Focus();
  EXPECT_TRUE(rfh->IsFocused());
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));

  SetPermission(remote_url, ContentSettingsType::CLIPBOARD_READ_WRITE,
                CONTENT_SETTING_DEFAULT);
}

// Verifies that an untrusted DevTools document under the devtools://devtools
// origin (e.g. a non-local path) is still subject to the frame focus
// requirement even though devtools://devtools is in WebUIAllowlist.
IN_PROC_BROWSER_TEST_F(
    ChromeContentBrowserClientClipboardTest,
    PasteAllowedByPermission_UntrustedDevToolsPathRequiresFrameFocus) {
  const GURL untrusted_url(
      "devtools://devtools/remote/serve_rev/@12345/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), untrusted_url));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  ASSERT_FALSE(rfh->HasTransientUserActivation());

  EXPECT_FALSE(
      web_contents->GetOrCreateWebPreferences().clipboard_focus_exempt);

  rfh->GetRenderWidgetHost()->Blur();
  EXPECT_FALSE(rfh->IsFocused());
  EXPECT_FALSE(IsClipboardPasteAllowed(rfh));
  EXPECT_EQ("NotAllowedError",
            content::EvalJs(rfh,
                            "navigator.clipboard.readText().then("
                            "() => 'allowed', e => e.name)",
                            content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  rfh->GetRenderWidgetHost()->Focus();
  EXPECT_TRUE(rfh->IsFocused());
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));
}
#endif  // BUILDFLAG(ENABLE_DEVTOOLS_FRONTEND)

// Browser-issued paste (e.g. macOS Edit > Paste) serves as user activation,
// allowing clipboard access without prior activation.
// (https://crbug.com/559872994)
IN_PROC_BROWSER_TEST_F(ChromeContentBrowserClientClipboardTest,
                       PasteAllowedByPasteCommand_MainFrame) {
  content::BrowserTestClipboardScope clipboard;
  clipboard.SetText(std::string(kPastedText));
  content::RenderFrameHost* rfh = nullptr;
  ASSERT_NO_FATAL_FAILURE(NavigateToPageWithFocusedTextarea(&rfh));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  FocusPage(rfh);
  ASSERT_TRUE(rfh->IsFocused());
  ASSERT_FALSE(rfh->HasTransientUserActivation());
  ASSERT_FALSE(web_contents->HasRecentInteraction());
  ASSERT_FALSE(IsClipboardPasteAllowed(rfh));

  web_contents->Paste();
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));
  EXPECT_EQ(kPastedText, GetPastedText(rfh));
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  EXPECT_TRUE(web_contents->HasRecentInteraction());
}

// Browser-issued paste and match style serves as user activation, allowing
// clipboard access without prior activation. (https://crbug.com/559872994)
IN_PROC_BROWSER_TEST_F(ChromeContentBrowserClientClipboardTest,
                       PasteAllowedByPasteAndMatchStyleCommand_MainFrame) {
  content::BrowserTestClipboardScope clipboard;
  clipboard.SetText(std::string(kPastedText));
  content::RenderFrameHost* rfh = nullptr;
  ASSERT_NO_FATAL_FAILURE(NavigateToPageWithFocusedTextarea(&rfh));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  FocusPage(rfh);
  ASSERT_TRUE(rfh->IsFocused());
  ASSERT_FALSE(rfh->HasTransientUserActivation());
  ASSERT_FALSE(web_contents->HasRecentInteraction());
  ASSERT_FALSE(IsClipboardPasteAllowed(rfh));

  web_contents->PasteAndMatchStyle();
  EXPECT_TRUE(IsClipboardPasteAllowed(rfh));
  EXPECT_EQ(kPastedText, GetPastedText(rfh));
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  EXPECT_TRUE(web_contents->HasRecentInteraction());
}

// Browser-issued paste in a cross-origin iframe serves as user activation,
// allowing clipboard access without prior activation.
// (https://crbug.com/559872994)
IN_PROC_BROWSER_TEST_F(ChromeContentBrowserClientClipboardTest,
                       PasteAllowedByPasteCommand_CrossOriginSubframe) {
  content::BrowserTestClipboardScope clipboard;
  clipboard.SetText(std::string(kPastedText));
  content::RenderFrameHost* parent_rfh = nullptr;
  content::RenderFrameHost* child_rfh = nullptr;
  ASSERT_NO_FATAL_FAILURE(
      NavigateToPageWithCrossOriginIframe(&parent_rfh, &child_rfh));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  parent_rfh->GetRenderWidgetHost()->Focus();
  // If the page wasn't focused when the iframe loaded, e.g. because another
  // test's window was active, focusing the page makes the iframe's renderer
  // focus the main frame. Wait for that before focusing the iframe, so that it
  // can't override focusing the iframe.
  ASSERT_TRUE(
      content::ExecJs(child_rfh, "", content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(content::ExecJs(parent_rfh,
                              "document.querySelector('iframe').focus();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_NO_FATAL_FAILURE(AddFocusedTextarea(child_rfh));
  FocusPage(parent_rfh);
  ASSERT_TRUE(child_rfh->IsFocused());
  ASSERT_FALSE(parent_rfh->HasTransientUserActivation());
  ASSERT_FALSE(child_rfh->HasTransientUserActivation());
  ASSERT_FALSE(web_contents->HasRecentInteraction());
  ASSERT_FALSE(IsClipboardPasteAllowed(child_rfh));

  web_contents->Paste();
  EXPECT_TRUE(IsClipboardPasteAllowed(child_rfh));
  EXPECT_EQ(kPastedText, GetPastedText(child_rfh));
  EXPECT_FALSE(parent_rfh->HasTransientUserActivation());
  EXPECT_FALSE(child_rfh->HasTransientUserActivation());
  EXPECT_TRUE(web_contents->HasRecentInteraction());
}

struct BundledCodeCacheClientTestParams {
  const char* test_suffix;
  bool bundled_code_cache_enabled;
  bool ntp_bundled_code_cache_enabled;
};

class BundledCodeCacheChromeContentBrowserClientTest
    : public InProcessBrowserTest,
      public testing::WithParamInterface<BundledCodeCacheClientTestParams> {
 public:
  BundledCodeCacheChromeContentBrowserClientTest() {
    feature_list_.InitWithFeatureStates(
        {{features::kWebUIBundledCodeCache,
          GetParam().bundled_code_cache_enabled},
         {features::kWebUIBundledCodeCacheForNewTabPage,
          GetParam().ntp_bundled_code_cache_enabled}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Assert top-chrome and New Tab Page webui renderers disallow v8 feature flag
// overrides only when their bundled webui code cache features are enabled.
IN_PROC_BROWSER_TEST_P(BundledCodeCacheChromeContentBrowserClientTest,
                       ConfiguresRendererForDisallowV8FeatureOverrides) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL top_chrome_url1(chrome::kChromeUITabSearchURL);
  const GURL top_chrome_url2 = ReadingListUIConfig::GetURL();
  const GURL non_top_chrome_url1(chrome::kChromeUISettingsURL);
  const GURL non_top_chrome_url2(
      embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(UsesTopChromeWebUIProcess(top_chrome_url1));
  EXPECT_TRUE(UsesTopChromeWebUIProcess(top_chrome_url2));
  EXPECT_FALSE(UsesTopChromeWebUIProcess(non_top_chrome_url1));
  EXPECT_FALSE(UsesTopChromeWebUIProcess(non_top_chrome_url2));

  // Disallow V8 feature flag overrides should apply only to opted-in WebUI
  // sites whose bundled code cache features are enabled.
  auto navigate_and_expect_policy_result = [this](const GURL& url,
                                                  bool expectation) {
    content::RenderFrameHost* rfh =
        ui_test_utils::NavigateToURL(browser(), url);
    EXPECT_EQ(expectation, rfh->GetProcess()->DisallowV8FeatureFlagOverrides());
  };
  navigate_and_expect_policy_result(top_chrome_url1,
                                    GetParam().bundled_code_cache_enabled);
  navigate_and_expect_policy_result(top_chrome_url2,
                                    GetParam().bundled_code_cache_enabled);
  navigate_and_expect_policy_result(non_top_chrome_url1, false);
  navigate_and_expect_policy_result(non_top_chrome_url2, false);
#if BUILDFLAG(ENABLE_WEBUI_NTP)
#if BUILDFLAG(ENABLE_WEBUI_GENERATE_CODE_CACHE)
  const bool expect_ntp_disallow_overrides =
      GetParam().bundled_code_cache_enabled &&
      GetParam().ntp_bundled_code_cache_enabled;
#else
  const bool expect_ntp_disallow_overrides = false;
#endif
  navigate_and_expect_policy_result(chrome::ChromeUINewTabPageURLAsGURL(),
                                    expect_ntp_disallow_overrides);
#endif
}

INSTANTIATE_TEST_SUITE_P(
    ,
    BundledCodeCacheChromeContentBrowserClientTest,
    ::testing::Values(
        BundledCodeCacheClientTestParams{"BundledCodeCacheDisabled_NtpEnabled",
                                         false, true},
        BundledCodeCacheClientTestParams{"BundledCodeCacheEnabled_NtpDisabled",
                                         true, false},
        BundledCodeCacheClientTestParams{"BundledCodeCacheEnabled_NtpEnabled",
                                         true, true}),
    [](const ::testing::TestParamInfo<
        BundledCodeCacheChromeContentBrowserClientTest::ParamType>& info) {
      return info.param.test_suffix;
    });

class DevToolsOverridesThirdPartyCookiesBrowserTest
    : public InProcessBrowserTest,
      public content::TestDevToolsProtocolClient {
 public:
  DevToolsOverridesThirdPartyCookiesBrowserTest()
      : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
    // This feature must be enabled to align the behavior in the test with the
    // actual behavior in the branded-build. Related bug: crbug.com/385032014.
    feature_list_.InitAndEnableFeature(
        extensions_features::kForceWebRequestProxyForTest);
#endif
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.AddDefaultHandlers(GetChromeTestDataDir());
    ASSERT_TRUE(https_server_.Start());

    // Open DevTools and enable network agent.
    AttachToWebContents(web_contents());
    SendCommandAsync("Network.enable");
  }

  void TearDownOnMainThread() override {
    DetachProtocolClient();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  content::WebContents* web_contents() const {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

  GURL GetURL(std::string_view host) { return https_server_.GetURL(host, "/"); }

  void NavigateToPageWithFrame(std::string_view host,
                               BrowserWindowInterface* browser_ptr = nullptr) {
    GURL main_url(https_server_.GetURL(host, "/iframe.html"));
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser_ptr ? browser_ptr : browser(), main_url));
  }

  void NavigateFrameTo(std::string_view host, std::string_view path) {
    GURL page = https_server_.GetURL(host, path);
    EXPECT_TRUE(NavigateIframeToURL(web_contents(), "test", page));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  net::EmbeddedTestServer https_server_;
};

IN_PROC_BROWSER_TEST_F(DevToolsOverridesThirdPartyCookiesBrowserTest,
                       DevToolsForceDisableTPC) {
  const std::string_view kHostA = "a.test";
  const std::string_view kHostB = "b.test";
  // Apply devtools overrides to enable 3pc restriction.
  base::DictValue command_params;
  command_params.Set("enableThirdPartyCookieRestriction", true);
  SendCommandSync("Network.setCookieControls", std::move(command_params));

  NavigateToPageWithFrame(kHostA);
  // Navigate iframe to a cross-site, cookie-setting endpoint, and verify that
  // setting 3pc should be blocked due to devtools overrides.
  NavigateFrameTo(kHostB, "/set-cookie?thirdparty=1;SameSite=None;Secure");
  EXPECT_EQ(content::GetCookies(browser()->GetProfile(), GetURL(kHostB)), "");

  SendCommandAsync("Network.disable");
  // The override should stop working and setting 3pc is re-allowed after
  // devtools is disabled.
  NavigateToPageWithFrame(kHostA);
  NavigateFrameTo(kHostB, "/set-cookie?thirdparty=1;SameSite=None;Secure");
  EXPECT_EQ(content::GetCookies(browser()->GetProfile(), GetURL(kHostB)),
            "thirdparty=1");
}

// This test opens two URLs using ContentBrowserClient::OpenURL. It expects the
// URLs to be opened in new tabs and activated, changing the active tabs after
// each call and increasing the tab count by 2.
IN_PROC_BROWSER_TEST_F(ChromeContentBrowserClientBrowserTest, OpenURL) {
  ChromeContentBrowserClient client;

  int previous_count = browser()->tab_strip_model()->count();

  GURL urls[] = {GURL("https://www.google.com"),
                 GURL("https://www.chromium.org")};

  for (const GURL& url : urls) {
    content::OpenURLParams params =
        content::OpenURLParams::CreateBrowserInitiated(
            url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
    // TODO(peter): We should have more in-depth browser tests for the window
    // opening functionality, which also covers Android. This test can currently
    // only be ran on platforms where OpenURL is implemented synchronously.
    // See https://crbug.com/41156995.
    base::test::TestFuture<content::WebContents*> opened_contents;
    scoped_refptr<content::SiteInstance> site_instance =
        content::SiteInstance::Create(browser()->GetProfile());
    client.OpenURL(site_instance.get(), params, opened_contents.GetCallback());

    content::WebContents* web_contents = opened_contents.Get();
    EXPECT_TRUE(web_contents);

    content::WebContents* active_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    EXPECT_EQ(web_contents, active_contents);
    EXPECT_EQ(url, active_contents->GetVisibleURL());
  }

  EXPECT_EQ(previous_count + 2, browser()->tab_strip_model()->count());
}

class InstantNTPURLRewriteBrowserTest : public InProcessBrowserTest,
                                        public InstantTestBase {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch("ignore-certificate-errors");
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(https_test_server().Start());
  }

  void InstallTemplateURLWithNewTabPage(GURL new_tab_page_url) {
    SetupInstant(browser()->GetProfile(), GURL("http://foo.com/url"),
                 new_tab_page_url);
  }
};

IN_PROC_BROWSER_TEST_F(InstantNTPURLRewriteBrowserTest,
                       UberURLHandler_InstantExtendedNewTabPage) {
  const GURL& url_original = chrome::ChromeUINewTabURLAsGURL();
  const GURL url_rewritten =
      https_test_server().GetURL("localhost", "/title1.html");
  InstallTemplateURLWithNewTabPage(url_rewritten);
  ASSERT_TRUE(base::FieldTrialList::CreateFieldTrial(
      "InstantExtended", "Group1 use_cacheable_ntp:1"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url_original));

  content::NavigationEntry* entry = browser()
                                        ->tab_strip_model()
                                        ->GetActiveWebContents()
                                        ->GetController()
                                        .GetLastCommittedEntry();
  ASSERT_NE(nullptr, entry);
  EXPECT_EQ(url_rewritten, entry->GetURL());
  EXPECT_EQ(url_original, entry->GetVirtualURL());
}

}  // namespace
