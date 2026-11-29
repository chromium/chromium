// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_url_loader_factory_interceptor.h"

#include <tuple>
#include <utility>

#include "base/test/bind.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_mock_cert_verifier.h"
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "google_apis/gaia/gaia_urls.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/isolation_info.h"
#include "net/base/net_errors.h"
#include "net/cookies/site_for_cookies.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "url/origin.h"

namespace contextual_tasks {

namespace {

const char kTestEmail[] = "test@example.com";
const char kTestHost[] = "www.google.com";
const char kTestSubHost[] = "sub.google.com";
const char kDenylistHost[] = "lh3.google.com";

constexpr char kNavigateWebviewScript[] = R"(
    (async () => {
      const waitFor = (selector, scope = document) => {
        return new Promise(resolve => {
          if (scope.querySelector(selector)) {
            return resolve(scope.querySelector(selector));
          }
          const observer = new MutationObserver(() => {
            if (scope.querySelector(selector)) {
              observer.disconnect();
              resolve(scope.querySelector(selector));
            }
          });
          observer.observe(scope, {childList: true, subtree: true});
        });
      };
      const app = await waitFor('contextual-tasks-app');
      await new Promise(resolve => {
        app.setOnLoadStartFinishedCallbackForTesting(resolve);
      });
      if (!app.shadowRoot) {
        await customElements.whenDefined('contextual-tasks-app');
      }
      const webview = await waitFor('#threadFrame', app.shadowRoot);
      webview.src = $1;
    })();
  )";

}  // namespace

class ContextualTasksUrlLoaderFactoryInterceptorBrowserTest
    : public InProcessBrowserTest {
 public:
  ContextualTasksUrlLoaderFactoryInterceptorBrowserTest()
      : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksForceEntryPointEligibility},
        {contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksSidePanelRearchitecture});
  }
  ~ContextualTasksUrlLoaderFactoryInterceptorBrowserTest() override = default;

  void SetUp() override {
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.AddDefaultHandlers(GetChromeTestDataDir());
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &ContextualTasksUrlLoaderFactoryInterceptorBrowserTest::HandleRequest,
        base::Unretained(this)));
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &ContextualTasksUrlLoaderFactoryInterceptorBrowserTest::
            HandlePreflightRetryRequest,
        base::Unretained(this)));
    https_server_.RegisterRequestHandler(base::BindRepeating(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (request.relative_url.find("/echoheader") != std::string::npos ||
              request.relative_url.find("/preflight-retry") !=
                  std::string::npos) {
            return nullptr;
          }
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          return response;
        }));
    ASSERT_TRUE(https_server_.InitializeAndListen());

    InProcessBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch("ignore-certificate-errors");
    command_line->AppendSwitch("disable-crash-on-webui-js-error");
    mock_cert_verifier_.SetUpCommandLine(command_line);
  }

  void SetUpInProcessBrowserTestFixture() override {
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &ContextualTasksUrlLoaderFactoryInterceptorBrowserTest::
                    OnWillCreateBrowserContextServices,
                base::Unretained(this)));
    mock_cert_verifier_.SetUpInProcessBrowserTestFixture();
  }

  void TearDownInProcessBrowserTestFixture() override {
    mock_cert_verifier_.TearDownInProcessBrowserTestFixture();
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule(kTestHost, "127.0.0.1");
    host_resolver()->AddRule(kTestSubHost, "127.0.0.1");
    host_resolver()->AddRule(kDenylistHost, "127.0.0.1");
    host_resolver()->AddRule(GaiaUrls::GetInstance()->gaia_origin().host(),
                             "127.0.0.1");
    https_server_.StartAcceptingConnections();

    // Sign in.
    identity_test_environment_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(
            browser()->GetProfile());
    identity_test_environment_adaptor_->identity_test_env()
        ->MakePrimaryAccountAvailable(kTestEmail,
                                      signin::ConsentLevel::kSignin);
    identity_test_environment_adaptor_->identity_test_env()
        ->SetAutomaticIssueOfAccessTokens(true);
  }

  void TearDownOnMainThread() override {
    identity_test_environment_adaptor_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);

    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          auto service =
              std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
                  *Profile::FromBrowserContext(context)->GetPrefs(), nullptr,
                  nullptr, nullptr);
          ON_CALL(*service, IsAimEligible())
              .WillByDefault(testing::Return(true));
          ON_CALL(*service, IsAimUrl(testing::_, testing::_))
              .WillByDefault(testing::Return(false));
          ON_CALL(*service, IsAimHost(testing::_, testing::_))
              .WillByDefault(testing::Return(false));
          return service;
        }));

    contextual_tasks::ContextualTasksServiceFactory::GetInstance()
        ->SetTestingFactory(
            context,
            base::BindRepeating(
                [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                  return std::make_unique<testing::NiceMock<
                      contextual_tasks::MockContextualTasksService>>();
                }));
  }

  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url.find("/echoheader?Authorization") !=
            std::string::npos ||
        request.relative_url.find("/ListAccounts") != std::string::npos) {
      if (request.method == net::test_server::METHOD_OPTIONS) {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->AddCustomHeader("Access-Control-Allow-Origin", "*");
        response->AddCustomHeader("Access-Control-Allow-Headers",
                                  "Authorization, Cookie");
        return response;
      }

      auto it = request.headers.find("Authorization");
      std::string auth_header_value;
      if (it != request.headers.end()) {
        auth_header_value = it->second;
      }

      auto it_ua = request.headers.find("Sec-CH-UA-Full-Version-List");
      std::string ua_header_value;
      if (it_ua != request.headers.end()) {
        ua_header_value = it_ua->second;
      }

      auto it_cookie = request.headers.find("Cookie");
      std::string cookie_header_value;
      if (it_cookie != request.headers.end()) {
        cookie_header_value = it_cookie->second;
      }

      if (!auth_header_value.empty() || !ua_header_value.empty() ||
          !cookie_header_value.empty() ||
          request.relative_url.find("onegoogle") != std::string::npos ||
          request.relative_url.find("denylist") != std::string::npos ||
          request.relative_url.find("untrusted") != std::string::npos) {
        content::GetUIThreadTaskRunner({})->PostTask(
            FROM_HERE,
            base::BindOnce(
                &ContextualTasksUrlLoaderFactoryInterceptorBrowserTest::
                    OnHeadersCaptured,
                base::Unretained(this), auth_header_value, ua_header_value,
                cookie_header_value));
      }
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      auto it_origin = request.headers.find("Origin");
      if (it_origin != request.headers.end()) {
        response->AddCustomHeader("Access-Control-Allow-Origin",
                                  it_origin->second);
        response->AddCustomHeader("Access-Control-Allow-Credentials", "true");
      }
      if (request.relative_url.find("set_cookie=1") != std::string::npos) {
        response->AddCustomHeader(
            "Set-Cookie",
            "injected_cookie=injected_value; Secure; SameSite=None");
      }
      return response;
    }
    return nullptr;
  }

  std::unique_ptr<net::test_server::HttpResponse> HandlePreflightRetryRequest(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url.find("/preflight-retry") == std::string::npos) {
      return nullptr;
    }

    if (request.method == net::test_server::METHOD_OPTIONS) {
      // Return a redirect to trigger kPreflightDisallowedRedirect.
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_FOUND);  // 302
      response->AddCustomHeader("Location", "/somewhere-else");
      return response;
    }

    if (request.method == net::test_server::METHOD_GET) {
      // Verify Authorization header is missing.
      auto it = request.headers.find("Authorization");
      if (it == request.headers.end()) {
        content::GetUIThreadTaskRunner({})->PostTask(
            FROM_HERE,
            base::BindOnce(
                &ContextualTasksUrlLoaderFactoryInterceptorBrowserTest::
                    OnRetrySuccess,
                base::Unretained(this)));
      }
      return std::make_unique<net::test_server::BasicHttpResponse>();
    }
    return nullptr;
  }

  void OnHeadersCaptured(const std::string& auth_header,
                         const std::string& ua_header,
                         const std::string& cookie_header) {
    captured_auth_header_ = auth_header;
    captured_ua_header_ = ua_header;
    captured_cookie_header_ = cookie_header;
    if (header_capture_quit_closure_) {
      std::move(header_capture_quit_closure_).Run();
    }
  }

  void OnRetrySuccess() {
    if (retry_test_success_closure_) {
      std::move(retry_test_success_closure_).Run();
    }
  }

 protected:
  std::string captured_auth_header_;
  std::string captured_ua_header_;
  std::string captured_cookie_header_;
  base::OnceClosure header_capture_quit_closure_;
  base::OnceClosure retry_test_success_closure_;
  base::test::ScopedFeatureList feature_list_;
  net::EmbeddedTestServer https_server_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_environment_adaptor_;
  base::CallbackListSubscription create_services_subscription_;
  content::ContentMockCertVerifier mock_cert_verifier_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksUrlLoaderFactoryInterceptorBrowserTest,
                       AuthorizationHeaderInjected) {
  base::RunLoop run_loop;
  header_capture_quit_closure_ = run_loop.QuitClosure();

  // Navigate to the Contextual Tasks WebUI.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));

  // Wait for the WebUI to load and create the webview.
  content::WebContents* web_ui_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  // Script to find the webview and navigate it.
  // Note: We access the shadowRoot of the app.
  std::string script = content::JsReplace(
      kNavigateWebviewScript,
      https_server_.GetURL(kTestHost, "/echoheader?Authorization").spec());

  EXPECT_TRUE(content::ExecJs(web_ui_contents, script));

  // Wait for the request to reach the server.
  run_loop.Run();

  // Verify the header. The IdentityTestEnvironment issues tokens like
  // "access_token_...".
  EXPECT_THAT(captured_auth_header_,
              testing::StartsWith("Bearer access_token"));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUrlLoaderFactoryInterceptorBrowserTest,
                       AuthorizationHeaderNotAppendedWhenAlreadyExists) {
  base::RunLoop run_loop;
  header_capture_quit_closure_ = run_loop.QuitClosure();

  // Navigate to the Contextual Tasks WebUI.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));

  // Wait for the WebUI to load and create the webview.
  content::WebContents* web_ui_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  // Script to find the webview and perform a cross-origin fetch.
  // We navigate the webview to about:blank (no interception), then
  // fetch from kTestHost (interception enabled).
  GURL target_url = https_server_.GetURL(kTestHost, "/blank.html");
  GURL fetch_url = https_server_.GetURL(kTestHost, "/echoheader?Authorization");

  std::string script = content::JsReplace(
      R"(
    (async () => {
      const waitFor = (selector, scope = document) => {
        return new Promise(resolve => {
          if (scope.querySelector(selector)) {
            return resolve(scope.querySelector(selector));
          }
          const observer = new MutationObserver(() => {
            if (scope.querySelector(selector)) {
              observer.disconnect();
              resolve(scope.querySelector(selector));
            }
          });
          observer.observe(scope, {childList: true, subtree: true});
        });
      };

      const app = await waitFor('contextual-tasks-app');
      await new Promise(resolve => {
        app.setOnLoadStartFinishedCallbackForTesting(resolve);
      });
      if (!app.shadowRoot) {
        await customElements.whenDefined('contextual-tasks-app');
      }
      const webview = await waitFor('#threadFrame', app.shadowRoot);

      // Navigate webview first
      const targetUrl = $1;
      webview.src = targetUrl;

      // Wait for load
      await new Promise((resolve, reject) => {
        const stop = () => {
            webview.removeEventListener('loadstop', stop);
            webview.removeEventListener('loadabort', abort);
            resolve();
        };
        const abort = (e) => {
            if (e.url === targetUrl) {
                webview.removeEventListener('loadstop', stop);
                webview.removeEventListener('loadabort', abort);
                reject('Load aborted for ' + e.url + ': ' + e.reason);
            }
        };
        webview.addEventListener('loadstop', stop);
        webview.addEventListener('loadabort', abort);
      });

      // Execute fetch inside webview
      webview.executeScript({code: `fetch($2, {headers: {'Authorization': 'Custom foo'}});`});
    })();
  )",
      target_url.spec(), fetch_url.spec());

  EXPECT_TRUE(content::ExecJs(web_ui_contents, script));

  // Wait for the request to reach the server.
  run_loop.Run();

  // Verify the header. The existing header should be preserved and NOT appended
  // to.
  EXPECT_EQ(captured_auth_header_, "Custom foo");
}

class
    ContextualTasksUrlLoaderFactoryInterceptorFullVersionListDisabledBrowserTest
    : public ContextualTasksUrlLoaderFactoryInterceptorBrowserTest {
 public:
  ContextualTasksUrlLoaderFactoryInterceptorFullVersionListDisabledBrowserTest() {
    feature_list_.Reset();
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksForceEntryPointEligibility},
        {contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksSidePanelRearchitecture,
         kContextualTasksSendFullVersionListEnabled});
  }
};

class ContextualTasksUrlLoaderFactoryInterceptorFullVersionListBrowserTest
    : public ContextualTasksUrlLoaderFactoryInterceptorBrowserTest {
 public:
  ContextualTasksUrlLoaderFactoryInterceptorFullVersionListBrowserTest() {
    feature_list_.Reset();
    feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksForceEntryPointEligibility,
         kContextualTasksSendFullVersionListEnabled},
        {contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksSidePanelRearchitecture});
  }
};

IN_PROC_BROWSER_TEST_F(
    ContextualTasksUrlLoaderFactoryInterceptorFullVersionListDisabledBrowserTest,
    FullVersionListHeaderNotInjected) {
  base::RunLoop run_loop;
  header_capture_quit_closure_ = run_loop.QuitClosure();

  // Navigate to the Contextual Tasks WebUI.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));

  content::WebContents* web_ui_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  std::string script = content::JsReplace(
      kNavigateWebviewScript,
      https_server_.GetURL(kTestHost, "/echoheader?Authorization").spec());

  EXPECT_TRUE(content::ExecJs(web_ui_contents, script));

  run_loop.Run();

  EXPECT_TRUE(captured_ua_header_.empty());
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksUrlLoaderFactoryInterceptorFullVersionListBrowserTest,
    FullVersionListHeaderInjected) {
  base::RunLoop run_loop;
  header_capture_quit_closure_ = run_loop.QuitClosure();

  // Navigate to the Contextual Tasks WebUI.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));

  content::WebContents* web_ui_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  std::string script = content::JsReplace(
      kNavigateWebviewScript,
      https_server_.GetURL(kTestHost, "/echoheader?Authorization").spec());

  EXPECT_TRUE(content::ExecJs(web_ui_contents, script));

  run_loop.Run();

  EXPECT_FALSE(captured_ua_header_.empty());
  EXPECT_THAT(captured_ua_header_, testing::HasSubstr("Chromium"));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUrlLoaderFactoryInterceptorBrowserTest,
                       PreflightRedirectTriggersRetry) {
  base::RunLoop run_loop;
  retry_test_success_closure_ = run_loop.QuitClosure();

  // Navigate to the Contextual Tasks WebUI.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));

  // Wait for the WebUI to load and create the webview.
  content::WebContents* web_ui_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  // Script to find the webview and perform a cross-origin fetch.
  // We navigate the webview to about:blank (no interception), then
  // fetch from "sub.google.com" (interception enabled).
  GURL target_url = https_server_.GetURL(kTestHost, "/blank.html");
  GURL fetch_url = https_server_.GetURL(kTestSubHost, "/preflight-retry");

  std::string script = content::JsReplace(
      R"(
    (async () => {
      const waitFor = (selector, scope = document) => {
        return new Promise(resolve => {
          if (scope.querySelector(selector)) {
            return resolve(scope.querySelector(selector));
          }
          const observer = new MutationObserver(() => {
            if (scope.querySelector(selector)) {
              observer.disconnect();
              resolve(scope.querySelector(selector));
            }
          });
          observer.observe(scope, {childList: true, subtree: true});
        });
      };

      const app = await waitFor('contextual-tasks-app');
      await new Promise(resolve => {
        app.setOnLoadStartFinishedCallbackForTesting(resolve);
      });
      if (!app.shadowRoot) {
        await customElements.whenDefined('contextual-tasks-app');
      }
      const webview = await waitFor('#threadFrame', app.shadowRoot);

      // Navigate webview first
      const targetUrl = $1;
      webview.src = targetUrl;

      // Wait for load
      await new Promise((resolve, reject) => {
        const stop = () => {
            webview.removeEventListener('loadstop', stop);
            webview.removeEventListener('loadabort', abort);
            resolve();
        };
        const abort = (e) => {
            if (e.url === targetUrl) {
                webview.removeEventListener('loadstop', stop);
                webview.removeEventListener('loadabort', abort);
                reject('Load aborted for ' + e.url + ': ' + e.reason);
            }
        };
        webview.addEventListener('loadstop', stop);
        webview.addEventListener('loadabort', abort);
      });

      // Execute fetch inside webview
      webview.executeScript({code: `fetch($2, {mode: 'cors'});`});
    })();
  )",
      target_url.spec(), fetch_url.spec());

  EXPECT_TRUE(content::ExecJs(web_ui_contents, script));

  // Wait for the retry request to reach the server.
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUrlLoaderFactoryInterceptorBrowserTest,
                       OneGoogleUrlDoesNotHaveAuthToken) {
  base::RunLoop run_loop;
  header_capture_quit_closure_ = run_loop.QuitClosure();

  // Navigate to the Contextual Tasks WebUI.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));

  // Wait for the WebUI to load and create the webview.
  content::WebContents* web_ui_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  // Script to find the webview and navigate it.
  // Note: We access the shadowRoot of the app.
  std::string script = content::JsReplace(
      kNavigateWebviewScript,
      https_server_.GetURL(kTestHost, "/onegoogle/echoheader?Authorization")
          .spec());

  EXPECT_TRUE(content::ExecJs(web_ui_contents, script));

  // Wait for the request to reach the server.
  run_loop.Run();

  // Verify the header.
  EXPECT_TRUE(captured_auth_header_.empty());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUrlLoaderFactoryInterceptorBrowserTest,
                       DenylistUrlDoesNotHaveAuthToken) {
  base::RunLoop run_loop;
  header_capture_quit_closure_ = run_loop.QuitClosure();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));

  content::WebContents* web_ui_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  std::string script = content::JsReplace(
      kNavigateWebviewScript,
      https_server_.GetURL(kDenylistHost, "/denylist/echoheader?Authorization")
          .spec());

  EXPECT_TRUE(content::ExecJs(web_ui_contents, script));

  run_loop.Run();

  EXPECT_TRUE(captured_auth_header_.empty());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUrlLoaderFactoryInterceptorBrowserTest,
                       UntrustedInitiatorOriginDoesNotHaveAuthToken) {
  base::RunLoop run_loop;
  header_capture_quit_closure_ = run_loop.QuitClosure();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));

  content::WebContents* web_ui_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  // Destination is a trusted Google host, but initiator will be an untrusted
  // data: origin.
  GURL fetch_url =
      https_server_.GetURL(kTestHost, "/untrusted/echoheader?Authorization");

  std::string script = content::JsReplace(
      R"(
    (async () => {
      const waitFor = (selector, scope = document) => {
        return new Promise(resolve => {
          if (scope.querySelector(selector)) {
            return resolve(scope.querySelector(selector));
          }
          const observer = new MutationObserver(() => {
            if (scope.querySelector(selector)) {
              observer.disconnect();
              resolve(scope.querySelector(selector));
            }
          });
          observer.observe(scope, {childList: true, subtree: true});
        });
      };

      const app = await waitFor('contextual-tasks-app');
      await new Promise(resolve => {
        app.setOnLoadStartFinishedCallbackForTesting(resolve);
      });
      if (!app.shadowRoot) {
        await customElements.whenDefined('contextual-tasks-app');
      }
      const webview = await waitFor('#threadFrame', app.shadowRoot);

      // Navigate webview to an untrusted origin (data: URL).
      const targetUrl = 'data:text/html,<html><body></body></html>';
      webview.src = targetUrl;

      // Wait for load
      await new Promise((resolve, reject) => {
        const stop = () => {
            webview.removeEventListener('loadstop', stop);
            webview.removeEventListener('loadabort', abort);
            resolve();
        };
        const abort = (e) => {
            if (e.url === targetUrl) {
                webview.removeEventListener('loadstop', stop);
                webview.removeEventListener('loadabort', abort);
                reject('Load aborted for ' + e.url + ': ' + e.reason);
            }
        };
        webview.addEventListener('loadstop', stop);
        webview.addEventListener('loadabort', abort);
      });

      // Execute fetch inside webview to trusted Google destination.
      webview.executeScript({code: `fetch($1, {mode: 'cors'});`});
    })();
  )",
      fetch_url.spec());

  EXPECT_TRUE(content::ExecJs(web_ui_contents, script));

  run_loop.Run();

  // Verify that the Authorization header was NOT injected.
  EXPECT_TRUE(captured_auth_header_.empty());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUrlLoaderFactoryInterceptorBrowserTest,
                       ListAccountsIntercepted) {
  base::RunLoop run_loop;
  header_capture_quit_closure_ = run_loop.QuitClosure();

  // Set a cookie in the main profile for the Gaia host.
  GURL gaia_url =
      GURL("https://" + GaiaUrls::GetInstance()->gaia_origin().host());

  ASSERT_TRUE(
      content::SetCookie(browser()->GetProfile(), gaia_url,
                         "test_cookie=test_value; Secure; SameSite=None"));

  // Navigate to the Contextual Tasks WebUI.

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));

  // Wait for the WebUI to load and create the webview.
  content::WebContents* web_ui_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  // Script to find the webview and perform a fetch to /ListAccounts from a
  // trusted Google origin. We use credentials: 'include' to ensure cookies are
  // sent, and set_cookie=1 to verify that Set-Cookie responses from the
  // intercepted hop are not saved into the main profile's cookie jar.
  GURL target_url = https_server_.GetURL(kTestHost, "/blank.html");
  GURL fetch_url =
      https_server_.GetURL(GaiaUrls::GetInstance()->gaia_origin().host(),
                           "/ListAccounts?set_cookie=1");

  std::string script = content::JsReplace(
      R"(
    (async () => {

      const waitFor = (selector, scope = document) => {
        return new Promise(resolve => {
          if (scope.querySelector(selector)) {

            return resolve(scope.querySelector(selector));
          }
          const observer = new MutationObserver(() => {
            if (scope.querySelector(selector)) {

              observer.disconnect();
              resolve(scope.querySelector(selector));
            }
          });
          observer.observe(scope, {childList: true, subtree: true});
        });
      };


      const app = await waitFor('contextual-tasks-app');

      if (!app.shadowRoot) {

        await customElements.whenDefined('contextual-tasks-app');

      }

      const webview = await waitFor('#threadFrame', app.shadowRoot);


      // Workaround: Reusing the existing webview for cross-origin navigation in
      // this test triggers a Viz error: "SubmitCompositorFrame failed ...
      // because Surface belongs to another client". This is likely due to a
      // mismatch in surface ownership or token reuse across frame sinks when
      // navigating across origins in the test environment. See
      // crbug.com/499241096. Creating a new webview ensures a clean state and a
      // new frame sink, avoiding the conflict.
      const oldWebview = webview;

      const newWebview = document.createElement('webview');
      newWebview.style.width = '100%';
      newWebview.style.height = '100%';
      const targetUrl = $1;
      newWebview.src = targetUrl;

      oldWebview.parentNode.replaceChild(newWebview, oldWebview);


      // Wait for load of the new webview
      await new Promise((resolve) => {
        const stop = () => {

            newWebview.removeEventListener('loadstop', stop);
            resolve();
        };
        newWebview.addEventListener('loadstop', stop);
      });

      // Execute fetch inside new webview and wait for completion.
      await new Promise((resolve) => {
        const onMessage = (e) => {
          if (e.message === 'fetch-complete') {
            newWebview.removeEventListener('consolemessage', onMessage);
            resolve();
          }
        };
        newWebview.addEventListener('consolemessage', onMessage);
        newWebview.executeScript({code: `
          fetch($2, {credentials: 'include'})
              .then(() => console.log('fetch-complete'),
                    () => console.log('fetch-complete'));
        `});
      });

    })();
  )",
      target_url.spec(), fetch_url.spec());

  EXPECT_TRUE(content::ExecJs(web_ui_contents, script));

  // Wait for the request to reach the server.

  run_loop.Run();

  // Verify the headers.
  EXPECT_TRUE(captured_auth_header_.empty());
  EXPECT_THAT(captured_cookie_header_,
              testing::HasSubstr("test_cookie=test_value"));

  // Verify that Set-Cookie on the /ListAccounts response did not write into the
  // main profile's cookie jar.
  EXPECT_THAT(content::GetCookies(browser()->GetProfile(), gaia_url),
              testing::Not(testing::HasSubstr("injected_cookie")));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUrlLoaderFactoryInterceptorBrowserTest,
                       ListAccountsNotInterceptedForUntrustedInitiator) {
  base::RunLoop run_loop;
  header_capture_quit_closure_ = run_loop.QuitClosure();

  // Set a cookie in the main profile for the Gaia host.
  GURL gaia_url =
      GURL("https://" + GaiaUrls::GetInstance()->gaia_origin().host());
  ASSERT_TRUE(
      content::SetCookie(browser()->GetProfile(), gaia_url,
                         "test_cookie=test_value; Secure; SameSite=None"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));

  content::WebContents* web_ui_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  GURL fetch_url =
      https_server_.GetURL(GaiaUrls::GetInstance()->gaia_origin().host(),
                           "/ListAccounts?untrusted=1");

  std::string script = content::JsReplace(
      R"(
    (async () => {
      const waitFor = (selector, scope = document) => {
        return new Promise(resolve => {
          if (scope.querySelector(selector)) {
            return resolve(scope.querySelector(selector));
          }
          const observer = new MutationObserver(() => {
            if (scope.querySelector(selector)) {
              observer.disconnect();
              resolve(scope.querySelector(selector));
            }
          });
          observer.observe(scope, {childList: true, subtree: true});
        });
      };

      const app = await waitFor('contextual-tasks-app');
      if (!app.shadowRoot) {
        await customElements.whenDefined('contextual-tasks-app');
      }
      const oldWebview = await waitFor('#threadFrame', app.shadowRoot);

      const newWebview = document.createElement('webview');
      newWebview.style.width = '100%';
      newWebview.style.height = '100%';
      const targetUrl = 'data:text/html,<html><body></body></html>';
      newWebview.src = targetUrl;
      oldWebview.parentNode.replaceChild(newWebview, oldWebview);

      await new Promise((resolve) => {
        const stop = () => {
          newWebview.removeEventListener('loadstop', stop);
          resolve();
        };
        newWebview.addEventListener('loadstop', stop);
      });

      newWebview.executeScript({code: `
        fetch($1, {credentials: 'include'});
      `});
    })();
  )",
      fetch_url.spec());

  EXPECT_TRUE(content::ExecJs(web_ui_contents, script));

  run_loop.Run();

  // Verify that main-profile cookies were NOT attached for an untrusted
  // initiator.
  EXPECT_TRUE(captured_auth_header_.empty());
  EXPECT_TRUE(captured_cookie_header_.empty());
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUrlLoaderFactoryInterceptorBrowserTest,
                       UntrustedCallerWithTrustedParamsRejected) {
  GURL gaia_url =
      GURL("https://" + GaiaUrls::GetInstance()->gaia_origin().host());
  ASSERT_TRUE(content::SetCookie(
      browser()->GetProfile(), gaia_url,
      "session_cookie=test_value; Secure; HttpOnly; SameSite=None"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIContextualTasksURL)));

  content::WebContents* web_ui_contents =
      TabListInterface::From(browser())->GetActiveTab()->GetContents();

  GURL target_url = https_server_.GetURL(kTestHost, "/blank.html");
  std::string script = content::JsReplace(
      R"(
    (async () => {
      const waitFor = (selector, scope = document) => {
        return new Promise(resolve => {
          if (scope.querySelector(selector)) {
            return resolve(scope.querySelector(selector));
          }
          const observer = new MutationObserver(() => {
            if (scope.querySelector(selector)) {
              observer.disconnect();
              resolve(scope.querySelector(selector));
            }
          });
          observer.observe(scope, {childList: true, subtree: true});
        });
      };

      const app = await waitFor('contextual-tasks-app');
      if (!app.shadowRoot) {
        await customElements.whenDefined('contextual-tasks-app');
      }
      const oldWebview = await waitFor('#threadFrame', app.shadowRoot);
      const newWebview = document.createElement('webview');
      newWebview.style.width = '100%';
      newWebview.style.height = '100%';
      newWebview.src = $1;
      oldWebview.parentNode.replaceChild(newWebview, oldWebview);

      await new Promise(resolve => {
        const stop = () => {
          newWebview.removeEventListener('loadstop', stop);
          resolve();
        };
        newWebview.addEventListener('loadstop', stop);
      });
    })();
  )",
      target_url.spec());
  ASSERT_TRUE(content::ExecJs(web_ui_contents, script));

  content::RenderFrameHost* guest_rfh = nullptr;
  web_ui_contents->ForEachRenderFrameHost([&](content::RenderFrameHost* rfh) {
    if (rfh->GetLastCommittedURL() == target_url) {
      guest_rfh = rfh;
    }
  });
  ASSERT_NE(guest_rfh, nullptr);

  GURL fetch_url = https_server_.GetURL(
      GaiaUrls::GetInstance()->gaia_origin().host(), "/ListAccounts");
  url::Origin gaia_origin = url::Origin::Create(fetch_url);

  // A request to /ListAccounts with `trusted_params` populated must be
  // rejected as a bad Mojo message.
  {
    mojo::Remote<network::mojom::URLLoaderFactory> factory_remote;
    guest_rfh->CreateNetworkServiceDefaultFactory(
        factory_remote.BindNewPipeAndPassReceiver());

    network::ResourceRequest request;
    request.url = fetch_url;
    request.method = "GET";
    request.mode = network::mojom::RequestMode::kCors;
    request.request_initiator = guest_rfh->GetLastCommittedOrigin();
    request.credentials_mode = network::mojom::CredentialsMode::kInclude;
    request.site_for_cookies = net::SiteForCookies::FromOrigin(gaia_origin);
    request.trusted_params.emplace();
    request.trusted_params->include_request_cookies_with_response = true;
    request.trusted_params->isolation_info = net::IsolationInfo::Create(
        net::IsolationInfo::RequestType::kOther, gaia_origin, gaia_origin,
        net::SiteForCookies::FromOrigin(gaia_origin));

    mojo::test::BadMessageObserver bad_message_observer;
    mojo::Remote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    factory_remote->CreateLoaderAndStart(
        loader.BindNewPipeAndPassReceiver(), /*request_id=*/1,
        network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "ContextualTasksProxyingURLLoaderFactory: Untrusted caller "
              "making trusted request");
    client.RunUntilComplete();
    EXPECT_EQ(client.completion_status().error_code, net::ERR_INVALID_ARGUMENT);
    EXPECT_FALSE(client.has_received_response());
  }

  // Spoofing `RequestMode::kNavigate` on a subresource URLLoaderFactory must
  // not bypass the `trusted_params` rejection check.
  {
    mojo::Remote<network::mojom::URLLoaderFactory> factory_remote;
    guest_rfh->CreateNetworkServiceDefaultFactory(
        factory_remote.BindNewPipeAndPassReceiver());

    network::ResourceRequest request;
    request.url = fetch_url;
    request.method = "GET";
    request.mode = network::mojom::RequestMode::kNavigate;
    request.request_initiator = guest_rfh->GetLastCommittedOrigin();
    request.credentials_mode = network::mojom::CredentialsMode::kInclude;
    request.trusted_params.emplace();
    request.trusted_params->include_request_cookies_with_response = true;

    mojo::test::BadMessageObserver bad_message_observer;
    mojo::Remote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    factory_remote->CreateLoaderAndStart(
        loader.BindNewPipeAndPassReceiver(), /*request_id=*/2,
        network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "ContextualTasksProxyingURLLoaderFactory: Untrusted caller "
              "making trusted request");
    client.RunUntilComplete();
    EXPECT_EQ(client.completion_status().error_code, net::ERR_INVALID_ARGUMENT);
    EXPECT_FALSE(client.has_received_response());
  }

  // A request to /ListAccounts with a mismatched `request_initiator` must also
  // be rejected as a bad Mojo message.
  {
    mojo::Remote<network::mojom::URLLoaderFactory> factory_remote;
    guest_rfh->CreateNetworkServiceDefaultFactory(
        factory_remote.BindNewPipeAndPassReceiver());

    network::ResourceRequest request;
    request.url = fetch_url;
    request.method = "GET";
    request.mode = network::mojom::RequestMode::kCors;
    request.request_initiator =
        url::Origin::Create(GURL("https://example.com"));
    request.credentials_mode = network::mojom::CredentialsMode::kInclude;

    mojo::test::BadMessageObserver bad_message_observer;
    mojo::Remote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    factory_remote->CreateLoaderAndStart(
        loader.BindNewPipeAndPassReceiver(), /*request_id=*/3,
        network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    EXPECT_THAT(bad_message_observer.WaitForBadMessage(),
                testing::HasSubstr("lock VS initiator mismatch"));
    client.RunUntilComplete();
    EXPECT_EQ(client.completion_status().error_code, net::ERR_INVALID_ARGUMENT);
    EXPECT_FALSE(client.has_received_response());
  }
}

}  // namespace contextual_tasks
