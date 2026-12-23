// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/service_worker/service_worker_fetch_dispatcher.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_registration.h"
#include "content/browser/service_worker/service_worker_test_utils.h"
#include "content/browser/service_worker/service_worker_version.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/service_worker_context_observer.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "content/shell/browser/shell.h"
#include "net/base/features.h"
#include "net/base/load_timing_internal_info.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/ssl/ssl_info.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/load_timing_internal_info.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/service_worker/service_worker_status_code.h"
#include "third_party/blink/public/common/service_worker/service_worker_type_converters.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

namespace {

struct FetchResult {
  blink::ServiceWorkerStatusCode status;
  ServiceWorkerFetchDispatcher::FetchEventResult result;
  network::mojom::FetchResponseSource response_source;
  uint16_t response_status_code;

  bool operator==(const FetchResult& other) const {
    return status == other.status && result == other.result &&
           response_source == other.response_source &&
           response_status_code == other.response_status_code;
  }
};

const FetchResult kNetworkCompleted = FetchResult{
    blink::ServiceWorkerStatusCode::kOk,
    ServiceWorkerFetchDispatcher::FetchEventResult::kGotResponse,
    network::mojom::FetchResponseSource::kNetwork,
    200,
};

const FetchResult kTimeout = FetchResult{
    blink::ServiceWorkerStatusCode::kErrorTimeout,
    ServiceWorkerFetchDispatcher::FetchEventResult::kShouldFallback,
    network::mojom::FetchResponseSource::kUnspecified,
    0,
};

}  // namespace

// An observer that waits for the service worker to be running.
class WorkerRunningStatusObserver : public ServiceWorkerContextObserver {
 public:
  explicit WorkerRunningStatusObserver(ServiceWorkerContext* context) {
    scoped_context_observation_.Observe(context);
  }

  WorkerRunningStatusObserver(const WorkerRunningStatusObserver&) = delete;
  WorkerRunningStatusObserver& operator=(const WorkerRunningStatusObserver&) =
      delete;

  ~WorkerRunningStatusObserver() override = default;

  int64_t version_id() { return version_id_; }

  void WaitUntilRunning() {
    if (version_id_ == blink::mojom::kInvalidServiceWorkerVersionId)
      run_loop_.Run();
  }

 private:
  base::RunLoop run_loop_;
  base::ScopedObservation<ServiceWorkerContext, ServiceWorkerContextObserver>
      scoped_context_observation_{this};
  int64_t version_id_ = blink::mojom::kInvalidServiceWorkerVersionId;
};

// An observer that waits until all inflight events complete.
class NoWorkObserver : public ServiceWorkerVersion::Observer {
 public:
  explicit NoWorkObserver(base::OnceClosure closure)
      : closure_(std::move(closure)) {}

  void OnNoWork(ServiceWorkerVersion* version) override {
    EXPECT_TRUE(version->HasNoWork());
    DCHECK(closure_);
    std::move(closure_).Run();
  }

 private:
  base::OnceClosure closure_;
};

class ServiceWorkerFetchDispatcherBrowserTest : public ContentBrowserTest {
 public:
  using self = ServiceWorkerFetchDispatcherBrowserTest;

  ~ServiceWorkerFetchDispatcherBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());

    StoragePartition* partition = shell()
                                      ->web_contents()
                                      ->GetBrowserContext()
                                      ->GetDefaultStoragePartition();
    wrapper_ = base::WrapRefCounted(static_cast<ServiceWorkerContextWrapper*>(
        partition->GetServiceWorkerContext()));
  }

  void TearDownOnMainThread() override { wrapper_.reset(); }

  std::unique_ptr<ServiceWorkerFetchDispatcher> CreateFetchDispatcher(
      base::OnceClosure done,
      const std::string& path,
      ServiceWorkerVersion* version,
      FetchResult* result) {
    GURL url = embedded_test_server()->GetURL(path);
    network::mojom::RequestDestination destination =
        network::mojom::RequestDestination::kDocument;
    ServiceWorkerFetchDispatcher::FetchCallback fetch_callback =
        CreateResponseReceiver(std::move(done), result);

    auto request = blink::mojom::FetchAPIRequest::New();
    request->url = url;
    request->method = "GET";
    request->is_main_resource_load = true;

    return std::make_unique<ServiceWorkerFetchDispatcher>(
        std::move(request), destination, std::string() /* client_id */,
        std::string() /* resulting_client_id */, version,
        base::DoNothing() /* prepare_result */, std::move(fetch_callback));
  }

  // Contrary to the style guide, the output parameter of this function comes
  // before input parameters so Bind can be used on it to create a FetchCallback
  // to pass to DispatchFetchEvent.
  void ReceiveFetchResult(
      base::OnceClosure quit,
      FetchResult* out_result,
      blink::ServiceWorkerStatusCode actual_status,
      ServiceWorkerFetchDispatcher::FetchEventResult actual_result,
      blink::mojom::FetchAPIResponsePtr actual_response,
      blink::mojom::ServiceWorkerStreamHandlePtr /* stream */,
      blink::mojom::ServiceWorkerFetchEventTimingPtr /* timing */,
      blink::mojom::ServiceWorkerFetchHandlerErrorsPtr /* errors */,
      scoped_refptr<ServiceWorkerVersion> worker) {
    out_result->status = actual_status;
    out_result->result = actual_result;
    out_result->response_source = actual_response->response_source;
    out_result->response_status_code = actual_response->status_code;
    if (!quit.is_null())
      std::move(quit).Run();
  }

  ServiceWorkerFetchDispatcher::FetchCallback CreateResponseReceiver(
      base::OnceClosure quit,
      FetchResult* result) {
    return base::BindOnce(&self::ReceiveFetchResult, base::Unretained(this),
                          std::move(quit), result);
  }

  // Starts the test server and navigates the renderer to an empty page. Call
  // this after adding all request handlers to the test server. Adding handlers
  // after the test server has started is not allowed.
  void StartServerAndNavigateToSetup() {
    embedded_test_server()->StartAcceptingConnections();

    // Navigate to the page to set up a renderer page (where we can embed
    // a worker).
    NavigateToURLBlockUntilNavigationsComplete(
        shell(), embedded_test_server()->GetURL("/service_worker/empty.html"),
        1);
  }

  ServiceWorkerVersion* CreateVersion() {
    WorkerRunningStatusObserver observer(wrapper());
    EXPECT_TRUE(NavigateToURL(
        shell(), embedded_test_server()->GetURL(
                     "/service_worker/create_service_worker.html")));
    EXPECT_EQ("DONE", EvalJs(shell(), "register('maybe_offline_support.js');"));
    observer.WaitUntilRunning();
    return wrapper()->GetLiveVersion(observer.version_id());
  }

  void WaitForNoWork(ServiceWorkerVersion* version) {
    // Set up a custom timeout for waiting for the service worker becomes an
    // idle state on the renderer and it has no work on the browser. The default
    // delay to become an idle is 30 seconds
    // (kServiceWorkerDefaultIdleDelayInSeconds).
    base::test::ScopedRunLoopTimeout specific_timeout(FROM_HERE,
                                                      base::Seconds(35));
    base::RunLoop run_loop;
    NoWorkObserver observer(run_loop.QuitClosure());
    version->AddObserver(&observer);
    run_loop.Run();
    version->RemoveObserver(&observer);
  }

  ServiceWorkerContextWrapper* wrapper() { return wrapper_.get(); }

 protected:
  base::SimpleTestTickClock tick_clock_;

  scoped_refptr<ServiceWorkerContextWrapper> wrapper_;
};

// Regression test for https://crbug.com/1145551.
// This is the normal case that the lifetime of a fetch event is longer than
// the response finishes. ServiceWorkerFetchDispatcher::HandleResponse() is
// called first.
IN_PROC_BROWSER_TEST_F(ServiceWorkerFetchDispatcherBrowserTest, FetchEvent) {
  StartServerAndNavigateToSetup();
  ServiceWorkerVersion* version = CreateVersion();

  FetchResult fetch_result;
  base::RunLoop fetch_run_loop;
  std::unique_ptr<ServiceWorkerFetchDispatcher> dispatcher =
      CreateFetchDispatcher(
          fetch_run_loop.QuitClosure(),
          "/service_worker/empty.html?sleep_then_fetch&sleep=0", version,
          &fetch_result);
  dispatcher->Run();
  fetch_run_loop.Run();

  EXPECT_FALSE(version->HasNoWork());
  EXPECT_EQ(kNetworkCompleted, fetch_result);

  // Shorten the worker idle delay so WaitForNoWork() finishes immediately
  // after `dispatcher.reset()` instead of waiting 30s for the default idle
  // timer (`kServiceWorkerDefaultIdleDelayInSeconds`).
  version->endpoint()->SetIdleDelay(base::Seconds(0));

  // Destruction of FetchDispatcher must not prevent FinishRequest() from being
  // called.
  dispatcher.reset();
  WaitForNoWork(version);

  EXPECT_TRUE(version->HasNoWork());
}

// Regression test for https://crbug.com/1145551.
// This is the timeout case that the lifetime of a fetch event is shorter than
// the response finishes. ServiceWorkerFetchDispatcher::OnFetchEventFinished is
// called first.
// TODO(crbug.com/372638068): Disabled due to flakiness.
IN_PROC_BROWSER_TEST_F(ServiceWorkerFetchDispatcherBrowserTest,
                       DISABLED_FetchEventTimeout) {
  StartServerAndNavigateToSetup();
  ServiceWorkerVersion* version = CreateVersion();
  version->SetTickClockForTesting(&tick_clock_);

  FetchResult fetch_result;
  base::RunLoop fetch_run_loop;
  std::unique_ptr<ServiceWorkerFetchDispatcher> dispatcher =
      CreateFetchDispatcher(
          fetch_run_loop.QuitClosure(),
          // The time out (500sec) longer than
          // `kTestTimeoutBeyondRequestTimeout` below to make the request not
          // served before the fetch event timeout.
          "/service_worker/empty.html?sleep_then_fetch&sleep=500000", version,
          &fetch_result);
  dispatcher->Run();

  constexpr base::TimeDelta kTestTimeoutBeyondRequestTimeout =
      // Value of kRequestTimeout in service_worker_version.cc and
      // `ServiceWorkerEventQueue::kEventTimeout`.
      base::Minutes(5) +
      // A little past that.
      base::Minutes(1);

  // Now advance time to make the fetch event to timeout.
  // This seems trigger the timeout in `ServiceWorkerVersion` (not in
  // `ServiceWorkerEventQueue` in the renderer process), but probably it's
  // sufficient to test the code in `ServiceWorkerFetchDispatcher` in the
  // browser process.
  tick_clock_.Advance(kTestTimeoutBeyondRequestTimeout);
  version->timeout_timer_.user_task().Run();

  fetch_run_loop.Run();

  EXPECT_FALSE(version->HasNoWork());
  EXPECT_EQ(kTimeout, fetch_result);

  // Destruction of FetchDispatcher must not prevent FinishRequest() from being
  // called.
  dispatcher.reset();
  WaitForNoWork(version);

  EXPECT_TRUE(version->HasNoWork());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerFetchDispatcherBrowserTest,
                       DelegatingURLLoaderClientRobustness) {
  network::ResourceRequest request;
  request.url = GURL("https://example.com");

  {
    network::TestURLLoaderClient test_client;
    auto delegating_client =
        ServiceWorkerFetchDispatcher::CreateDelegatingURLLoaderClientForTesting(
            test_client.CreateRemote(), request);

    auto head = network::mojom::URLResponseHead::New();
    head->load_timing_internal_info = net::LoadTimingInternalInfo();
    head->load_timing_internal_info->create_stream_delay =
        base::Milliseconds(10);
    head->ssl_info.emplace();
    head->request_cookies.emplace_back("cookie_name", "cookie_value");

    delegating_client->OnReceiveResponse(
        std::move(head), mojo::ScopedDataPipeConsumerHandle(), std::nullopt);
    test_client.RunUntilResponseReceived();

    ASSERT_TRUE(test_client.response_head());
    EXPECT_FALSE(
        test_client.response_head()->load_timing_internal_info.has_value());
    EXPECT_FALSE(test_client.response_head()->ssl_info.has_value());
    EXPECT_TRUE(test_client.response_head()->request_cookies.empty());
  }

  {
    network::TestURLLoaderClient test_client;
    auto delegating_client =
        ServiceWorkerFetchDispatcher::CreateDelegatingURLLoaderClientForTesting(
            test_client.CreateRemote(), request);

    auto head = network::mojom::URLResponseHead::New();
    head->load_timing_internal_info = net::LoadTimingInternalInfo();
    head->load_timing_internal_info->create_stream_delay =
        base::Milliseconds(15);
    head->ssl_info.emplace();
    head->request_cookies.emplace_back("cookie_name", "cookie_value");
    net::RedirectInfo redirect_info;

    delegating_client->OnReceiveRedirect(redirect_info, std::move(head));
    test_client.RunUntilRedirectReceived();

    ASSERT_TRUE(test_client.response_head());
    EXPECT_FALSE(
        test_client.response_head()->load_timing_internal_info.has_value());
    EXPECT_FALSE(test_client.response_head()->ssl_info.has_value());
    EXPECT_TRUE(test_client.response_head()->request_cookies.empty());
  }
}

class ServiceWorkerFetchDispatcherRedirectBrowserTest
    : public ContentBrowserTest {
 public:
  ServiceWorkerFetchDispatcherRedirectBrowserTest() {
    // Disable AutoPreload (enabled by default) so pass-through
    // `fetch(event.request)` issues a renderer-initiated request observed by
    // `URLLoaderInterceptor` rather than fusing to a browser race request.
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{kSanitizeServiceWorkerNavigationRedirectChain,
                              net::features::
                                  kCookieSameSiteConsidersRedirectChain},
        /*disabled_features=*/{features::kServiceWorkerAutoPreload});
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ContentBrowserTest::SetUpOnMainThread();

    state_ = base::MakeRefCounted<ObservedState>();

    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.ServeFilesFromSourceDirectory(GetTestDataFilePath());
    ASSERT_TRUE(https_server_.InitializeAndListen());

    const GURL hop2_url =
        https_server_.GetURL("a.test", "/hop2?code=sample_code");
    const GURL cross_site_landing = https_server_.GetURL(
        "b.test", "/service_worker/landing?case=cross_site");
    const GURL same_site_landing = https_server_.GetURL(
        "b.test", "/service_worker/landing?case=same_site");
    const GURL same_origin_landing = https_server_.GetURL(
        "b.test", "/service_worker/landing?case=same_origin");

    https_server_.RegisterRequestHandler(base::BindLambdaForTesting(
        [state = state_, hop2_location = hop2_url.spec(),
         cross_site_location = cross_site_landing.spec(),
         same_site_location = same_site_landing.spec(),
         same_origin_location = same_origin_landing.spec()](
            const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          auto make_redirect = [](const std::string& location) {
            auto response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            response->set_code(net::HTTP_FOUND);
            response->AddCustomHeader("Location", location);
            return response;
          };

          const GURL request_url = request.GetURL();
          if (request_url.path() == "/setup_cookies") {
            auto response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("text/html");
            response->AddCustomHeader(
                "Set-Cookie",
                "strict_cookie=1; SameSite=Strict; Secure; Path=/");
            response->AddCustomHeader(
                "Set-Cookie", "lax_cookie=1; SameSite=Lax; Secure; Path=/");
            response->set_content("<!doctype html><title>setup</title>");
            return response;
          }
          if (request_url.path() == "/hop1") {
            return make_redirect(hop2_location);
          }
          if (request_url.path() == "/hop2") {
            return make_redirect(cross_site_location);
          }
          if (request_url.path() == "/same_site_hop") {
            return make_redirect(same_site_location);
          }
          if (request_url.path() == "/same_origin_hop") {
            return make_redirect(same_origin_location);
          }
          if (request_url.path() == "/service_worker/landing") {
            auto sec_it = request.headers.find("Sec-Fetch-Site");
            std::string sec_fetch_site = sec_it != request.headers.end()
                                             ? sec_it->second
                                             : std::string();
            auto cookie_it = request.headers.find("Cookie");
            std::string cookie = cookie_it != request.headers.end()
                                     ? cookie_it->second
                                     : std::string();
            {
              base::AutoLock auto_lock(state->lock);
              state->last_sec_fetch_site = std::move(sec_fetch_site);
              state->last_cookie = std::move(cookie);
            }
            auto response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("text/html");
            response->set_content("<!doctype html><title>landing</title>");
            return response;
          }
          return nullptr;
        }));

    https_server_handle_ =
        https_server_.StartAcceptingConnectionsAndReturnHandle();
    ASSERT_TRUE(https_server_handle_);

    interceptor_ =
        std::make_unique<URLLoaderInterceptor>(base::BindLambdaForTesting(
            [state = state_](URLLoaderInterceptor::RequestParams* params) {
              if (params->url_request.originated_from_service_worker &&
                  params->url_request.url.path() == "/service_worker/landing") {
                base::AutoLock auto_lock(state->lock);
                state->captured_sw_request = true;
                state->captured_url = params->url_request.url;
                state->captured_redirect_chain =
                    params->url_request.navigation_redirect_chain;
              }
              return false;
            }));

    // Register a pass-through service worker controlling /service_worker/ on
    // b.test.
    ASSERT_TRUE(NavigateToURL(
        shell(), https_server_.GetURL(
                     "b.test", "/service_worker/create_service_worker.html")));
    ASSERT_EQ("DONE", EvalJs(shell(),
                             "register('fetch_event_respond_with_fetch.js');"));

    // Start on b.test with both SameSite=Strict and SameSite=Lax cookies set.
    ASSERT_TRUE(NavigateToURL(
        shell(), https_server_.GetURL("b.test", "/setup_cookies")));
  }

  void TearDownOnMainThread() override {
    interceptor_.reset();
    https_server_handle_ = {};
    ContentBrowserTest::TearDownOnMainThread();
  }

 protected:
  struct ObservedState : public base::RefCountedThreadSafe<ObservedState> {
    struct Snapshot {
      std::string last_sec_fetch_site;
      std::string last_cookie;
      GURL captured_url;
      std::vector<GURL> captured_redirect_chain;
      bool captured_sw_request = false;
    };

    Snapshot GetSnapshot() {
      base::AutoLock auto_lock(lock);
      Snapshot snapshot;
      snapshot.last_sec_fetch_site = last_sec_fetch_site;
      snapshot.last_cookie = last_cookie;
      snapshot.captured_url = captured_url;
      snapshot.captured_redirect_chain = captured_redirect_chain;
      snapshot.captured_sw_request = captured_sw_request;
      return snapshot;
    }

    base::Lock lock;
    std::string last_sec_fetch_site GUARDED_BY(lock);
    std::string last_cookie GUARDED_BY(lock);
    GURL captured_url GUARDED_BY(lock);
    std::vector<GURL> captured_redirect_chain GUARDED_BY(lock);
    bool captured_sw_request GUARDED_BY(lock) = false;

   private:
    friend class base::RefCountedThreadSafe<ObservedState>;
    ~ObservedState() = default;
  };

  net::EmbeddedTestServer& https_server() { return https_server_; }
  ObservedState::Snapshot GetObservedState() { return state_->GetSnapshot(); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_refptr<ObservedState> state_;
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
  net::test_server::EmbeddedTestServerHandle https_server_handle_;
  std::unique_ptr<URLLoaderInterceptor> interceptor_;
};

// Verifies end-to-end that a cross-site multi-hop navigation redirect
// (b.test -> a.test/hop1 -> a.test/hop2 -> b.test/service_worker/landing)
// exposes only hop origins to the service worker while preserving the full
// destination URL, `Sec-Fetch-Site: cross-site`, and SameSite=Strict -> Lax
// cookie downgrading on pass-through `fetch(event.request)`.
IN_PROC_BROWSER_TEST_F(ServiceWorkerFetchDispatcherRedirectBrowserTest,
                       CrossSiteRedirect) {
  const GURL start_url =
      https_server().GetURL("a.test", "/hop1?token=sample_token");
  const GURL landing_url = https_server().GetURL(
      "b.test", "/service_worker/landing?case=cross_site");

  ASSERT_TRUE(NavigateToURLFromRenderer(shell(), start_url, landing_url));

  const ObservedState::Snapshot snapshot = GetObservedState();
  ASSERT_TRUE(snapshot.captured_sw_request);
  EXPECT_EQ(landing_url, snapshot.captured_url);
  EXPECT_THAT(
      snapshot.captured_redirect_chain,
      testing::ElementsAre(https_server().GetOrigin("a.test").GetURL(),
                           https_server().GetOrigin("a.test").GetURL(),
                           https_server().GetOrigin("b.test").GetURL()));
  EXPECT_EQ("cross-site", snapshot.last_sec_fetch_site);
  EXPECT_THAT(snapshot.last_cookie, testing::HasSubstr("lax_cookie=1"));
  EXPECT_THAT(snapshot.last_cookie,
              testing::Not(testing::HasSubstr("strict_cookie=1")));
}

// Verifies end-to-end that a same-site cross-origin navigation redirect
// (b.test -> sub.b.test -> b.test/service_worker/landing) reduces redirect
// chain entries to origins while preserving `Sec-Fetch-Site: same-site` and
// both SameSite cookies on pass-through `fetch(event.request)`.
IN_PROC_BROWSER_TEST_F(ServiceWorkerFetchDispatcherRedirectBrowserTest,
                       SameSiteCrossOriginRedirect) {
  const GURL start_url =
      https_server().GetURL("sub.b.test", "/same_site_hop?step=1");
  const GURL landing_url =
      https_server().GetURL("b.test", "/service_worker/landing?case=same_site");

  ASSERT_TRUE(NavigateToURLFromRenderer(shell(), start_url, landing_url));

  const ObservedState::Snapshot snapshot = GetObservedState();
  ASSERT_TRUE(snapshot.captured_sw_request);
  EXPECT_EQ(landing_url, snapshot.captured_url);
  EXPECT_THAT(
      snapshot.captured_redirect_chain,
      testing::ElementsAre(https_server().GetOrigin("sub.b.test").GetURL(),
                           https_server().GetOrigin("b.test").GetURL()));
  EXPECT_EQ("same-site", snapshot.last_sec_fetch_site);
  EXPECT_THAT(snapshot.last_cookie,
              testing::AllOf(testing::HasSubstr("lax_cookie=1"),
                             testing::HasSubstr("strict_cookie=1")));
}

// Verifies end-to-end that a same-origin navigation redirect
// (b.test -> b.test/same_origin_hop -> b.test/service_worker/landing) reduces
// redirect chain entries to origins while preserving
// `Sec-Fetch-Site: same-origin` and both SameSite cookies on pass-through
// `fetch(event.request)`.
IN_PROC_BROWSER_TEST_F(ServiceWorkerFetchDispatcherRedirectBrowserTest,
                       SameOriginRedirect) {
  const GURL start_url =
      https_server().GetURL("b.test", "/same_origin_hop?step=2");
  const GURL landing_url = https_server().GetURL(
      "b.test", "/service_worker/landing?case=same_origin");

  ASSERT_TRUE(NavigateToURLFromRenderer(shell(), start_url, landing_url));

  const ObservedState::Snapshot snapshot = GetObservedState();
  ASSERT_TRUE(snapshot.captured_sw_request);
  EXPECT_EQ(landing_url, snapshot.captured_url);
  EXPECT_THAT(
      snapshot.captured_redirect_chain,
      testing::ElementsAre(https_server().GetOrigin("b.test").GetURL(),
                           https_server().GetOrigin("b.test").GetURL()));
  EXPECT_EQ("same-origin", snapshot.last_sec_fetch_site);
  EXPECT_THAT(snapshot.last_cookie,
              testing::AllOf(testing::HasSubstr("lax_cookie=1"),
                             testing::HasSubstr("strict_cookie=1")));
}

// Verifies that an opaque-origin hop (reduced to empty `GURL()`) round-trips
// through `ServiceWorkerFetchDispatcher` and Blink pass-through
// `fetch(event.request)`, passes `CorsURLLoaderFactory` validation, and
// preserves `Sec-Fetch-Site: cross-site` and SameSite=Strict -> Lax cookie
// downgrading.
IN_PROC_BROWSER_TEST_F(ServiceWorkerFetchDispatcherRedirectBrowserTest,
                       OpaqueOriginRedirect) {
  auto* wrapper = static_cast<ServiceWorkerContextWrapper*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetDefaultStoragePartition()
          ->GetServiceWorkerContext());
  const GURL landing_url =
      https_server().GetURL("b.test", "/service_worker/landing?case=opaque");
  base::test::TestFuture<blink::ServiceWorkerStatusCode,
                         scoped_refptr<ServiceWorkerRegistration>>
      reg_future;
  wrapper->FindReadyRegistrationForClientUrl(
      landing_url,
      blink::StorageKey::CreateFirstParty(https_server().GetOrigin("b.test")),
      reg_future.GetCallback());
  auto [reg_status, registration] = reg_future.Take();
  ASSERT_EQ(blink::ServiceWorkerStatusCode::kOk, reg_status);
  ASSERT_TRUE(registration);
  scoped_refptr<ServiceWorkerVersion> version = registration->active_version();
  ASSERT_TRUE(version);

  auto request = blink::mojom::FetchAPIRequest::New();
  request->url = landing_url;
  request->method = "GET";
  request->mode = network::mojom::RequestMode::kNavigate;
  request->credentials_mode = network::mojom::CredentialsMode::kInclude;
  request->redirect_mode = network::mojom::RedirectMode::kManual;
  request->destination = network::mojom::RequestDestination::kDocument;
  request->is_main_resource_load = true;
  request->request_initiator = https_server().GetOrigin("b.test");
  request->navigation_redirect_chain = {
      GURL("data:text/html,sample_data"),
      landing_url,
  };

  base::RunLoop fetch_loop;
  blink::ServiceWorkerStatusCode fetch_status =
      blink::ServiceWorkerStatusCode::kErrorFailed;
  ServiceWorkerFetchDispatcher::FetchEventResult fetch_result =
      ServiceWorkerFetchDispatcher::FetchEventResult::kShouldFallback;
  ServiceWorkerFetchDispatcher dispatcher(
      std::move(request), network::mojom::RequestDestination::kDocument,
      /*client_id=*/std::string(), /*resulting_client_id=*/std::string(),
      version, base::DoNothing(),
      base::BindLambdaForTesting(
          [&](blink::ServiceWorkerStatusCode status,
              ServiceWorkerFetchDispatcher::FetchEventResult result,
              blink::mojom::FetchAPIResponsePtr,
              blink::mojom::ServiceWorkerStreamHandlePtr,
              blink::mojom::ServiceWorkerFetchEventTimingPtr,
              blink::mojom::ServiceWorkerFetchHandlerErrorsPtr,
              scoped_refptr<ServiceWorkerVersion>) {
            fetch_status = status;
            fetch_result = result;
            fetch_loop.Quit();
          }));
  dispatcher.Run();
  fetch_loop.Run();

  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, fetch_status);
  EXPECT_EQ(ServiceWorkerFetchDispatcher::FetchEventResult::kGotResponse,
            fetch_result);

  const ObservedState::Snapshot snapshot = GetObservedState();
  ASSERT_TRUE(snapshot.captured_sw_request);
  EXPECT_EQ(landing_url, snapshot.captured_url);
  EXPECT_THAT(snapshot.captured_redirect_chain,
              testing::ElementsAre(
                  GURL(), https_server().GetOrigin("b.test").GetURL()));
  EXPECT_EQ("cross-site", snapshot.last_sec_fetch_site);
  EXPECT_THAT(snapshot.last_cookie, testing::HasSubstr("lax_cookie=1"));
  EXPECT_THAT(snapshot.last_cookie,
              testing::Not(testing::HasSubstr("strict_cookie=1")));
}

}  // namespace content
