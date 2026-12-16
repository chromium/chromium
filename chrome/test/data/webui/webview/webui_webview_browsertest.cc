// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cmath>
#include <initializer_list>
#include <string_view>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/memory/ref_counted_memory.h"
#include "base/path_service.h"
#include "base/strings/string_split.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "build/config/coverage/buildflags.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/extensions/tab_helper.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu_test_util.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/test_switches.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/browser/webui_config.h"
#include "content/public/common/bindings_policy.h"
#include "content/public/common/drop_data.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/web_transport_simple_test_server.h"
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "extensions/common/extension_features.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/install_default_websocket_handlers.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/ip_address_space_overrides_test_utils.h"
#include "services/network/public/mojom/ip_address_space.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

// Turn these tests off on Mac while we collect data on windows server crashes
// on mac chromium builders.
// http://crbug.com/41279287
#if !BUILDFLAG(IS_MAC)

namespace {

// Use `kChromeUIChromeSigninURL` because it is allow-listed for web view
// use in `chrome/common/extensions/api/_api_features.json`.
const char* kTestWebViewURL = chrome::kChromeUIChromeSigninURL;
const char* kTestWebViewHost = chrome::kChromeUIChromeSigninHost;

// A simple WebUI controller that serves a blank page with a <webview> tag, and
// supports loading files through the chrome://webui-test/ URL (or as
// chrome-untrusted). Responds with a content of
// "%DIR_TEST_DATA%/webui/<filename>" if the request path has "/test/<filename>"
// format.
class TestWebUIControllerBase : public content::WebUIController {
 public:
  TestWebUIControllerBase(content::WebUI* web_ui,
                          const std::string& source_name,
                          const std::string& script_src_csp)
      : content::WebUIController(web_ui) {
    content::WebContents* web_contents = web_ui->GetWebContents();
    // Necessary for web view to be allowed.
    extensions::TabHelper::CreateForWebContents(web_contents);
    content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
        web_contents->GetBrowserContext(), source_name);
    source->SetRequestFilter(
        base::BindRepeating(
            &TestWebUIControllerBase::ShouldHandleRequestCallback),
        base::BindRepeating(&TestWebUIControllerBase::HandleRequestCallback));
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::ScriptSrc, script_src_csp);
  }

 private:
  static bool ShouldHandleRequestCallback(const std::string& path) {
    // Only handle the root path (main HTML) or files the test framework
    // recognizes.
    return path.empty() || ShouldHandleTestFileRequestCallback(path);
  }

  // Whether the request corresponds to a test file.
  // See `HandleRequestCallback()` below for details.
  static bool ShouldHandleTestFileRequestCallback(const std::string& path) {
    std::vector<std::string> url_substr = base::SplitString(
        path, "/", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
    if (url_substr.size() != 2 || url_substr[0] != "test") {
      return false;
    }

    base::ScopedAllowBlockingForTesting allow_blocking;
    base::FilePath test_data_dir;
    base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir);
    return base::PathExists(
        test_data_dir.AppendASCII("webui").AppendASCII(url_substr[1]));
  }

  static void HandleRequestCallback(
      const std::string& path,
      content::WebUIDataSource::GotDataCallback callback) {
    if (path.empty()) {
      // Main document.
      std::move(callback).Run(base::MakeRefCounted<base::RefCountedString>(R"(
          <!DOCTYPE html>
          <html>
            <body>
              <webview src="about:blank"></webview>
            </body>
          </html>)"));
      return;
    }

    // Test resources.
    // Responds with a content of "%DIR_TEST_DATA%/webui/<filename>" if the
    // request path has "/test/<filename>" format.
    CHECK(ShouldHandleTestFileRequestCallback(path));
    base::ScopedAllowBlockingForTesting allow_blocking;

    std::vector<std::string> url_substr = base::SplitString(
        path, "/", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
    std::string contents;
    base::FilePath test_data_dir;
    base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir);
    CHECK(base::ReadFileToString(
        test_data_dir.AppendASCII("webui").AppendASCII(url_substr[1]),
        &contents));

    std::move(callback).Run(
        base::MakeRefCounted<base::RefCountedString>(std::move(contents)));
  }
};

class TestWebUIController : public TestWebUIControllerBase {
 public:
  explicit TestWebUIController(content::WebUI* web_ui)
      : TestWebUIControllerBase(web_ui,
                                kTestWebViewHost,
                                "script-src chrome://webui-test;") {
    web_ui->SetBindings(
        content::BindingsPolicySet({content::BindingsPolicyValue::kWebUi}));
  }

  WEB_UI_CONTROLLER_TYPE_DECL();
};

WEB_UI_CONTROLLER_TYPE_IMPL(TestWebUIController)

class TestWebUIConfig
    : public content::DefaultWebUIConfig<TestWebUIController> {
 public:
  TestWebUIConfig()
      : DefaultWebUIConfig(content::kChromeUIScheme, kTestWebViewHost) {}
};

}  // namespace

class WebUIWebViewBrowserTest : public WebUIMochaBrowserTest {
 public:
  WebUIWebViewBrowserTest() = default;

  void SetUpOnMainThread() override {
    base::FilePath test_data_dir;
    base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir);
    embedded_test_server()->ServeFilesFromDirectory(test_data_dir);
    ASSERT_TRUE(embedded_test_server()->Start());

    web_ui_config_registration_ =
        std::make_unique<content::ScopedWebUIConfigRegistration>(
            std::make_unique<TestWebUIConfig>());
    set_test_loader_host(kTestWebViewHost);
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(kTestWebViewURL)));
    WebUIMochaBrowserTest::SetUpOnMainThread();
  }

  GURL GetTestUrl(const std::string& path) const {
    return embedded_test_server()->base_url().Resolve(path);
  }

  content::WebContents* GetWebContentsForTesting() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

  // A page for autosize tests' guests, which evaluates functions posted to it.
  GURL GetAutosizeGuestUrl() const {
    return GetTestUrl("webui/guest_view_shared/eval_post_message.html");
  }

  // Multiplies the zoom of the WebUI embedder by `factor`, and waits for the
  // page to pick it up.
  void ZoomEmbedder(double factor) {
    content::WebContents* embedder = GetWebContentsForTesting();
    const double old_dpr =
        content::EvalJs(embedder, "devicePixelRatio").ExtractDouble();
    content::HostZoomMap* zoom_map =
        content::HostZoomMap::GetForWebContents(embedder);
    zoom_map->SetZoomLevelForHost(
        kTestWebViewHost,
        blink::ZoomFactorToZoomLevel(
            factor * blink::ZoomLevelToZoomFactor(
                         content::HostZoomMap::GetZoomLevel(embedder))));
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return std::abs(
                 content::EvalJs(embedder, "devicePixelRatio").ExtractDouble() -
                 old_dpr * factor) < 0.01;
    }));
  }

  testing::AssertionResult RunContentScriptTestCase(
      const std::string& test_case,
      const std::string& url) {
    return RunTestOnWebContents(
        GetWebContentsForTesting(), "webview/webview_content_script_test.js",
        base::StringPrintf("window.webviewUrl = '%s'; "
                           "runMochaTest('WebviewContentScriptTest', '%s');",
                           url.c_str(), test_case.c_str()),
        true);
  }

  void RunBasicTestCase(const std::string& test_case, const std::string& url) {
    RunTest("webview/webview_basic_test.js",
            base::StringPrintf("window.webviewUrl = '%s'; "
                               "runMochaTest('WebviewBasicTest', '%s');",
                               url.c_str(), test_case.c_str()),
            false);
  }

  // Required to enable chrome://glic.
  glic::GlicTestEnvironment glic_test_env_;

  std::unique_ptr<content::ScopedWebUIConfigRegistration>
      web_ui_config_registration_;
};

class WebUIWebViewBrowserPEPCTest : public WebUIWebViewBrowserTest {
 public:
  WebUIWebViewBrowserPEPCTest() {
    scoped_feature_list_.InitWithFeatures(
        {blink::features::kUserMediaElement,
         blink::features::kUserMediaElementLegacy,
         blink::features::kBypassPepcSecurityForTesting},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// This test verifies that various types of network requests (defined in
// chrome/test/data/webview/request_interception_coverage_guest.js) are
// correctly intercepted by the extensions::WebRequestAPI. The same test logic
// is executed across four different environments:
// 1. Normal extension with WebRequest API permissions
// 2. WebView embedded in an Extension
// 3. WebView embedded in a WebUI  <<This test>>
// 4. Controlled Frame in an Isolated Web App
class WebUIWebViewBrowserInterceptionCoverageTest
    : public WebUIWebViewBrowserTest,
      public testing::WithParamInterface<testing::tuple<bool, bool>> {
 public:
  WebUIWebViewBrowserInterceptionCoverageTest() {
    scoped_feature_list_.InitWithFeatureStates(
        {{extensions_features::kOptimizeWebRequestProxy,
          testing::get<0>(GetParam())},
         {extensions_features::kForceWebRequestProxyForTest,
          testing::get<1>(GetParam())}});
  }
  ~WebUIWebViewBrowserInterceptionCoverageTest() override = default;

  void SetUpOnMainThread() override {
    WebUIWebViewBrowserTest::SetUpOnMainThread();
    websocket_test_server_.AddDefaultHandlers(
        chrome_test_utils::GetChromeTestDataDir());
    net::test_server::InstallDefaultWebSocketHandlers(&websocket_test_server_);
    ASSERT_TRUE(websocket_test_server_.Start());
  }
  void SetUpCommandLine(base::CommandLine* command_line) override {
    WebUIWebViewBrowserTest::SetUpCommandLine(command_line);
    webtransport_server_.SetUpCommandLine(command_line);
    webtransport_server_.Start();
  }
  net::EmbeddedTestServer& websocket_test_server() {
    return websocket_test_server_;
  }
  content::WebTransportSimpleTestServer& webtransport_server() {
    return webtransport_server_;
  }

  static std::string DescribeParams(
      const testing::TestParamInfo<ParamType>& info) {
    const auto [optimization, force] = info.param;
    return base::StrCat({"Optimization", optimization ? "Enabled" : "Disabled",
                         "ForceProxy", force ? "Enabled" : "Disabled"});
  }

 private:
  net::EmbeddedTestServer websocket_test_server_{
      net::EmbeddedTestServer::Type::TYPE_HTTP};
  content::WebTransportSimpleTestServer webtransport_server_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    WebUIWebViewBrowserInterceptionCoverageTest,
    testing::Combine(testing::Bool(), testing::Bool()),
    WebUIWebViewBrowserInterceptionCoverageTest::DescribeParams);

IN_PROC_BROWSER_TEST_P(WebUIWebViewBrowserInterceptionCoverageTest,
                       RequestInterceptionCoverage) {
  ASSERT_TRUE(RunTestOnWebContents(
      GetWebContentsForTesting(), "webview/webview_content_script_test.js",
      base::StringPrintf("window.webviewUrl = '%s'; "
                         "window.webSocketPort = %d; "
                         "window.webTransportPort = %d; "
                         "runMochaTest('WebviewContentScriptTest', '%s');",
                         GetTestUrl("empty.html").spec().c_str(),
                         websocket_test_server().port(),
                         webtransport_server().server_address().port(),
                         "RequestInterceptionCoverageTest"),
      true));
}

// Checks that hiding and showing the WebUI host page doesn't break guests in
// it.
// Regression test for http://crbug.com/40429108
IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest, DisplayNone) {
  ASSERT_TRUE(RunTestOnWebContents(
      GetWebContentsForTesting(), "webview/webview_basic_test.js",
      "runMochaTest('WebviewBasicTest', 'DisplayNone')", true));
}

// Runs the <webview> autosize tests with the WebUI embedder zoomed, so that its
// CSS px and physical pixels differ.
IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest, AutoSizeWithZoomedEmbedder) {
  content::WebContents* embedder = GetWebContentsForTesting();
  ASSERT_NO_FATAL_FAILURE(ZoomEmbedder(1.5));

  ASSERT_TRUE(RunTestOnWebContents(
      embedder, "webview/webview_autosize_test.js",
      content::JsReplace("window.webviewUrl = $1; mocha.run();",
                         GetAutosizeGuestUrl()),
      true));
}

// A guest created in an embedder that is already zoomed should match the
// embedder's zoom. The guest's zoom is matched to the embedder's when it
// attaches, but that can't take effect before it has navigated, so it must be
// matched again once it has (see kGuestViewMatchEmbedderZoomAfterNavigation).
IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest,
                       GuestMatchesZoomOfAlreadyZoomedEmbedder) {
  content::WebContents* embedder = GetWebContentsForTesting();
  ASSERT_NO_FATAL_FAILURE(ZoomEmbedder(1.5));

  EXPECT_EQ("1", content::EvalJs(embedder,
                                 content::JsReplace(R"(
      (async () => {
        const utils = await import(
            'chrome://webui-test/webview/webview_autosize_test_utils.js');
        const webview =
            await utils.createAutosizeWebview($1, 50, 50, 1000, 1000);
        // The number of embedder CSS px per guest CSS px, which is the ratio of
        // the guest's zoom to the embedder's.
        return String(await utils.getGuestToEmbedderScale(webview));
      })())",
                                                    GetAutosizeGuestUrl())));
}

// The embedder is zoomed only after autosize is enabled. The guest's zoom
// should follow the embedder's, and the constraints should be re-applied at the
// new zoom (see GuestViewBase::OnZoomChanged), so the guest stays limited to
// the same number of embedder CSS px. Without that, it would stay limited to
// the physical pixels the constraints were first converted to. The JS steps run
// via EvalJs so that the embedder can be zoomed in between them.
IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest,
                       AutoSizeReappliesConstraintsWhenEmbedderZoomChanges) {
  content::WebContents* embedder = GetWebContentsForTesting();
  ASSERT_EQ(
      "", content::EvalJs(embedder, content::JsReplace(R"(
      (async () => {
        const utils = await import(
            'chrome://webui-test/webview/webview_autosize_test_utils.js');
        window.autosizeTestUtils = utils;
        // Wider and taller than the constraints, so autosize clamps to them.
        window.autosizeWebview =
            await utils.createAutosizeWebview($1, 50, 50, 200, 100);
        await utils.setGuestContentSize(window.autosizeWebview, 300, 300);
        // Each check resolves with an empty string on success, or a
        // description of the mismatch otherwise. So `||` checks the size only
        // once the zoom matches, and resolves with the first mismatch.
        return await utils.waitForGuestToMatchEmbedderZoom(
                   window.autosizeWebview) ||
            await utils.waitForGuestSize(window.autosizeWebview, 200, 100);
      })())",
                                                       GetAutosizeGuestUrl())));

  ASSERT_NO_FATAL_FAILURE(ZoomEmbedder(1.5));

  EXPECT_EQ("", content::EvalJs(embedder, R"(
      (async () => {
        const utils = window.autosizeTestUtils;
        // As above, resolves with the first mismatch, if any.
        return await utils.waitForGuestToMatchEmbedderZoom(
                   window.autosizeWebview) ||
            await utils.waitForGuestSize(window.autosizeWebview, 200, 100);
      })())"));
}

// TODO(crbug.com/460836171): Enable on ChromeOS.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_MediaRequestAllowOnGlic DISABLED_MediaRequestAllowOnGlic
#else
#define MAYBE_MediaRequestAllowOnGlic MediaRequestAllowOnGlic
#endif
IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest, MAYBE_MediaRequestAllowOnGlic) {
  set_test_loader_host("glic");
  RunBasicTestCase("MediaRequestAllowOnGlic",
                   GetTestUrl("webview/mediarequest.html").spec());
}

// TODO(crbug.com/460836171): Enable on ChromeOS.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_MediaRequestDenyOnGlic DISABLED_MediaRequestDenyOnGlic
#else
#define MAYBE_MediaRequestDenyOnGlic MediaRequestDenyOnGlic
#endif
IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest, MAYBE_MediaRequestDenyOnGlic) {
  set_test_loader_host("glic");
  RunBasicTestCase("MediaRequestDenyOnGlic",
                   GetTestUrl("webview/mediarequest.html").spec());
}

IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserPEPCTest,
                       MediaRequestPEPCAllowOnGlic) {
  set_test_loader_host("glic");
  RunBasicTestCase("MediaRequestPEPCAllowOnGlic",
                   GetTestUrl("webview/mediarequest_pepc.html").spec());
}

IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserPEPCTest,
                       MediaRequestPEPCDenyOnGlic) {
  set_test_loader_host("glic");
  RunBasicTestCase("MediaRequestPEPCDenyOnGlic",
                   GetTestUrl("webview/mediarequest_pepc.html").spec());
}

IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserPEPCTest,
                       MediaRequestPEPCAllowOnSignIn) {
  ASSERT_TRUE(RunTestOnWebContents(
      GetWebContentsForTesting(), "webview/webview_basic_test.js",
      base::StringPrintf(
          "window.webviewUrl = '%s'; "
          "runMochaTest('WebviewBasicTest', 'MediaRequestPEPCAllowOnSignIn');",
          GetTestUrl("webview/mediarequest_pepc.html").spec().c_str()),
      /*skip_test_loader=*/true));
}

// TODO(crbug.com/444024595): Flaky on Linux and Windows
// TODO(crbug.com/460836171): Enable on ChromeOS.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
#define MAYBE_MediaRequestAllowOnSignIn DISABLED_MediaRequestAllowOnSignIn
#else
#define MAYBE_MediaRequestAllowOnSignIn MediaRequestAllowOnSignIn
#endif
IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest,
                       MAYBE_MediaRequestAllowOnSignIn) {
  ASSERT_TRUE(RunTestOnWebContents(
      GetWebContentsForTesting(), "webview/webview_basic_test.js",
      base::StringPrintf(
          "window.webviewUrl = '%s'; "
          "runMochaTest('WebviewBasicTest', 'MediaRequestAllowOnSignIn');",
          GetTestUrl("webview/mediarequest.html").spec().c_str()),
      /*skip_test_loader=*/true));
}

// TODO(crbug.com/41400417) Flaky on CrOS trybots.
#if BUILDFLAG(IS_CHROMEOS) && !defined(NDEBUG)
#define MAYBE_ExecuteScriptCode DISABLED_ExecuteScriptCode
#else
#define MAYBE_ExecuteScriptCode ExecuteScriptCode
#endif
IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest, MAYBE_ExecuteScriptCode) {
  ASSERT_TRUE(RunContentScriptTestCase("ExecuteScriptCode",
                                       GetTestUrl("empty.html").spec()));
}

IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest, ExecuteScriptCodeFromFile) {
  ASSERT_TRUE(RunContentScriptTestCase("ExecuteScriptCodeFromFile",
                                       GetTestUrl("empty.html").spec()));
}

IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest, AddContentScript) {
  ASSERT_TRUE(RunContentScriptTestCase("AddContentScript",
                                       GetTestUrl("empty.html").spec()));
}

IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest, AddMultiContentScripts) {
  ASSERT_TRUE(RunContentScriptTestCase("AddMultiContentScripts",
                                       GetTestUrl("empty.html").spec()));
}

IN_PROC_BROWSER_TEST_F(
    WebUIWebViewBrowserTest,
    AddContentScriptWithSameNameShouldOverwriteTheExistingOne) {
  ASSERT_TRUE(RunContentScriptTestCase(
      "AddContentScriptWithSameNameShouldOverwriteTheExistingOne",
      GetTestUrl("empty.html").spec()));
}

#if BUILDFLAG(IS_CHROMEOS) && !defined(NDEBUG)
// TODO(crbug.com/40583245) Fails on CrOS dbg with --enable-features=Mash.
#define MAYBE_AddContentScriptToOneWebViewShouldNotInjectToTheOtherWebView \
  DISABLED_AddContentScriptToOneWebViewShouldNotInjectToTheOtherWebView
#else
#define MAYBE_AddContentScriptToOneWebViewShouldNotInjectToTheOtherWebView \
  AddContentScriptToOneWebViewShouldNotInjectToTheOtherWebView
#endif
IN_PROC_BROWSER_TEST_F(
    WebUIWebViewBrowserTest,
    MAYBE_AddContentScriptToOneWebViewShouldNotInjectToTheOtherWebView) {
  ASSERT_TRUE(RunContentScriptTestCase(
      "AddContentScriptToOneWebViewShouldNotInjectToTheOtherWebView",
      GetTestUrl("empty.html").spec()));
}

IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest, AddAndRemoveContentScripts) {
  ASSERT_TRUE(RunContentScriptTestCase("AddAndRemoveContentScripts",
                                       GetTestUrl("empty.html").spec()));
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || \
    (BUILDFLAG(IS_CHROMEOS) &&                  \
     (!defined(NDEBUG) || defined(ADDRESS_SANITIZER)))
// TODO(crbug.com/40583245) Fails on CrOS dbg with --enable-features=Mash.
// TODO(crbug.com/41419648) Flaky on CrOS ASan LSan
// TODO(crbug.com/454729976): Fails on chromium/ci/win11-arm64-rel-tests.
// TODO(crbug.com/40287440): Flaky on Linux.
#define MAYBE_AddContentScriptsWithNewWindowAPI \
  DISABLED_AddContentScriptsWithNewWindowAPI
#else
#define MAYBE_AddContentScriptsWithNewWindowAPI \
  AddContentScriptsWithNewWindowAPI
#endif
IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest,
                       MAYBE_AddContentScriptsWithNewWindowAPI) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    // The case below currently is flaky on the linux-bfcache-rel bot with
    // back/forward cache disabled, so return early.
    // TODO(crbug.com/40947671): re-enable this test.
    return;
  }
  ASSERT_TRUE(
      RunContentScriptTestCase("AddContentScriptsWithNewWindowAPI",
                               GetTestUrl("guest_from_opener.html").spec()));
}

// https://crbug.com/41286338.
IN_PROC_BROWSER_TEST_F(
    WebUIWebViewBrowserTest,
    DISABLED_ContentScriptIsInjectedAfterTerminateAndReloadWebView) {
  ASSERT_TRUE(RunContentScriptTestCase(
      "ContentScriptIsInjectedAfterTerminateAndReloadWebView",
      GetTestUrl("empty.html").spec()));
}

// TODO(crbug.com/41284814) Flaky on CrOS trybots.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ContentScriptExistsAsLongAsWebViewTagExists \
  DISABLED_ContentScriptExistsAsLongAsWebViewTagExists
#else
#define MAYBE_ContentScriptExistsAsLongAsWebViewTagExists \
  ContentScriptExistsAsLongAsWebViewTagExists
#endif
IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest,
                       MAYBE_ContentScriptExistsAsLongAsWebViewTagExists) {
  ASSERT_TRUE(
      RunContentScriptTestCase("ContentScriptExistsAsLongAsWebViewTagExists",
                               GetTestUrl("empty.html").spec()));
}

IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest, AddContentScriptWithCode) {
  ASSERT_TRUE(RunContentScriptTestCase("AddContentScriptWithCode",
                                       GetTestUrl("empty.html").spec()));
}

IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest,
                       ExecuteScriptBadUrlFromOtherWebUi) {
  // Load the victim WebUI first, so that its resources are available to fetch.
  g_browser_process->local_state()->SetBoolean(
      chrome_urls::kInternalOnlyUisEnabled, true);
  content::WebContents* target_webui_window =
      browser()->OpenURL(content::OpenURLParams::CreateBrowserInitiated(
                             GURL(chrome::kChromeUIWebUIJsErrorURL),
                             ui::mojom::WindowOpenDisposition::kNewWindow,
                             ui::PAGE_TRANSITION_TYPED),
                         /*navigation_handle_callback=*/{});
  content::WaitForLoadStop(target_webui_window);

  ASSERT_TRUE(RunContentScriptTestCase("ExecuteScriptBadUrlFromOtherWebUi",
                                       GetTestUrl("empty.html").spec()));
}

IN_PROC_BROWSER_TEST_F(WebUIWebViewBrowserTest, ContextMenuInspectElement) {
  content::ContextMenuParams params;
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  TestRenderViewContextMenu menu(*web_contents->GetPrimaryMainFrame(), params);
  EXPECT_FALSE(menu.IsItemPresent(IDC_CONTENT_CONTEXT_INSPECTELEMENT));
}

class WebUIWebViewLocalNetworkAccessBrowserTest
    : public WebUIWebViewBrowserTest {
 public:
  WebUIWebViewLocalNetworkAccessBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        network::features::kLocalNetworkAccessChecks,
        {{"LocalNetworkAccessChecksWarn", "false"}});
  }

 protected:
  static constexpr char kNoFaviconPath[] =
      "/local_network_access/no-favicon.html";
  static constexpr char kLnaPath[] =
      "/set-header?Access-Control-Allow-Origin: *";

  void SetUpInProcessBrowserTestFixture() override {
    WebUIWebViewBrowserTest::SetUpInProcessBrowserTestFixture();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    WebUIWebViewBrowserTest::SetUpCommandLine(command_line);

    base::FilePath test_data_dir = chrome_test_utils::GetChromeTestDataDir();
    https_loopback_server_.AddDefaultHandlers(test_data_dir);
    https_loopback_server_.SetCertHostnames({"b.com"});
    https_local_server_.AddDefaultHandlers(test_data_dir);
    https_local_server_.SetCertHostnames({"b.com"});
    https_public_server_.AddDefaultHandlers(test_data_dir);
    https_public_server_.SetCertHostnames({"a.com"});
    ASSERT_TRUE(https_loopback_server_.Start());
    ASSERT_TRUE(https_local_server_.Start());
    ASSERT_TRUE(https_public_server_.Start());

    network::AddIpAddressSpaceOverridesToCommandLine(
        {network::GenerateIpAddressSpaceOverride(
             https_local_server_, network::mojom::IPAddressSpace::kLocal),
         network::GenerateIpAddressSpaceOverride(
             https_public_server_, network::mojom::IPAddressSpace::kPublic)},
        *command_line);
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    WebUIWebViewBrowserTest::SetUpOnMainThread();
  }

  content::RenderFrameHost* NavigateWebViewAndGetGuestFrame(const GURL& url) {
    content::WebContents* embedder = GetWebContentsForTesting();
    // The <webview> starts out loading about:blank, and that load may still be
    // in flight here. Setting `src` cancels it, which fires a `loadabort` that
    // is unrelated to `url`. Only settle on events for the top-level navigation
    // to `url`; `loadstop` carries no URL, so wait for the matching
    // `loadcommit` first.
    EXPECT_EQ(true, content::EvalJs(embedder, content::JsReplace(R"(
      new Promise((resolve, reject) => {
        const url = $1;
        const webview = document.querySelector('webview');
        const listeners = new AbortController();
        const signal = listeners.signal;
        let committed = false;
        webview.addEventListener('loadcommit', e => {
          if (e.isTopLevel && e.url === url) {
            committed = true;
          }
        }, {signal});
        webview.addEventListener('loadstop', () => {
          if (committed) {
            listeners.abort();
            resolve(true);
          }
        }, {signal});
        webview.addEventListener('loadabort', e => {
          if (e.isTopLevel && e.url === url) {
            listeners.abort();
            reject(`loadabort: ${e.reason}`);
          }
        }, {signal});
        webview.src = url;
      })
    )",
                                                                 url)));

    content::RenderFrameHost* guest_rfh = nullptr;
    embedder->GetPrimaryMainFrame()->ForEachRenderFrameHost(
        [&](content::RenderFrameHost* rfh) {
          if (rfh->GetLastCommittedURL() == url) {
            guest_rfh = rfh;
          }
        });
    return guest_rfh;
  }

  void UpdatePolicies(const policy::PolicyMap& policies) {
    policy::PolicyMap policies_with_defaults = policies.Clone();
#if BUILDFLAG(IS_CHROMEOS)
    policy::SetEnterpriseUsersDefaults(&policies_with_defaults);
#endif
    policy_provider_.UpdateChromePolicy(policies_with_defaults);
  }

  static void SetPolicy(policy::PolicyMap* policies,
                        const char* key,
                        base::Value value) {
    policies->Set(key, policy::POLICY_LEVEL_MANDATORY,
                  policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
                  std::move(value), nullptr);
  }

  static base::Value MakeUrlList(
      std::initializer_list<std::string_view> patterns) {
    base::ListValue list;
    for (std::string_view pattern : patterns) {
      list.Append(pattern);
    }
    return base::Value(std::move(list));
  }

  std::string QueryPermission(content::RenderFrameHost* frame,
                              std::string_view name) {
    return content::EvalJs(
               frame, content::JsReplace(
                          "navigator.permissions.query({name: $1}).then(r => "
                          "r.state)",
                          name))
        .ExtractString();
  }

  net::EmbeddedTestServer& https_loopback_server() {
    return https_loopback_server_;
  }
  net::EmbeddedTestServer& https_local_server() { return https_local_server_; }
  net::EmbeddedTestServer& https_public_server() {
    return https_public_server_;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  net::EmbeddedTestServer https_loopback_server_{
      net::EmbeddedTestServer::TYPE_HTTPS};
  net::EmbeddedTestServer https_local_server_{
      net::EmbeddedTestServer::TYPE_HTTPS};
  net::EmbeddedTestServer https_public_server_{
      net::EmbeddedTestServer::TYPE_HTTPS};
};

IN_PROC_BROWSER_TEST_F(WebUIWebViewLocalNetworkAccessBrowserTest,
                       DeniedEvenWithUserGrantsAndEnterprisePolicies) {
  GURL guest_url = https_public_server().GetURL("a.com", kNoFaviconPath);
  std::string guest_origin = url::Origin::Create(guest_url).Serialize();
  content::RenderFrameHost* guest_rfh =
      NavigateWebViewAndGetGuestFrame(guest_url);
  ASSERT_TRUE(guest_rfh);
  EXPECT_TRUE(guest_rfh->GetSiteInstance()->GetSecurityPrincipal().IsGuest());
  auto* web_view = extensions::WebViewGuest::FromRenderFrameHost(guest_rfh);
  ASSERT_TRUE(web_view);
  EXPECT_TRUE(web_view->IsOwnedByWebUI());

  GURL loopback_url = https_loopback_server().GetURL("b.com", kLnaPath);
  GURL local_url = https_local_server().GetURL("b.com", kLnaPath);

  auto expect_all_denied = [&]() {
    EXPECT_FALSE(content::ExecJs(
        guest_rfh,
        content::JsReplace("fetch($1).then(r => r.ok)", loopback_url)));
    EXPECT_FALSE(content::ExecJs(
        guest_rfh, content::JsReplace("fetch($1).then(r => r.ok)", local_url)));
    EXPECT_EQ("denied", QueryPermission(guest_rfh, "local-network"));
    EXPECT_EQ("denied", QueryPermission(guest_rfh, "loopback-network"));
    EXPECT_EQ("denied", QueryPermission(guest_rfh, "local-network-access"));
  };

  // Profile-wide user grants for the guest or WebUI embedder must not apply.
  auto* settings_map =
      HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile());
  for (const GURL& url : {guest_url, GURL(kTestWebViewURL)}) {
    settings_map->SetContentSettingDefaultScope(
        url, url, ContentSettingsType::LOCAL_NETWORK, CONTENT_SETTING_ALLOW);
    settings_map->SetContentSettingDefaultScope(
        url, url, ContentSettingsType::LOOPBACK_NETWORK, CONTENT_SETTING_ALLOW);
  }
  expect_all_denied();

  // Wildcard LNA enterprise policies must not grant LNA in WebUI <webview>.
  {
    policy::PolicyMap policies;
    SetPolicy(&policies, policy::key::kLocalNetworkAccessAllowedForUrls,
              MakeUrlList({"*"}));
    UpdatePolicies(policies);
    expect_all_denied();
  }

  // Origin-specific and split LNA enterprise policies must not grant LNA in
  // WebUI <webview>.
  {
    policy::PolicyMap policies;
    SetPolicy(&policies, policy::key::kLocalNetworkAccessAllowedForUrls,
              MakeUrlList({guest_origin, kTestWebViewURL}));
    SetPolicy(&policies, policy::key::kLocalNetworkAllowedForUrls,
              MakeUrlList({guest_origin}));
    SetPolicy(&policies, policy::key::kLoopbackNetworkAllowedForUrls,
              MakeUrlList({guest_origin}));
    UpdatePolicies(policies);
    expect_all_denied();
  }
}

#endif  // !BUILDFLAG(IS_MAC)
