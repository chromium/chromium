// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_url_loader_factory_interceptor.h"

#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/thread_annotations.h"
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
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_mock_cert_verifier.h"
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "google_apis/gaia/gaia_urls.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/isolation_info.h"
#include "net/base/net_errors.h"
#include "net/base/request_priority.h"
#include "net/base/url_util.h"
#include "net/cookies/site_for_cookies.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/url_loader_factory_builder.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace contextual_tasks {

namespace {

const char kTestEmail[] = "test@example.com";
constexpr char kTestApexHost[] = "google.com";
const char kTestHost[] = "www.google.com";
const char kTestSubHost[] = "sub.google.com";
constexpr char kTestGooglersHost[] = "test.googlers.com";
const char kDenylistHost[] = "lh3.google.com";
constexpr char kExternalHost[] = "a.test";

// Terminal fake URLLoaderFactory + URLLoader for deterministically verifying
// ContextualTasksURLLoader's FollowRedirect validation and header stripping.
class RecordingURLLoaderFactory final : public network::mojom::URLLoaderFactory,
                                        public network::mojom::URLLoader {
 public:
  mojo::PendingRemote<network::mojom::URLLoaderFactory>
  BindNewPipeAndPassRemote() {
    mojo::PendingRemote<network::mojom::URLLoaderFactory> remote;
    receivers_.Add(this, remote.InitWithNewPipeAndPassReceiver());
    return remote;
  }

  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override {
    last_request_ = request;
    follow_redirect_called_ = false;
    last_removed_headers_.clear();
    loader_receiver_.reset();
    loader_receiver_.Bind(std::move(loader));
    client_remote_.reset();
    client_remote_.Bind(std::move(client));
    if (on_event_) {
      std::move(on_event_).Run();
    }
  }

  void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver)
      override {
    receivers_.Add(this, std::move(receiver));
  }

  void FollowRedirect(
      network::HttpRequestHeadersUpdateParams headers_update_params,
      const std::optional<GURL>& new_url) override {
    follow_redirect_called_ = true;
    last_removed_headers_ = std::move(headers_update_params.removed_headers);
    if (on_event_) {
      std::move(on_event_).Run();
    }
  }

  void SetPriority(net::RequestPriority priority,
                   int32_t intra_priority_value) override {}

  void EmitRedirect(const GURL& new_url) {
    follow_redirect_called_ = false;
    last_removed_headers_.clear();
    net::RedirectInfo redirect_info;
    redirect_info.status_code = net::HTTP_FOUND;
    redirect_info.new_method = "GET";
    redirect_info.new_url = new_url;
    client_remote_->OnReceiveRedirect(redirect_info,
                                      network::mojom::URLResponseHead::New());
  }

  void EmitResponse() {
    mojo::ScopedDataPipeProducerHandle producer;
    mojo::ScopedDataPipeConsumerHandle consumer;
    ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer, consumer),
              MOJO_RESULT_OK);
    client_remote_->OnReceiveResponse(network::mojom::URLResponseHead::New(),
                                      std::move(consumer), std::nullopt);
  }

  void FlushLoaderForTesting() {
    if (loader_receiver_.is_bound()) {
      loader_receiver_.FlushForTesting();
    }
  }

  void set_on_event(base::OnceClosure closure) {
    on_event_ = std::move(closure);
  }

  const network::ResourceRequest& last_request() const { return last_request_; }
  bool follow_redirect_called() const { return follow_redirect_called_; }
  const std::vector<std::string>& last_removed_headers() const {
    return last_removed_headers_;
  }

 private:
  mojo::ReceiverSet<network::mojom::URLLoaderFactory> receivers_;
  mojo::Receiver<network::mojom::URLLoader> loader_receiver_{this};
  mojo::Remote<network::mojom::URLLoaderClient> client_remote_;
  network::ResourceRequest last_request_;
  bool follow_redirect_called_ = false;
  std::vector<std::string> last_removed_headers_;
  base::OnceClosure on_event_;
};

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

// Tests OAuth Authorization header injection and redirect stripping in
// `ContextualTasksProxyingURLLoaderFactory`.
//
// Threading: `EmbeddedTestServer` request handlers (including
// `HandleRedirectTestRequest`) run on the test server's IO thread, while all
// other fixture methods run on the browser UI/main thread. Access to
// `redirect_requests_` is synchronized across those threads via
// `redirect_requests_lock_`.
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
        &ContextualTasksUrlLoaderFactoryInterceptorBrowserTest::
            HandleRedirectTestRequest,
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
    host_resolver()->AddRule(kTestApexHost, "127.0.0.1");
    host_resolver()->AddRule(kTestHost, "127.0.0.1");
    host_resolver()->AddRule(kTestSubHost, "127.0.0.1");
    host_resolver()->AddRule(kTestGooglersHost, "127.0.0.1");
    host_resolver()->AddRule(kDenylistHost, "127.0.0.1");
    host_resolver()->AddRule(kExternalHost, "127.0.0.1");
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

  struct CapturedRedirectRequest {
    std::string host;
    std::string relative_url;
    std::string auth_header;
  };

  std::unique_ptr<net::test_server::HttpResponse> HandleRedirectTestRequest(
      const net::test_server::HttpRequest& request) {
    const bool is_source =
        request.relative_url.find("/redirect-source") != std::string::npos;
    const bool is_target =
        request.relative_url.find("/redirect-target") != std::string::npos;
    if (!is_source && !is_target) {
      return nullptr;
    }

    std::string host;
    if (auto it = request.headers.find("Host"); it != request.headers.end()) {
      host = it->second.substr(0, it->second.find(':'));
    }
    std::string auth_header;
    if (auto it = request.headers.find("Authorization");
        it != request.headers.end()) {
      auth_header = it->second;
    }
    {
      base::AutoLock lock(redirect_requests_lock_);
      redirect_requests_.push_back(
          CapturedRedirectRequest{host, request.relative_url, auth_header});
    }

    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->AddCustomHeader("Cache-Control", "no-store");
    if (is_source) {
      std::string redirect_to;
      std::string preset;
      if (net::GetValueForKeyInQuery(request.GetURL(), "preset", &preset) &&
          preset == "ogb") {
        redirect_to =
            https_server_.GetURL(kTestHost, "/onegoogle/redirect-target")
                .spec();
      } else {
        EXPECT_TRUE(
            net::GetValueForKeyInQuery(request.GetURL(), "to", &redirect_to));
      }
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader("Location", redirect_to);
      return response;
    }

    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    response->set_content("<!doctype html>ok");
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(&ContextualTasksUrlLoaderFactoryInterceptorBrowserTest::
                           OnRedirectTargetReached,
                       base::Unretained(this)));
    return response;
  }

  void OnRedirectTargetReached() {
    if (redirect_target_quit_closure_) {
      std::move(redirect_target_quit_closure_).Run();
    }
  }

  void ClearCapturedRedirectRequests() {
    base::AutoLock lock(redirect_requests_lock_);
    redirect_requests_.clear();
  }

  std::vector<CapturedRedirectRequest> GetCapturedRedirectRequests() {
    base::AutoLock lock(redirect_requests_lock_);
    return redirect_requests_;
  }

  GURL BuildRedirectSourceUrl(const std::string& host, const GURL& target) {
    return net::AppendQueryParameter(
        https_server_.GetURL(host, "/redirect-source"), "to", target.spec());
  }

  std::vector<CapturedRedirectRequest> RunSubframeRedirect(
      content::RenderFrameHost* guest_rfh,
      const GURL& redirect_url) {
    ClearCapturedRedirectRequests();
    base::RunLoop run_loop;
    redirect_target_quit_closure_ = run_loop.QuitClosure();

    if (!content::ExecJs(
            guest_rfh,
            content::JsReplace(
                "const f = document.createElement('iframe'); f.src = $1; "
                "document.body.appendChild(f);",
                redirect_url.spec()))) {
      ADD_FAILURE() << "Failed to inject redirect iframe for " << redirect_url;
      redirect_target_quit_closure_.Reset();
      return {};
    }
    run_loop.Run();
    return GetCapturedRedirectRequests();
  }

  content::RenderFrameHost* NavigateFreshGuestWebviewTo(
      const GURL& target_url) {
    EXPECT_TRUE(ui_test_utils::NavigateToURL(
        browser(), GURL(chrome::kChromeUIContextualTasksURL)));

    content::WebContents* web_ui_contents =
        TabListInterface::From(browser())->GetActiveTab()->GetContents();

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
    EXPECT_TRUE(content::ExecJs(web_ui_contents, script));

    content::RenderFrameHost* guest_rfh = nullptr;
    web_ui_contents->ForEachRenderFrameHost([&](content::RenderFrameHost* rfh) {
      if (rfh->GetLastCommittedURL() == target_url) {
        guest_rfh = rfh;
      }
    });
    return guest_rfh;
  }

  void StartDirectSubresourceRequest(
      network::SharedURLLoaderFactory* direct_factory,
      RecordingURLLoaderFactory& recording_factory,
      content::RenderFrameHost* guest_rfh,
      int32_t request_id,
      mojo::Remote<network::mojom::URLLoader>& loader,
      network::TestURLLoaderClient& client,
      std::optional<std::string> caller_auth = std::nullopt) {
    base::RunLoop start_loop;
    recording_factory.set_on_event(start_loop.QuitClosure());

    network::ResourceRequest request;
    request.url = https_server_.GetURL(kTestHost, "/initial");
    request.method = "GET";
    request.mode = network::mojom::RequestMode::kNoCors;
    request.request_initiator = guest_rfh->GetLastCommittedOrigin();
    if (caller_auth) {
      request.headers.SetHeader("Authorization", *caller_auth);
    }

    direct_factory->CreateLoaderAndStart(
        loader.BindNewPipeAndPassReceiver(), request_id,
        network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
    start_loop.Run();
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
  base::OnceClosure redirect_target_quit_closure_;
  base::Lock redirect_requests_lock_;
  std::vector<CapturedRedirectRequest> redirect_requests_
      GUARDED_BY(redirect_requests_lock_);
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

  content::RenderFrameHost* guest_rfh = NavigateFreshGuestWebviewTo(
      https_server_.GetURL(kTestHost, "/blank.html"));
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

IN_PROC_BROWSER_TEST_F(ContextualTasksUrlLoaderFactoryInterceptorBrowserTest,
                       NavigationAndFetchRedirectsEnforceAuthEligibility) {
  // Top-level guest <webview> navigation redirecting to an external origin must
  // strip the injected Authorization header (regression test for b/593564419).
  {
    ClearCapturedRedirectRequests();
    GURL external_target =
        https_server_.GetURL(kExternalHost, "/redirect-target");
    NavigateFreshGuestWebviewTo(
        BuildRedirectSourceUrl(kTestHost, external_target));

    std::vector<CapturedRedirectRequest> captured =
        GetCapturedRedirectRequests();
    ASSERT_EQ(captured.size(), 2u);
    EXPECT_EQ(captured[0].host, kTestHost);
    EXPECT_THAT(captured[0].auth_header,
                testing::StartsWith("Bearer access_token"));
    EXPECT_EQ(captured[1].host, kExternalHost);
    EXPECT_TRUE(captured[1].auth_header.empty());
  }

  // Top-level guest <webview> HTTPS -> HTTP downgrade redirect must strip Auth.
  {
    net::EmbeddedTestServer http_server(net::EmbeddedTestServer::TYPE_HTTP);
    http_server.RegisterRequestHandler(base::BindRepeating(
        &ContextualTasksUrlLoaderFactoryInterceptorBrowserTest::
            HandleRedirectTestRequest,
        base::Unretained(this)));
    ASSERT_TRUE(http_server.Start());

    ClearCapturedRedirectRequests();
    GURL http_target = http_server.GetURL(kTestHost, "/redirect-target");
    NavigateFreshGuestWebviewTo(BuildRedirectSourceUrl(kTestHost, http_target));

    std::vector<CapturedRedirectRequest> captured =
        GetCapturedRedirectRequests();
    ASSERT_EQ(captured.size(), 2u);
    EXPECT_THAT(captured[0].auth_header,
                testing::StartsWith("Bearer access_token"));
    EXPECT_EQ(captured[1].host, kTestHost);
    EXPECT_TRUE(captured[1].auth_header.empty());
  }

  content::RenderFrameHost* guest_rfh = NavigateFreshGuestWebviewTo(
      https_server_.GetURL(kTestHost, "/blank.html"));
  ASSERT_NE(guest_rfh, nullptr);

  // Subframe navigation redirects: verify stripping for external, denylist, and
  // /onegoogle destinations, and preservation for allowlisted HTTPS hosts.
  struct RedirectCase {
    const char* name;
    GURL start_url;
    const char* expected_dest_host;
    bool expect_auth_preserved;
  };
  const RedirectCase cases[] = {
      {"external",
       BuildRedirectSourceUrl(
           kTestHost, https_server_.GetURL(kExternalHost, "/redirect-target")),
       kExternalHost, false},
      {"denylist",
       BuildRedirectSourceUrl(
           kTestHost, https_server_.GetURL(kDenylistHost, "/redirect-target")),
       kDenylistHost, false},
      {"onegoogle",
       https_server_.GetURL(kTestHost, "/redirect-source?preset=ogb"),
       kTestHost, false},
      {"apex_to_www",
       BuildRedirectSourceUrl(
           kTestApexHost, https_server_.GetURL(kTestHost, "/redirect-target")),
       kTestHost, true},
      {"allowlisted_googlers",
       BuildRedirectSourceUrl(
           kTestHost,
           https_server_.GetURL(kTestGooglersHost, "/redirect-target")),
       kTestGooglersHost, true},
  };
  for (const RedirectCase& tc : cases) {
    SCOPED_TRACE(tc.name);
    std::vector<CapturedRedirectRequest> captured =
        RunSubframeRedirect(guest_rfh, tc.start_url);
    ASSERT_EQ(captured.size(), 2u);
    EXPECT_THAT(captured[0].auth_header,
                testing::StartsWith("Bearer access_token"));
    EXPECT_EQ(captured[1].host, tc.expected_dest_host);
    if (tc.expect_auth_preserved) {
      EXPECT_THAT(captured[1].auth_header,
                  testing::StartsWith("Bearer access_token"));
    } else {
      EXPECT_TRUE(captured[1].auth_header.empty());
    }
  }

  // Multi-hop bounce: google.com -> www.google.com (preserved) -> a.test
  // (stripped) -> www.google.com (remains stripped).
  {
    GURL final_google = https_server_.GetURL(kTestHost, "/redirect-target");
    GURL external_hop = BuildRedirectSourceUrl(kExternalHost, final_google);
    GURL www_hop = BuildRedirectSourceUrl(kTestHost, external_hop);
    std::vector<CapturedRedirectRequest> captured = RunSubframeRedirect(
        guest_rfh, BuildRedirectSourceUrl(kTestApexHost, www_hop));

    ASSERT_EQ(captured.size(), 4u);
    EXPECT_THAT(captured[0].auth_header,
                testing::StartsWith("Bearer access_token"));
    EXPECT_THAT(captured[1].auth_header,
                testing::StartsWith("Bearer access_token"));
    EXPECT_EQ(captured[2].host, kExternalHost);
    EXPECT_TRUE(captured[2].auth_header.empty());
    EXPECT_EQ(captured[3].host, kTestHost);
    EXPECT_TRUE(captured[3].auth_header.empty());
  }
  // Same-origin fetch() redirecting to /onegoogle/ strips Authorization, while
  // redirecting to an eligible URL preserves it.
  auto run_fetch =
      [&](const GURL& url) -> std::vector<CapturedRedirectRequest> {
    ClearCapturedRedirectRequests();
    base::RunLoop run_loop;
    redirect_target_quit_closure_ = run_loop.QuitClosure();
    if (!content::ExecJs(
            guest_rfh,
            content::JsReplace("fetch($1).then(r => r.text());", url.spec()))) {
      ADD_FAILURE() << "fetch() failed for " << url;
      redirect_target_quit_closure_.Reset();
      return {};
    }
    run_loop.Run();
    return GetCapturedRedirectRequests();
  };
  {
    std::vector<CapturedRedirectRequest> captured = run_fetch(
        https_server_.GetURL(kTestHost, "/redirect-source?preset=ogb"));
    ASSERT_EQ(captured.size(), 2u);
    EXPECT_THAT(captured[0].auth_header,
                testing::StartsWith("Bearer access_token"));
    EXPECT_EQ(captured[1].relative_url, "/onegoogle/redirect-target");
    EXPECT_TRUE(captured[1].auth_header.empty());
  }
  {
    std::vector<CapturedRedirectRequest> captured =
        run_fetch(BuildRedirectSourceUrl(
            kTestHost, https_server_.GetURL(kTestHost, "/redirect-target")));
    ASSERT_EQ(captured.size(), 2u);
    EXPECT_THAT(captured[0].auth_header,
                testing::StartsWith("Bearer access_token"));
    EXPECT_THAT(captured[1].auth_header,
                testing::StartsWith("Bearer access_token"));
  }
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUrlLoaderFactoryInterceptorBrowserTest,
                       SubresourceFollowRedirectStripsAndPreservesAuth) {
  content::RenderFrameHost* guest_rfh = NavigateFreshGuestWebviewTo(
      https_server_.GetURL(kTestHost, "/blank.html"));
  ASSERT_NE(guest_rfh, nullptr);

  RecordingURLLoaderFactory recording_factory;
  network::URLLoaderFactoryBuilder factory_builder;
  MaybeInterceptURLLoaderFactory(
      guest_rfh,
      content::ContentBrowserClient::URLLoaderFactoryType::kDocumentSubResource,
      factory_builder);
  scoped_refptr<network::SharedURLLoaderFactory> direct_factory =
      std::move(factory_builder)
          .Finish(recording_factory.BindNewPipeAndPassRemote());

  auto emit_and_follow =
      [&](mojo::Remote<network::mojom::URLLoader>& loader,
          network::TestURLLoaderClient& client, const GURL& redirect_url,
          network::HttpRequestHeadersUpdateParams params =
              network::HttpRequestHeadersUpdateParams(),
          const std::optional<GURL>& new_url = std::nullopt) {
        client.ClearHasReceivedRedirect();
        recording_factory.EmitRedirect(redirect_url);
        client.RunUntilRedirectReceived();
        ASSERT_TRUE(client.has_received_redirect());

        base::RunLoop follow_loop;
        recording_factory.set_on_event(follow_loop.QuitClosure());
        loader->FollowRedirect(std::move(params), new_url);
        follow_loop.Run();
      };

  // Cross-origin subresource redirect to another allowlisted subdomain strips
  // injected Authorization.
  {
    mojo::Remote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    StartDirectSubresourceRequest(direct_factory.get(), recording_factory,
                                  guest_rfh, /*request_id=*/10, loader, client);
    EXPECT_THAT(
        recording_factory.last_request().headers.GetHeader("Authorization"),
        testing::Optional(testing::StartsWith("Bearer access_token")));

    emit_and_follow(loader, client,
                    https_server_.GetURL(kTestSubHost, "/redirect-target"));
    EXPECT_THAT(recording_factory.last_removed_headers(),
                testing::Contains("Authorization"));
  }

  // Same-origin redirect with `new_url` rewritten to /onegoogle/ strips Auth.
  {
    mojo::Remote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    StartDirectSubresourceRequest(direct_factory.get(), recording_factory,
                                  guest_rfh, /*request_id=*/11, loader, client);

    emit_and_follow(
        loader, client, https_server_.GetURL(kTestHost, "/redirect-target"),
        network::HttpRequestHeadersUpdateParams(),
        https_server_.GetURL(kTestHost, "/onegoogle/redirect-target"));
    EXPECT_THAT(recording_factory.last_removed_headers(),
                testing::Contains("Authorization"));
  }

  // Caller-supplied Authorization is not wrapped or stripped on ineligible
  // redirect.
  {
    mojo::Remote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    StartDirectSubresourceRequest(direct_factory.get(), recording_factory,
                                  guest_rfh, /*request_id=*/12, loader, client,
                                  "Custom foo");
    EXPECT_EQ(
        recording_factory.last_request().headers.GetHeader("Authorization"),
        "Custom foo");

    emit_and_follow(
        loader, client,
        https_server_.GetURL(kTestHost, "/onegoogle/redirect-target"));
    EXPECT_THAT(recording_factory.last_removed_headers(),
                testing::Not(testing::Contains("Authorization")));
  }

  // Caller-overridden Authorization via `modified_headers` on hop 1 is not
  // stripped on a subsequent ineligible redirect.
  {
    mojo::Remote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    StartDirectSubresourceRequest(direct_factory.get(), recording_factory,
                                  guest_rfh, /*request_id=*/13, loader, client);

    network::HttpRequestHeadersUpdateParams hop1_params;
    hop1_params.modified_headers.SetHeader("Authorization", "Custom override");
    emit_and_follow(loader, client, https_server_.GetURL(kTestHost, "/hop1"),
                    std::move(hop1_params));
    EXPECT_THAT(recording_factory.last_removed_headers(),
                testing::Not(testing::Contains("Authorization")));

    emit_and_follow(
        loader, client,
        https_server_.GetURL(kTestHost, "/onegoogle/redirect-target"));
    EXPECT_THAT(recording_factory.last_removed_headers(),
                testing::Not(testing::Contains("Authorization")));
  }

  // Case-insensitive caller removal ("authorization") clears tracking so a
  // subsequent ineligible redirect does not re-add "Authorization".
  {
    mojo::Remote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    StartDirectSubresourceRequest(direct_factory.get(), recording_factory,
                                  guest_rfh, /*request_id=*/14, loader, client);

    network::HttpRequestHeadersUpdateParams hop1_params;
    hop1_params.removed_headers.push_back("authorization");
    emit_and_follow(loader, client, https_server_.GetURL(kTestHost, "/hop1"),
                    std::move(hop1_params));
    EXPECT_THAT(recording_factory.last_removed_headers(),
                testing::ElementsAre("authorization"));

    emit_and_follow(
        loader, client,
        https_server_.GetURL(kTestHost, "/onegoogle/redirect-target"));
    EXPECT_THAT(recording_factory.last_removed_headers(),
                testing::Not(testing::Contains("Authorization")));
  }
}

IN_PROC_BROWSER_TEST_F(ContextualTasksUrlLoaderFactoryInterceptorBrowserTest,
                       SubresourceFollowRedirectRejectsInvalidIpc) {
  content::RenderFrameHost* guest_rfh = NavigateFreshGuestWebviewTo(
      https_server_.GetURL(kTestHost, "/blank.html"));
  ASSERT_NE(guest_rfh, nullptr);

  RecordingURLLoaderFactory recording_factory;
  network::URLLoaderFactoryBuilder factory_builder;
  MaybeInterceptURLLoaderFactory(
      guest_rfh,
      content::ContentBrowserClient::URLLoaderFactoryType::kDocumentSubResource,
      factory_builder);
  scoped_refptr<network::SharedURLLoaderFactory> direct_factory =
      std::move(factory_builder)
          .Finish(recording_factory.BindNewPipeAndPassRemote());

  int32_t next_request_id = 20;
  auto expect_bad_follow_redirect = [&](const std::optional<GURL>& emit_url,
                                        const std::optional<GURL>& new_url,
                                        const std::string&
                                            expected_bad_message) {
    mojo::Remote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    StartDirectSubresourceRequest(direct_factory.get(), recording_factory,
                                  guest_rfh, next_request_id++, loader, client);
    if (emit_url) {
      recording_factory.EmitRedirect(*emit_url);
      client.RunUntilRedirectReceived();
      ASSERT_TRUE(client.has_received_redirect());
    }

    mojo::test::BadMessageObserver bad_message_observer;
    loader->FollowRedirect(network::HttpRequestHeadersUpdateParams(), new_url);
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(), expected_bad_message);
    client.RunUntilComplete();
    recording_factory.FlushLoaderForTesting();
    EXPECT_EQ(client.completion_status().error_code, net::ERR_INVALID_ARGUMENT);
    EXPECT_FALSE(recording_factory.follow_redirect_called());
  };

  GURL allowed_dest = https_server_.GetURL(kTestHost, "/redirect-target");
  GURL::Replacements add_creds;
  add_creds.SetUsernameStr("user");

  expect_bad_follow_redirect(
      std::nullopt, std::nullopt,
      "ContextualTasksURLLoader: Unexpected FollowRedirect");
  expect_bad_follow_redirect(
      allowed_dest, https_server_.GetURL(kExternalHost, "/redirect-target"),
      "ContextualTasksURLLoader: Unexpected new_url in FollowRedirect");
  expect_bad_follow_redirect(
      allowed_dest, allowed_dest.ReplaceComponents(add_creds),
      "ContextualTasksURLLoader: new_url with credentials in FollowRedirect");

  // FollowRedirect after OnReceiveResponse clears deferred_redirect_url_ and
  // reports a bad message.
  {
    mojo::Remote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    StartDirectSubresourceRequest(direct_factory.get(), recording_factory,
                                  guest_rfh, next_request_id++, loader, client);
    recording_factory.EmitRedirect(allowed_dest);
    client.RunUntilRedirectReceived();
    ASSERT_TRUE(client.has_received_redirect());
    recording_factory.EmitResponse();
    client.RunUntilResponseReceived();
    ASSERT_TRUE(client.has_received_response());

    mojo::test::BadMessageObserver bad_message_observer;
    loader->FollowRedirect(network::HttpRequestHeadersUpdateParams(),
                           std::nullopt);
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
              "ContextualTasksURLLoader: Unexpected FollowRedirect");
    client.RunUntilComplete();
    recording_factory.FlushLoaderForTesting();
    EXPECT_EQ(client.completion_status().error_code, net::ERR_INVALID_ARGUMENT);
    EXPECT_FALSE(recording_factory.follow_redirect_called());
  }

  // On a navigation factory (`is_navigation_ == true`), RejectFollowRedirect
  // completes with ERR_INVALID_ARGUMENT without calling ReportBadMessage.
  {
    RecordingURLLoaderFactory nav_recording_factory;
    network::URLLoaderFactoryBuilder nav_builder;
    MaybeInterceptURLLoaderFactory(
        guest_rfh,
        content::ContentBrowserClient::URLLoaderFactoryType::kNavigation,
        nav_builder);
    scoped_refptr<network::SharedURLLoaderFactory> nav_factory =
        std::move(nav_builder)
            .Finish(nav_recording_factory.BindNewPipeAndPassRemote());

    mojo::Remote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    StartDirectSubresourceRequest(nav_factory.get(), nav_recording_factory,
                                  guest_rfh, next_request_id++, loader, client);

    mojo::test::BadMessageObserver bad_message_observer;
    loader->FollowRedirect(network::HttpRequestHeadersUpdateParams(),
                           std::nullopt);
    client.RunUntilComplete();
    nav_recording_factory.FlushLoaderForTesting();
    EXPECT_EQ(client.completion_status().error_code, net::ERR_INVALID_ARGUMENT);
    EXPECT_FALSE(nav_recording_factory.follow_redirect_called());
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }
}

}  // namespace contextual_tasks
