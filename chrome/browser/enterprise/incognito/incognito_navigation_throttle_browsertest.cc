// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "chrome/browser/enterprise/incognito/incognito_navigation_throttle.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/extensions/navigation_extension_enabler.h"
#include "chrome/browser/sync/test/integration/extensions_helper.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_config.h"
#include "chrome/browser/ui/webui/top_chrome/untrusted_top_chrome_web_ui_controller.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/content_features.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"

using testing::NotNull;

namespace enterprise_incognito {

const char16_t kSimplePageContent[] = u"Basic html test.";
const char kBlockingPageContentSingular[] =
    "To use Incognito, your organization requires an extension";
const char kBlockingPageContentPlural[] =
    "To use Incognito, your organization requires some extensions";
const char kMissingPageContentSingular[] = "Can’t find extension";
const char kMissingPageContentPlural[] = "Can’t find extensions";

class IncognitoNavigationThrottleBrowserTest
    : public extensions::ExtensionBrowserTest {
 protected:
  IncognitoNavigationThrottleBrowserTest() = default;
  ~IncognitoNavigationThrottleBrowserTest() override = default;

  void SetUpInProcessBrowserTestFixture() override {
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void SetUpOnMainThread() override {
    embedded_test_server()->AddDefaultHandlers(
        base::FilePath(FILE_PATH_LITERAL("content/test/data")));
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  const extensions::Extension* InstallExtension() {
    extension_ =
        LoadExtension(test_data_dir_.AppendASCII("api_test/proxy/system"));
    registry_ = extensions::ExtensionRegistry::Get(profile());
    EXPECT_TRUE(registry_->enabled_extensions().Contains(extension_->id()));
    return extension_.get();
  }

  void SetMandatoryExtensionsForIncognitoNavigation(
      const std::vector<std::string>& extensions) {
    base::ListValue values;
    for (const auto& ids : extensions) {
      values.Append(ids);
    }
    policy::PolicyMap policies;
    policies.Set(policy::key::kMandatoryExtensionsForIncognitoNavigation,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(std::move(values)),
                 nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

  bool IsPageWithContentLoaded(BrowserWindowInterface* browser,
                               const std::u16string& text) {
    if (!browser) {
      return false;
    }
    return 1 == ui_test_utils::FindInPage(
                    browser->GetTabStripModel()->GetActiveWebContents(), text,
                    /*forward=*/false,
                    /*case_sensitive=*/false,
                    /*ordinal*/ nullptr,
                    /*selection_rect=*/nullptr);
  }

  void NavigateToSimplePage(BrowserWindowInterface* browser) {
    GURL url(embedded_test_server()->GetURL("/simple_page.html"));
    ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
        browser, url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  }

  bool IsSimplePageSown(BrowserWindowInterface* browser) {
    return IsPageWithContentLoaded(browser, kSimplePageContent);
  }

  // Checks that an HTML page which informs the user that navigation is blocked
  // because `extensions` were not allowed to run in Incognito. The method also
  // verifies that the correct singular/plural form of the text is shown,
  // depending on  the size of `extensions`.
  bool IsUnallowedExtensionsBlockingPageSown(
      BrowserWindowInterface* browser,
      const std::vector<std::string>& extensions) {
    return VerifyContentExistsInPage(browser,
                                     extensions.size() > 1
                                         ? kBlockingPageContentPlural
                                         : kBlockingPageContentSingular,
                                     extensions);
  }

  // Checks that an HTML page which informs the user that navigation is blocked
  // because `extensions` are not installed in the browser. The method also
  // verifies that the correct singular/plural form of the text is shown,
  // depending on  the size of `extensions`.
  bool IsMissingExtensionsBlockingPageSown(
      BrowserWindowInterface* browser,
      const std::vector<std::string>& extensions) {
    return VerifyContentExistsInPage(browser,
                                     extensions.size() > 1
                                         ? kMissingPageContentPlural
                                         : kMissingPageContentSingular,
                                     extensions);
  }

  BrowserWindowInterface* incognito_browser() {
    if (!incognito_browser_) {
      incognito_browser_ = CreateIncognitoBrowser();
    }
    return incognito_browser_.get();
  }

 private:
  bool VerifyContentExistsInPage(
      BrowserWindowInterface* browser,
      const std::string& page_heading,
      const std::vector<std::string>& extension_names_or_ids) {
    if (!IsPageWithContentLoaded(browser, base::UTF8ToUTF16(page_heading))) {
      return false;
    }
    for (const auto& ext : extension_names_or_ids) {
      if (!IsPageWithContentLoaded(browser, base::UTF8ToUTF16(ext))) {
        return false;
      }
    }
    return true;
  }

  scoped_refptr<const extensions::Extension> extension_;
  raw_ptr<extensions::ExtensionRegistry, AcrossTasksDanglingUntriaged>
      registry_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  raw_ptr<BrowserWindowInterface, AcrossTasksDanglingUntriaged>
      incognito_browser_ = nullptr;
};

// TODO(crbug.com/406464640): leaks flakily on LSAN bots.
#if defined(LEAK_SANITIZER)
#define MAYBE_PolicySetBlockingExtension DISABLED_PolicySetBlockingExtension
#else
#define MAYBE_PolicySetBlockingExtension PolicySetBlockingExtension
#endif
// Verify that when the `MandatoryExtensionsForIncognitoNavigation` policy is
// set, Incognito mode can only be used if the user allows the configured
// mandatory extensions to run in Incognito.
IN_PROC_BROWSER_TEST_F(IncognitoNavigationThrottleBrowserTest,
                       MAYBE_PolicySetBlockingExtension) {
  const extensions::Extension* extension = InstallExtension();
  ASSERT_THAT(extension, NotNull());

  SetMandatoryExtensionsForIncognitoNavigation({extension->id()});

  // Verify that the primary profile is not affected.
  NavigateToSimplePage(browser());
  EXPECT_TRUE(IsSimplePageSown(browser()));

  // Verify that Incognito mode is blocked.
  NavigateToSimplePage(incognito_browser());
  EXPECT_TRUE(IsUnallowedExtensionsBlockingPageSown(incognito_browser(),
                                                    {extension->name()}));

  // Allow the extension to run in Incognito and verify that navigation in
  // Incognito mode is allowed.
  extensions::util::SetIsIncognitoEnabled(extension->id(), profile(),
                                          /*enabled=*/true);
  NavigateToSimplePage(incognito_browser());
  EXPECT_TRUE(IsSimplePageSown(incognito_browser()));

  // Disallow the extension to run in Incognito and verify that navigaion is
  // again blocked.
  extensions::util::SetIsIncognitoEnabled(extension->id(),
                                          browser()->GetProfile(),
                                          /*enabled=*/false);
  NavigateToSimplePage(incognito_browser());
  EXPECT_TRUE(IsUnallowedExtensionsBlockingPageSown(incognito_browser(),
                                                    {extension->name()}));
}

// Verify that Incognito mode can be used when the policy is not set.
IN_PROC_BROWSER_TEST_F(IncognitoNavigationThrottleBrowserTest, PolicyNotSet) {
  NavigateToSimplePage(incognito_browser());
  EXPECT_TRUE(IsSimplePageSown(incognito_browser()));
}

// Verify that Incognito mode can be used if the extension configured via the
// `MandatoryExtensionsForIncognitoNavigation` policy is uninstalled.
IN_PROC_BROWSER_TEST_F(IncognitoNavigationThrottleBrowserTest,
                       ExtensionUninstalled) {
  const extensions::Extension* extension = InstallExtension();

  SetMandatoryExtensionsForIncognitoNavigation({extension->id()});

  // Incognito mode is blocked.
  NavigateToSimplePage(incognito_browser());
  EXPECT_TRUE(IsUnallowedExtensionsBlockingPageSown(incognito_browser(),
                                                    {extension->name()}));

  // Incognito mode is allowed.
  UninstallExtension(extension->id());
  NavigateToSimplePage(incognito_browser());
  EXPECT_TRUE(IsMissingExtensionsBlockingPageSown(incognito_browser(),
                                                  {extension->id()}));
}

IN_PROC_BROWSER_TEST_F(IncognitoNavigationThrottleBrowserTest,
                       MissingExtensionsPluralForm) {
  std::vector<std::string> extensions = {"aaaa", "bbbbb"};
  SetMandatoryExtensionsForIncognitoNavigation(extensions);
  NavigateToSimplePage(incognito_browser());
  EXPECT_TRUE(
      IsMissingExtensionsBlockingPageSown(incognito_browser(), extensions));
}

namespace {

constexpr char kTestDedicatedTopChromeHost[] = "test-dedicated-top-chrome";
constexpr char kTestUntrustedTopChromeURL[] =
    "chrome-untrusted://test-untrusted-top-chrome/";

content::WebUIDataSource* AddTestHtmlDataSource(
    content::BrowserContext* browser_context,
    const std::string& source_name) {
  content::WebUIDataSource* source =
      content::WebUIDataSource::CreateAndAdd(browser_context, source_name);
  source->SetRequestFilter(
      base::BindRepeating([](const std::string& path) { return true; }),
      base::BindRepeating(
          [](const std::string& path,
             content::WebUIDataSource::GotDataCallback callback) {
            std::move(callback).Run(
                base::MakeRefCounted<base::RefCountedString>(
                    "<html><body>Top Chrome Test</body></html>"));
          }));
  return source;
}

class TestTopChromeWebUIController : public TopChromeWebUIController {
 public:
  explicit TestTopChromeWebUIController(content::WebUI* web_ui)
      : TopChromeWebUIController(web_ui) {
    AddTestHtmlDataSource(web_ui->GetWebContents()->GetBrowserContext(),
                          kTestDedicatedTopChromeHost);
  }

  static std::string_view GetWebUIName() { return "TestTopChrome"; }
};

class TestUntrustedTopChromeWebUIController
    : public UntrustedTopChromeWebUIController {
 public:
  explicit TestUntrustedTopChromeWebUIController(content::WebUI* web_ui)
      : UntrustedTopChromeWebUIController(web_ui) {
    content::WebUIDataSource* source =
        AddTestHtmlDataSource(web_ui->GetWebContents()->GetBrowserContext(),
                              kTestUntrustedTopChromeURL);
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::FrameSrc, "frame-src http: https:;");
  }

  static std::string_view GetWebUIName() { return "TestUntrustedTopChrome"; }
};

class TestDisabledTopChromeWebUIConfig
    : public DefaultTopChromeWebUIConfig<TestTopChromeWebUIController> {
 public:
  TestDisabledTopChromeWebUIConfig()
      : DefaultTopChromeWebUIConfig(content::kChromeUIScheme,
                                    kTestDisabledTopChromeHost) {}

  bool IsWebUIEnabled(content::BrowserContext* browser_context) override {
    return false;
  }

 private:
  static constexpr char kTestDisabledTopChromeHost[] =
      "test-disabled-top-chrome";
};

}  // namespace

IN_PROC_BROWSER_TEST_F(IncognitoNavigationThrottleBrowserTest,
                       Policy_AllowsTopChromeWebUI) {
  content::ScopedWebUIConfigRegistration dedicated_top_chrome_config(
      std::make_unique<
          DefaultTopChromeWebUIConfig<TestTopChromeWebUIController>>(
          content::kChromeUIScheme, kTestDedicatedTopChromeHost,
          TopChromeWebUIConfig::ProcessModel::kDedicatedProcess));
  static constexpr char kTestUntrustedTopChromeHost[] =
      "test-untrusted-top-chrome";
  content::ScopedWebUIConfigRegistration untrusted_top_chrome_config(
      std::make_unique<
          DefaultTopChromeWebUIConfig<TestUntrustedTopChromeWebUIController>>(
          content::kChromeUIUntrustedScheme, kTestUntrustedTopChromeHost));
  content::ScopedWebUIConfigRegistration disabled_top_chrome_config(
      std::make_unique<TestDisabledTopChromeWebUIConfig>());

  const extensions::Extension* extension = InstallExtension();
  SetMandatoryExtensionsForIncognitoNavigation({extension->id()});

  // Incognito mode is blocked.
  NavigateToSimplePage(incognito_browser());
  EXPECT_TRUE(IsUnallowedExtensionsBlockingPageSown(incognito_browser(),
                                                    {extension->name()}));

  // Incognito-enabled Top Chrome WebUIs are allowed regardless of process model
  // or scheme. `content::NavigateToURL()` also asserts that each navigation
  // commits without an error page.
  static constexpr char kTestDedicatedTopChromeURL[] =
      "chrome://test-dedicated-top-chrome/";
  content::WebContents* web_contents =
      incognito_browser()->GetTabStripModel()->GetActiveWebContents();
  for (const char* url_str :
       {chrome::kChromeUITabSearchURL, kTestDedicatedTopChromeURL,
        kTestUntrustedTopChromeURL}) {
    const GURL top_chrome_url(url_str);
    SCOPED_TRACE(top_chrome_url.spec());
    EXPECT_TRUE(content::NavigateToURL(web_contents, top_chrome_url));
    EXPECT_FALSE(IsUnallowedExtensionsBlockingPageSown(incognito_browser(),
                                                       {extension->name()}));
  }

  // Embedded web frames inside an allowed `chrome-untrusted://` Top Chrome
  // WebUI are still checked and blocked by `IncognitoNavigationThrottle`.
  {
    ASSERT_TRUE(
        content::NavigateToURL(web_contents, GURL(kTestUntrustedTopChromeURL)));
    const GURL embedded_web_url =
        embedded_test_server()->GetURL("/simple_page.html");
    content::TestNavigationObserver observer(web_contents, 1);
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        content::JsReplace("const iframe = document.createElement('iframe');"
                           "iframe.src = $1;"
                           "document.body.appendChild(iframe);",
                           embedded_web_url)));
    observer.Wait();
    EXPECT_EQ(embedded_web_url, observer.last_navigation_url());
    EXPECT_FALSE(observer.last_navigation_succeeded());
    EXPECT_EQ(net::ERR_BLOCKED_BY_ADMINISTRATOR,
              observer.last_net_error_code());
  }

  // Non-Top Chrome WebUIs and disabled Top Chrome WebUIs are still blocked.
  static constexpr char kTestDisabledTopChromeURL[] =
      "chrome://test-disabled-top-chrome/";
  for (const char* url_str :
       {chrome::kChromeUIVersionURL, kTestDisabledTopChromeURL}) {
    const GURL blocked_url(url_str);
    SCOPED_TRACE(blocked_url.spec());
    ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
        incognito_browser(), blocked_url,
        ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
    EXPECT_TRUE(IsUnallowedExtensionsBlockingPageSown(incognito_browser(),
                                                      {extension->name()}));
  }
}

}  // namespace enterprise_incognito
