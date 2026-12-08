// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "base/values.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/extensions/user_scripts_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/extension_action_test_helper.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/extension_host_test_helper.h"
#include "extensions/common/extension.h"
#include "extensions/common/mojom/view_type.mojom-shared.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/result_catcher.h"
#include "extensions/test/test_extension_dir.h"
#include "google_apis/gaia/gaia_switches.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/test/embedded_test_server/request_handler_util.h"
#include "services/network/public/cpp/features.h"

namespace extensions {

namespace {

// Returns a response whose body is request's origin.
std::unique_ptr<net::test_server::HttpResponse> HandleEchoOrigin(
    const net::test_server::HttpRequest& request) {
  if (request.relative_url != "/echo-origin") {
    return nullptr;
  }

  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/plain");
  auto it = request.headers.find("origin");
  if (it != request.headers.end()) {
    response->set_content(it->second);
  } else {
    response->set_content("<no origin attached>");
  }
  response->AddCustomHeader("access-control-allow-origin", "*");

  return response;
}

// JavaScript snippet which performs a fetch given a URL expression to be
// substituted as %s, then sends back the fetched content using
// chrome.test.sendScriptResult.
constexpr char kFetchScript[] = R"(
  fetch(%s).then(function(result) {
    return result.text();
  }).then(function(text) {
    chrome.test.sendScriptResult(text);
  }).catch(function(err) {
    chrome.test.sendScriptResult(String(err));
  });
)";

// JavaScript snippet which performs a fetch given a URL expression to be
// substituted as %s.
constexpr char kDOMFetchScript[] = R"(
  fetch(%s).then(function(result) {
    return result.text();
  }).catch(function(err) {
    return String(err);
  });
)";

constexpr char kFetchPostScript[] = R"(
  fetch($1, {method: 'POST'}).then((result) => {
    return result.text();
  }).then((text) => {
    window.domAutomationController.send(text);
  }).catch((error) => {
    window.domAutomationController.send(String(err));
  });
)";

class ExtensionFetchTest : public ExtensionApiTest {
 protected:
  // Writes an empty background page and a text file called "text" with content
  // "text content", then loads and returns the extension. |dir| must already
  // have a manifest.
  const Extension* WriteFilesAndLoadTestExtension(TestExtensionDir* dir) {
    dir->WriteFile(FILE_PATH_LITERAL("text"), "text content");
    dir->WriteFile(FILE_PATH_LITERAL("bg.js"), "");
    return LoadExtension(dir->UnpackedPath());
  }

  // Returns |kFetchScript| with |url_expression| substituted as its test URL.
  std::string GetFetchScript(const std::string& url_expression) {
    return base::StringPrintf(kFetchScript, url_expression.c_str());
  }

  // Returns |kDOMFetchScript| with |url_expression| substituted as its test
  // URL.
  std::string GetDOMFetchScript(const std::string& url_expression) {
    return base::StringPrintf(kDOMFetchScript, url_expression.c_str());
  }

  // Returns |url| as a string surrounded by single quotes, for passing to
  // JavaScript as a string literal.
  std::string GetQuotedURL(const GURL& url) {
    return base::StringPrintf("'%s'", url.spec().c_str());
  }

  // Like GetQuotedURL(), but fetching the URL from the test server's |host|
  // and |path|.
  std::string GetQuotedTestServerURL(const std::string& host,
                                     const std::string& path) {
    return GetQuotedURL(embedded_test_server()->GetURL(host, path));
  }

  void SetUpOnMainThread() override {
    ExtensionApiTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");

    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(HandleEchoOrigin));
    ASSERT_TRUE(StartEmbeddedTestServer());
  }
};

IN_PROC_BROWSER_TEST_F(ExtensionFetchTest, ExtensionCanFetchExtensionResource) {
  TestExtensionDir dir;
  static constexpr char kManifest[] =
      R"({
           "background": {"scripts": ["bg.js"]},
           "manifest_version": 2,
           "name": "ExtensionCanFetchExtensionResource",
           "version": "1"
         })";
  dir.WriteManifest(kManifest);
  const Extension* extension = WriteFilesAndLoadTestExtension(&dir);
  ASSERT_TRUE(extension);

  EXPECT_EQ(
      "text content",
      ExecuteScriptInBackgroundPage(
          extension->id(), GetFetchScript("chrome.runtime.getURL('text')")));
}

IN_PROC_BROWSER_TEST_F(ExtensionFetchTest,
                       ExtensionCanFetchHostedResourceWithHostPermissions) {
  TestExtensionDir dir;
  static constexpr char kManifest[] =
      R"({
           "background": {"scripts": ["bg.js"]},
           "manifest_version": 2,
           "name": "ExtensionCanFetchHostedResourceWithHostPermissions",
           "permissions": ["http://example.com/*"],
           "version": "1"
         })";
  dir.WriteManifest(kManifest);
  const Extension* extension = WriteFilesAndLoadTestExtension(&dir);
  ASSERT_TRUE(extension);

  EXPECT_EQ("Hello!", ExecuteScriptInBackgroundPage(
                          extension->id(),
                          GetFetchScript(GetQuotedTestServerURL(
                              "example.com", "/extensions/test_file.txt"))));
}

IN_PROC_BROWSER_TEST_F(
    ExtensionFetchTest,
    ExtensionCannotFetchHostedResourceWithoutHostPermissions) {
  TestExtensionDir dir;
  static constexpr char kManifest[] =
      R"({
           "background": {"scripts": ["bg.js"]},
           "manifest_version": 2,
           "name": "ExtensionCannotFetchHostedResourceWithoutHostPermissions",
           "version": "1"
         })";
  dir.WriteManifest(kManifest);
  const Extension* extension = WriteFilesAndLoadTestExtension(&dir);
  ASSERT_TRUE(extension);

  // TODO(kalman): Another test would be to configure the test server to work
  // with CORS, and test that the fetch succeeds.
  EXPECT_EQ(
      "TypeError: Failed to fetch",
      ExecuteScriptInBackgroundPage(
          extension->id(), GetFetchScript(GetQuotedTestServerURL(
                               "example.com", "/extensions/test_file.txt"))));
}

IN_PROC_BROWSER_TEST_F(ExtensionFetchTest,
                       HostCanFetchWebAccessibleExtensionResource) {
  TestExtensionDir dir;
  static constexpr char kManifest[] =
      R"({
           "background": {"scripts": ["bg.js"]},
           "manifest_version": 2,
           "name": "HostCanFetchWebAccessibleExtensionResource",
           "version": "1",
           "web_accessible_resources": ["text"]
         })";
  dir.WriteManifest(kManifest);
  const Extension* extension = WriteFilesAndLoadTestExtension(&dir);
  ASSERT_TRUE(extension);

  NavigateToURLInNewTab(
      embedded_test_server()->GetURL("example.com", "/empty.html"));

  // TODO(kalman): Test this from a content script too.
  EXPECT_EQ(
      "text content",
      content::EvalJs(
          GetActiveWebContents(),
          GetDOMFetchScript(GetQuotedURL(extension->GetResourceURL("text")))));
}

// Calling fetch() from a http(s) service worker context to a
// chrome-extensions:// URL since the loading path in a service worker is
// different from pages.
// This is a regression test for https://crbug.com/40600798.
IN_PROC_BROWSER_TEST_F(
    ExtensionFetchTest,
    HostCanFetchWebAccessibleExtensionResource_FetchFromServiceWorker) {
  TestExtensionDir dir;
  static constexpr char kManifest[] =
      R"({
           "background": {"scripts": ["bg.js"]},
           "manifest_version": 2,
           "name": "FetchFromServiceWorker",
           "version": "1",
           "web_accessible_resources": ["text"]
         })";
  dir.WriteManifest(kManifest);
  const Extension* extension = WriteFilesAndLoadTestExtension(&dir);
  ASSERT_TRUE(extension);

  NavigateToURLInNewTab(embedded_test_server()->GetURL(
      "/workers/fetch_from_service_worker.html"));
  auto* tab = GetActiveWebContents();
  EXPECT_EQ("ready", content::EvalJs(tab, "setup();"));
  EXPECT_EQ("text content",
            content::EvalJs(
                tab, base::StringPrintf(
                         "fetch_from_service_worker('%s');",
                         extension->GetResourceURL("text").spec().c_str())));
}

IN_PROC_BROWSER_TEST_F(ExtensionFetchTest,
                       HostCannotFetchNonWebAccessibleExtensionResource) {
  TestExtensionDir dir;
  static constexpr char kManifest[] =
      R"({
           "background": {"scripts": ["bg.js"]},
           "manifest_version": 2,
           "name": "HostCannotFetchNonWebAccessibleExtensionResource",
           "version": "1"
         })";
  dir.WriteManifest(kManifest);
  const Extension* extension = WriteFilesAndLoadTestExtension(&dir);
  ASSERT_TRUE(extension);

  NavigateToURLInNewTab(
      embedded_test_server()->GetURL("example.com", "/empty.html"));

  // TODO(kalman): Test this from a content script too.
  EXPECT_EQ(
      "TypeError: Failed to fetch",
      content::EvalJs(
          GetActiveWebContents(),
          GetDOMFetchScript(GetQuotedURL(extension->GetResourceURL("text")))));
}

IN_PROC_BROWSER_TEST_F(ExtensionFetchTest, FetchResponseType) {
  const std::string script = base::StringPrintf(
      R"(fetch(%s).then((response) => {
           chrome.test.sendScriptResult(response.type);
         }).catch((err) => {
           chrome.test.sendScriptResult(String(err));
         });)",
      GetQuotedTestServerURL("example.com", "/extensions/test_file.txt")
          .data());
  TestExtensionDir dir;
  static constexpr char kManifest[] =
      R"({
           "background": {"scripts": ["bg.js"]},
           "manifest_version": 2,
           "name": "FetchResponseType",
           "permissions": ["http://example.com/*"],
           "version": "1"
         })";
  dir.WriteManifest(kManifest);
  const Extension* extension = WriteFilesAndLoadTestExtension(&dir);
  ASSERT_TRUE(extension);

  EXPECT_EQ("basic", ExecuteScriptInBackgroundPage(extension->id(), script));
}

IN_PROC_BROWSER_TEST_F(ExtensionFetchTest, OriginOnPostWithPermissions) {
  TestExtensionDir dir;
  dir.WriteManifest(R"JSON(
     {
      "background": {"scripts": ["bg.js"]},
      "manifest_version": 2,
      "name": "FetchResponseType",
      "permissions": ["http://example.com/*"],
      "version": "1"
     })JSON");
  const Extension* extension = WriteFilesAndLoadTestExtension(&dir);
  ASSERT_TRUE(extension);

  GURL destination_url =
      embedded_test_server()->GetURL("example.com", "/echo-origin");
  std::string script = content::JsReplace(kFetchPostScript, destination_url);
  std::string origin_string = url::Origin::Create(extension->url()).Serialize();
  EXPECT_EQ(origin_string,
            ExecuteScriptInBackgroundPageDeprecated(extension->id(), script));
}

IN_PROC_BROWSER_TEST_F(ExtensionFetchTest, OriginOnPostWithoutPermissions) {
  TestExtensionDir dir;
  dir.WriteManifest(R"JSON(
     {
      "background": {"scripts": ["bg.js"]},
      "manifest_version": 2,
      "name": "FetchResponseType",
      "permissions": [],
      "version": "1"
     })JSON");
  const Extension* extension = WriteFilesAndLoadTestExtension(&dir);
  ASSERT_TRUE(extension);

  const std::string script = content::JsReplace(
      kFetchPostScript,
      embedded_test_server()->GetURL("example.com", "/echo-origin"));
  EXPECT_EQ(url::Origin::Create(extension->url()).Serialize(),
            ExecuteScriptInBackgroundPageDeprecated(extension->id(), script));
}

// An extension background script should be able to fetch resources contained in
// the extension, and those resources should not be opaque.
IN_PROC_BROWSER_TEST_F(ExtensionFetchTest, ExtensionResourceShouldNotBeOpaque) {
  // We use a script to test this feature. Ideally testing with fetch() and
  // response type is better, but some logic in blink (see the manual
  // response type handling in blink::FetchManager) would hide potential
  // breakages, which is why we are using a script.
  const std::string script = base::StringPrintf(R"(
      const script = document.createElement('script');
      window.onerror = (message) => {
        chrome.test.sendScriptResult('onerror: ' + message);
      }
      script.src = 'error.js'
      document.body.appendChild(script);)");
  TestExtensionDir dir;
  dir.WriteManifest(R"JSON(
     {
      "background": {"scripts": ["bg.js"]},
      "manifest_version": 2,
      "name": "FetchResponseType",
      "permissions": [],
      "version": "1"
     })JSON");
  dir.WriteFile(FILE_PATH_LITERAL("error.js"), "throw TypeError('hi!')");
  const Extension* extension = WriteFilesAndLoadTestExtension(&dir);
  ASSERT_TRUE(extension);

  // We expect that we can read the content of the error here. Otherwise
  // "onerror: Script error." will be seen.
  EXPECT_EQ("onerror: Uncaught TypeError: hi!",
            ExecuteScriptInBackgroundPage(extension->id(), script));
}

class ExtensionFetchHeadersTest : public base::test::WithFeatureOverride,
                                  public ExtensionApiTest {
 public:
  ExtensionFetchHeadersTest()
      : base::test::WithFeatureOverride(
            network::features::kBypassRequestForbiddenHeadersCheck) {}

  ExtensionFetchHeadersTest(const ExtensionFetchHeadersTest&) = delete;
  ExtensionFetchHeadersTest& operator=(const ExtensionFetchHeadersTest&) =
      delete;
  ~ExtensionFetchHeadersTest() override = default;

 protected:
  void SetUpOnMainThread() override {
    ExtensionApiTest::SetUpOnMainThread();
    ASSERT_TRUE(InitializeEmbeddedTestServer());
    // All requests to embedded_test_server() will be passed to RecordRequest().
    embedded_test_server()->RegisterRequestMonitor(base::BindRepeating(
        &ExtensionFetchHeadersTest::RecordRequest, base::Unretained(this)));

    // Serve embedded_test_server() requests from a specific directory.
    base::FilePath http_server_root_path;
    base::PathService::Get(chrome::DIR_TEST_DATA, &http_server_root_path);
    http_server_root_path = http_server_root_path.AppendASCII(
        "extensions/api_test/fetch/fetch_headers/fetch_html/");
    embedded_test_server()->ServeFilesFromDirectory(http_server_root_path);
    EmbeddedTestServerAcceptConnections();
  }

  // Records requests that are sent to embedded_test_server() during the test.
  void RecordRequest(const net::test_server::HttpRequest& request) {
    base::AutoLock lock(requests_to_server_lock_);
    requests_to_server_[request.GetURL()] = request;
    if (url_to_wait_for_ != request.GetURL()) {
      return;
    }
    ASSERT_TRUE(wait_for_request_run_loop_);
    url_to_wait_for_ = GURL();
    wait_for_request_run_loop_->Quit();
  }

  // Waits for `url_to_wait_for` request to be seen by the test and then
  // confirms that the value of header with `header_name` matches
  // `expected_header_value`.
  bool WaitForRequestAndCheckHeaderValue(
      const GURL& url_to_wait_for,
      const char* header_name,
      const std::string& expected_header_value) {
    {
      SCOPED_TRACE(
          base::StringPrintf("waiting for url request: %s to be captured",
                             url_to_wait_for.spec()));
      WaitForRequest(url_to_wait_for);
    }

    std::string header_value =
        GetHeaderValueFromRequest(url_to_wait_for, header_name);
    if (expected_header_value == header_value) {
      return true;
    }
    ADD_FAILURE() << "header name: " << header_name
                  << " for request: " << url_to_wait_for.spec()
                  << " had value: " << header_value
                  << " instead of expected value: " << expected_header_value;
    return false;
  }

  // Waits for `url_to_wait_for` to be requested from the embedded_test_server()
  // during the test.
  void WaitForRequest(const GURL& url_to_wait_for) {
    {
      base::AutoLock lock(requests_to_server_lock_);

      CHECK(url_to_wait_for_.is_empty(), base::NotFatalUntil::M161);
      CHECK(!wait_for_request_run_loop_, base::NotFatalUntil::M161);

      if (requests_to_server_.count(url_to_wait_for)) {
        return;
      }
      url_to_wait_for_ = url_to_wait_for;
      wait_for_request_run_loop_ = std::make_unique<base::RunLoop>();
    }

    wait_for_request_run_loop_->Run();
    wait_for_request_run_loop_.reset();
  }

  // Gets the request headers for `url_request` that was seen during the test.
  // If the request wasn't recorded, or the header isn't present on the request
  // then return an empty string.
  std::string GetHeaderValueFromRequest(const GURL& url_request,
                                        const char* header_name) {
    base::AutoLock lock(requests_to_server_lock_);
    const auto url_request_search = requests_to_server_.find(url_request);
    if (url_request_search == requests_to_server_.end()) {
      ADD_FAILURE() << "url_request: " << url_request.spec()
                    << " wasn't seen during the test";
      return "";
    }
    const auto headers_for_request = url_request_search->second.headers;
    auto header = headers_for_request.find(header_name);
    if (header == headers_for_request.end()) {
      return "";
    }
    return header->second;
  }

 private:
  // Requests observed by the EmbeddedTestServer. This is accessed on both the
  // UI and the EmbeddedTestServer's IO thread. Access is protected by
  // `requests_to_server_lock_`.
  std::map<GURL, net::test_server::HttpRequest> requests_to_server_
      GUARDED_BY(requests_to_server_lock_);
  // URL that `wait_for_request_run_loop_` is currently waiting to observe.
  GURL url_to_wait_for_ GUARDED_BY(requests_to_server_lock_);
  // RunLoop to quit when a request for `url_to_wait_for_` is observed.
  std::unique_ptr<base::RunLoop> wait_for_request_run_loop_;
  base::Lock requests_to_server_lock_;
};

// Tests the behavior of a privileged (background) context when it
// attempts to set forbidden and non-forbidden headers on fetch() requests to a
// URL for which the extension has host_permissions.
IN_PROC_BROWSER_TEST_P(ExtensionFetchHeadersTest,
                       SetFetchHeadersFromExtensionBackground) {
  const Extension* extension = LoadExtension(test_data_dir_.AppendASCII(
      "fetch/fetch_headers/set_headers_test_extension"));
  ASSERT_TRUE(extension);

  // Explicitly tell the background script to run the fetch() header setting
  // tests. We do this explicitly so the background script doesn't automatically
  // run the tests during the other C++ test cases (popup/content/user script).
  ResultCatcher catcher;
  extensions::BackgroundScriptExecutor::ExecuteScriptAsync(
      profile(), extension->id(), "runBackgroundTests();");
  ASSERT_TRUE(catcher.GetNextResult()) << catcher.message();

  // Confirm that headers that are not forbidden are allowed to be set on a
  // fetch() request by an extension background script.
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL("/fetch_allowed.html"),
      /*header_name=*/"Content-Type",
      /*expected_header_value=*/"text/testing"));
  // Confirm if headers that are forbidden are allowed (based on feature state)
  // to be set on a fetch() request by an extension background script (they're
  // overridden).
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL("/fetch_forbidden.html?test=fetchAndSet"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/
      IsParamFeatureEnabled() ? "fakescheme://fakehostname" : ""));

  // Confirm if headers that are forbidden are allowed (based on feature state)
  // on a POST request. This verifies the network service does not
  // unconditionally clobber the explicitly set Origin header when it normally
  // calculates the Origin for POST.
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL(
          "/fetch_forbidden.html?test=fetchPostAndSet"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/
      IsParamFeatureEnabled() ? "fakescheme://fakehostname"
                              : extension->origin().Serialize()));

  // Confirm if headers that are forbidden are allowed using Headers.set().
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL(
          "/fetch_forbidden.html?test=headersApiSet"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/
      IsParamFeatureEnabled() ? "fakescheme://fakehostname" : ""));

  // Confirm if headers that are forbidden are not allowed to be
  // Headers.delete()-ed. Even if the feature is enabled, the deletion is
  // ignored because the feature only allows bypassing the restriction for
  // setting/appending the header, not deleting it. Therefore, the header that
  // was set in the previous step will remain on the request.
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL(
          "/fetch_forbidden.html?test=headersApiRemove"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/
      IsParamFeatureEnabled() ? "fakescheme://fakehostname" : ""));
}

// Tests the behavior of a privileged (extension resource) context when it
// attempts to set forbidden and non-forbidden headers on fetch() requests to a
// URL for which the extension has host_permissions.
IN_PROC_BROWSER_TEST_P(ExtensionFetchHeadersTest,
                       SetFetchHeadersFromExtensionResource) {
  const Extension* extension = LoadExtension(test_data_dir_.AppendASCII(
      "fetch/fetch_headers/set_headers_test_extension"));
  ASSERT_TRUE(extension);

  // Opening extension popup causes popup script to run the fetch() header
  // setting tests.
  {
    SCOPED_TRACE("waiting for extension popup to open");
    // Open popup and test allowed and forbidden header setting.
    extensions::ExtensionHostTestHelper popup_waiter(profile(),
                                                     extension->id());
    popup_waiter.RestrictToType(extensions::mojom::ViewType::kExtensionPopup);
    ExtensionActionTestHelper::Create(browser())->Press(extension->id());
    popup_waiter.WaitForHostCompletedFirstLoad();
  }

  // Confirm that headers that are not forbidden are allowed to be set on a
  // fetch() request by an extension resource (popup) script.
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL("/fetch_allowed.html"),
      /*header_name=*/"Content-Type",
      /*expected_header_value=*/"text/testing"));
  // Confirm if headers that are forbidden are allowed (based on feature state)
  // to be set on a fetch() request by an extension resource (popup) (they're
  // overridden).
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL("/fetch_forbidden.html?test=fetchAndSet"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/
      IsParamFeatureEnabled() ? "fakescheme://fakehostname" : ""));

  // Confirm if headers that are forbidden are allowed on a POST request (based
  // on feature state). This verifies the network service does not
  // unconditionally clobber the explicitly set Origin header when it normally
  // calculates the Origin for POST.
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL(
          "/fetch_forbidden.html?test=fetchPostAndSet"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/
      IsParamFeatureEnabled() ? "fakescheme://fakehostname"
                              : extension->origin().Serialize()));

  // Confirm if headers that are forbidden are allowed (based on feature state)
  // using Headers.set().
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL(
          "/fetch_forbidden.html?test=headersApiSet"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/
      IsParamFeatureEnabled() ? "fakescheme://fakehostname" : ""));

  // Confirm if headers that are forbidden are not allowed to be
  // Headers.delete()-ed. Even if the feature is enabled, the deletion is
  // ignored because the feature only allows bypassing the restriction for
  // setting/appending the header, not deleting it. Therefore, the header that
  // was set in the previous step will remain on the request.
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL(
          "/fetch_forbidden.html?test=headersApiRemove"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/
      IsParamFeatureEnabled() ? "fakescheme://fakehostname" : ""));
}

// Tests the behavior of an unprivileged (content script) context when it
// attempts to set forbidden and non-forbidden headers on fetch() requests to a
// URL for which the extension has host_permissions.
IN_PROC_BROWSER_TEST_P(ExtensionFetchHeadersTest,
                       SetFetchHeadersFromExtensionContentScript) {
  const Extension* extension = LoadExtension(test_data_dir_.AppendASCII(
      "fetch/fetch_headers/set_headers_test_extension"));
  ASSERT_TRUE(extension);

  // Navigating to URL causes content script to run the fetch() header setting
  // tests.
  {
    SCOPED_TRACE(
        "waiting for page to load and content script to finish running");
    content::WebContents* web_contents = GetActiveWebContents();
    ResultCatcher content_script_catcher;
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(),
        embedded_test_server()->GetURL("/fetch_from_content_script.html")));
    ASSERT_TRUE(content::WaitForLoadStop(web_contents));
    EXPECT_TRUE(content_script_catcher.GetNextResult())
        << content_script_catcher.message();
  }

  // Confirm that headers that are not forbidden are allowed to be set on a
  // fetch() request by a content script.
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL("/fetch_allowed.html"),
      /*header_name=*/"Content-Type",
      /*expected_header_value=*/"text/testing"));
  // Confirm that headers that are forbidden are not allowed to be set on a
  // fetch() request by a content script, regardless of the feature state.
  // Content scripts do not inherit extension privileges for forbidden headers.
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL("/fetch_forbidden.html?test=fetchAndSet"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/""));

  // The explicitly set Origin header is stripped, so the POST request will have
  // the default request initiator origin (which is the page's origin, not the
  // extension's).
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL(
          "/fetch_forbidden.html?test=fetchPostAndSet"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/
      url::Origin::Create(embedded_test_server()->GetURL("/")).Serialize()));

  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL(
          "/fetch_forbidden.html?test=headersApiSet"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/""));

  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL(
          "/fetch_forbidden.html?test=headersApiRemove"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/""));
}

// Tests the behavior of a user script context when it attempts to set forbidden
// and non-forbidden headers on fetch() requests to a URL for which the
// extension has host_permissions.
IN_PROC_BROWSER_TEST_P(ExtensionFetchHeadersTest,
                       SetFetchHeadersFromExtensionUserScript) {
  const Extension* extension = LoadExtension(test_data_dir_.AppendASCII(
      "fetch/fetch_headers/set_headers_test_extension"));
  ASSERT_TRUE(extension);

  // Allow the userScripts API to be available for this test.
  extensions::user_scripts_test_util::SetUserScriptsAPIAllowed(
      profile(), extension->id(), true);

  // Tell the background script to register the user script.
  ExtensionTestMessageListener user_script_registered_listener(
      "user_script_registered");
  extensions::BackgroundScriptExecutor::ExecuteScriptAsync(
      profile(), extension->id(), "registerUserScript();");
  ASSERT_TRUE(user_script_registered_listener.WaitUntilSatisfied());

  // Navigating to URL causes the user script to run the fetch() header setting
  // requests.
  {
    SCOPED_TRACE("waiting for page to load and user script to finish running");
    ExtensionTestMessageListener user_script_ran_listener(
        "user_script_fetches_completed");
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(),
        embedded_test_server()->GetURL("/fetch_from_user_script.html")));
    ASSERT_TRUE(user_script_ran_listener.WaitUntilSatisfied());
  }

  // Confirm that headers that are not forbidden are allowed to be set on a
  // fetch() request by a user script.
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL("/fetch_allowed.html"),
      /*header_name=*/"Content-Type",
      /*expected_header_value=*/"text/testing"));
  // Confirm that headers that are forbidden are not allowed to be set on a
  // fetch() request by a user script, regardless of the feature state. User
  // scripts do not inherit extension privileges for forbidden headers.
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL("/fetch_forbidden.html?test=fetchAndSet"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/""));

  // The explicitly set Origin header is stripped, so the POST request will have
  // the default request initiator origin (which is the page's origin, not the
  // extension's).
  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL(
          "/fetch_forbidden.html?test=fetchPostAndSet"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/
      url::Origin::Create(embedded_test_server()->GetURL("/")).Serialize()));

  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL(
          "/fetch_forbidden.html?test=headersApiSet"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/""));

  EXPECT_TRUE(WaitForRequestAndCheckHeaderValue(
      embedded_test_server()->GetURL(
          "/fetch_forbidden.html?test=headersApiRemove"),
      /*header_name=*/"Origin",
      /*expected_header_value=*/""));
}

// Toggle `network::features::kNetworkBypassRequestForbiddenHeadersCheck`.
INSTANTIATE_TEST_SUITE_P(All, ExtensionFetchHeadersTest, testing::Bool());

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Tests that the Dice response header is removed from Gaia responses delivered
// to extension contexts. The test extension fetches from both its service
// worker (no frame) and an extension page (frame).
class ExtensionFetchDiceHeaderStripTest : public ExtensionApiTest {
 public:
  void SetUp() override {
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleDiceHeaderRequest));
    // The server must listen before `SetUpCommandLine()` to know its port.
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    ExtensionApiTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ExtensionApiTest::SetUpCommandLine(command_line);
    // Use the exact scheme, host and port of the test server, so that the
    // responses are recognized as coming from Gaia.
    command_line->AppendSwitchASCII(
        ::switches::kGaiaUrl,
        embedded_test_server()->GetURL("gaia.test", "/").spec());
  }

  void SetUpOnMainThread() override {
    ExtensionApiTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->StartAcceptingConnections();
  }

 protected:
  // Dice response header value returned by the test server.
  static constexpr char kDiceHeaderValue[] =
      "action=SIGNIN,authuser=0,id=12345,email=user@example.com";

  // Loads an MV3 extension with broad host permissions, which also cover Gaia
  // hosts with a trailing dot.
  const Extension* LoadTestExtension() {
    extension_dir_.WriteManifest(R"({
      "name": "Dice header fetch test",
      "version": "1",
      "manifest_version": 3,
      "background": {"service_worker": "background.js"},
      "host_permissions": ["<all_urls>"]
    })");
    extension_dir_.WriteFile(FILE_PATH_LITERAL("background.js"), "");
    extension_dir_.WriteFile(FILE_PATH_LITERAL("page.html"), "<html></html>");
    return LoadExtension(extension_dir_.UnpackedPath());
  }

  // Returns the Dice header of the test server response on `host`, as read by a
  // fetch() from the extension service worker (no frame).
  std::string FetchFromServiceWorker(const Extension& extension,
                                     std::string_view host) {
    base::Value result = BackgroundScriptExecutor::ExecuteScript(
        profile(), extension.id(),
        base::StrCat({FetchScript(host),
                      ".then(r => chrome.test.sendScriptResult(r));"}),
        BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
    return result.is_string() ? result.GetString() : "unexpected result";
  }

  // Same as above, from an extension page (frame).
  std::string FetchFromExtensionPage(const Extension& extension,
                                     std::string_view host) {
    content::WebContents* web_contents = GetActiveWebContents();
    if (web_contents->GetLastCommittedURL() !=
        extension.ResolveExtensionURL("page.html")) {
      EXPECT_TRUE(content::NavigateToURL(
          web_contents, extension.ResolveExtensionURL("page.html")));
    }
    return content::EvalJs(web_contents, FetchScript(host)).ExtractString();
  }

 private:
  // Script resolving to the Dice header value, "null" if not readable, or
  // "error" if the fetch fails.
  std::string FetchScript(std::string_view host) {
    return content::JsReplace(
        R"((async () => {
          try {
            const response = await fetch($1);
            return response.headers.get('X-Chrome-ID-Consistency-Response') ??
                'null';
          } catch (e) {
            return 'error';
          }
        })())",
        embedded_test_server()->GetURL(host, "/dice_response_header"));
  }

  // Responds with the Dice response header on any host.
  static std::unique_ptr<net::test_server::HttpResponse>
  HandleDiceHeaderRequest(const net::test_server::HttpRequest& request) {
    if (!net::test_server::ShouldHandle(request, "/dice_response_header")) {
      return nullptr;
    }
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_content_type("text/plain");
    response->set_content("Dice response header");
    response->AddCustomHeader("X-Chrome-ID-Consistency-Response",
                              kDiceHeaderValue);
    response->AddCustomHeader("Cache-Control", "no-store");
    return response;
  }

  TestExtensionDir extension_dir_;
};

// The non-Gaia cases check that the test server sends the Dice header and that
// it is readable, so that the Gaia cases are meaningful.
IN_PROC_BROWSER_TEST_F(ExtensionFetchDiceHeaderStripTest,
                       DiceHeaderHiddenFromExtensionFetch) {
  const Extension* extension = LoadTestExtension();
  ASSERT_TRUE(extension);

  EXPECT_EQ("null", FetchFromServiceWorker(*extension, "gaia.test"));
  // Trailing dots in the Gaia host are ignored.
  EXPECT_EQ("null", FetchFromServiceWorker(*extension, "gaia.test."));
  EXPECT_EQ(kDiceHeaderValue,
            FetchFromServiceWorker(*extension, "example.test"));

  EXPECT_EQ("null", FetchFromExtensionPage(*extension, "gaia.test"));
  EXPECT_EQ(kDiceHeaderValue,
            FetchFromExtensionPage(*extension, "example.test"));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

}  // namespace

}  // namespace extensions
