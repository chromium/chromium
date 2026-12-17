// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <atomic>
#include <string>
#include <vector>

#include "base/byte_size.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/system/sys_info.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "content/browser/bad_message.h"
#include "content/browser/permissions/permission_controller_impl.h"
#include "content/browser/process_lock.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_process_host_impl.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/site_info.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/browser/worker_host/shared_worker_connector_impl.h"
#include "content/browser/worker_host/shared_worker_host.h"
#include "content/browser/worker_host/shared_worker_service_impl.h"
#include "content/browser/worker_host/worker_util.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/client_certificate_delegate.h"
#include "content/public/browser/dedicated_worker_service.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/prerender_host_id.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_process_host_factory.h"
#include "content/public/browser/shared_worker_service.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/site_isolation_mode.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/spare_render_process_host_manager.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_paths.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_utils.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "content/public/test/url_loader_monitor.h"
#include "content/shell/browser/shell.h"
#include "content/shell/browser/shell_content_browser_client.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/features.h"
#include "net/base/filename_util.h"
#include "net/base/net_errors.h"
#include "net/base/schemeful_site.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_access_result.h"
#include "net/cookies/cookie_partition_key.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/http/http_util.h"
#include "net/ssl/client_cert_identity.h"
#include "net/ssl/ssl_server_config.h"
#include "net/storage_access_api/status.h"
#include "net/test/embedded_test_server/connection_tracker.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/test/embedded_test_server/install_default_websocket_handlers.h"
#include "net/test/test_data_directory.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/constants.h"
#include "services/network/public/cpp/cors/cors_error_status.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_features_bitset.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/connection_change_observer_client.mojom.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/cors.mojom-shared.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/parsed_headers.mojom.h"
#include "services/network/public/mojom/referrer_policy.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/url_loader_factory_bundle.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/blink/public/common/messaging/message_port_descriptor.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/common/runtime_feature_state/runtime_feature_state_context.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/blob/blob_url_store.mojom.h"
#include "third_party/blink/public/mojom/frame/back_forward_cache_controller.mojom.h"
#include "third_party/blink/public/mojom/frame/policy_container.mojom.h"
#include "third_party/blink/public/mojom/frame/reporting_observer.mojom.h"
#include "third_party/blink/public/mojom/loader/fetch_client_settings_object.mojom.h"
#include "third_party/blink/public/mojom/security_context/insecure_request_policy.mojom.h"
#include "third_party/blink/public/mojom/service_worker/controller_service_worker.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_container.mojom.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host.mojom.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host_factory.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_client.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_connector.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_creation_context_type.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_exception_details.mojom.h"
#include "third_party/blink/public/mojom/worker/shared_worker_info.mojom.h"
#include "third_party/blink/public/mojom/worker/subresource_loader_updater.mojom.h"
#include "third_party/blink/public/mojom/worker/worker_main_script_load_params.mojom.h"
#include "third_party/blink/public/mojom/worker/worker_options.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace content {

namespace {

const char kSameSiteLaxCookie[] =
    "same-site-lax-cookie=same-site-lax-cookie-value";
const char kSameSiteStrictCookie[] =
    "same-site-strict-cookie=same-site-strict-cookie-value";
const char kSameSiteNoneCookie[] =
    "same-site-none-cookie=same-site-none-cookie-value";
const char kFirstPartyPartitionedCookie[] =
    "first-party-partitioned=partitioned-cookie-value";
const char kCrossSitePartitionedCookie[] =
    "cross-site-partitioned=partitioned-cookie-value";

// Used by both the embedded test server when a header specified by
// "/echoheader" is missing, and by the test fixture when there's no cookie
// present.
const char kNoCookie[] = "None";

bool SupportsSharedWorker() {
  return base::FeatureList::IsEnabled(blink::features::kSharedWorker);
}

class BlockWorkerScriptThrottle final : public blink::URLLoaderThrottle {
 public:
  void WillStartRequest(network::ResourceRequest*, bool*) override {
    delegate_->CancelWithError(net::ERR_BLOCKED_BY_CLIENT);
  }
};

class BlockWorkerScriptBrowserClient final
    : public ContentBrowserTestContentBrowserClient {
 public:
  explicit BlockWorkerScriptBrowserClient(const GURL& blocked_url)
      : blocked_url_(blocked_url) {}

  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      BrowserContext* browser_context,
      const base::RepeatingCallback<WebContents*()>& wc_getter,
      NavigationUIData* navigation_ui_data,
      FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles;
    if ((request.destination == network::mojom::RequestDestination::kWorker ||
         request.destination ==
             network::mojom::RequestDestination::kSharedWorker) &&
        request.url == blocked_url_) {
      throttles.push_back(std::make_unique<BlockWorkerScriptThrottle>());
    }
    return throttles;
  }

 private:
  const GURL blocked_url_;
};

// Writes a worker script response with the given `url_list` populated in the
// service worker URL list of the response head.
void WriteWorkerScriptResponseWithServiceWorkerUrlList(
    network::mojom::URLLoaderClient* client,
    const std::vector<GURL>& url_list) {
  static constexpr char kBody[] = "postMessage('done');";
  auto response = network::mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 200 OK\nContent-Type: text/javascript\n\n");
  response->mime_type = "text/javascript";
  response->was_fetched_via_service_worker = true;
  response->url_list_via_service_worker = url_list;
  response->parsed_headers = network::mojom::ParsedHeaders::New();

  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  EXPECT_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
            MOJO_RESULT_OK);
  if (producer_handle.is_valid()) {
    EXPECT_EQ(
        producer_handle->WriteAllData(base::byte_span_from_cstring(kBody)),
        MOJO_RESULT_OK);
  }
  producer_handle.reset();

  client->OnReceiveResponse(std::move(response), std::move(consumer_handle),
                            std::nullopt);
  network::URLLoaderCompletionStatus status;
  status.error_code = net::OK;
  status.decoded_body_length = base::ByteSize(sizeof(kBody) - 1);
  client->OnComplete(status);
}

// Records final response URLs reported for newly created workers.
class WorkerFinalResponseURLObserver : public DedicatedWorkerService::Observer,
                                       public SharedWorkerService::Observer {
 public:
  explicit WorkerFinalResponseURLObserver(StoragePartition* storage_partition) {
    dedicated_worker_observation_.Observe(
        storage_partition->GetDedicatedWorkerService());
    shared_worker_observation_.Observe(
        storage_partition->GetSharedWorkerService());
  }

  const std::vector<GURL>& final_response_urls() const {
    return final_response_urls_;
  }

  // DedicatedWorkerService::Observer:
  void OnWorkerCreated(const blink::DedicatedWorkerToken&,
                       ChildProcessId,
                       const url::Origin&,
                       DedicatedWorkerCreator) override {}
  void OnBeforeWorkerDestroyed(const blink::DedicatedWorkerToken&,
                               DedicatedWorkerCreator) override {}
  void OnFinalResponseURLDetermined(const blink::DedicatedWorkerToken&,
                                    const GURL& url) override {
    final_response_urls_.push_back(url);
  }

  // SharedWorkerService::Observer:
  void OnWorkerCreated(const blink::SharedWorkerToken&,
                       ChildProcessId,
                       const url::Origin&,
                       const base::UnguessableToken&) override {}
  void OnBeforeWorkerDestroyed(const blink::SharedWorkerToken&) override {}
  void OnFinalResponseURLDetermined(const blink::SharedWorkerToken&,
                                    const GURL& url) override {
    final_response_urls_.push_back(url);
  }
  void OnClientAdded(const blink::SharedWorkerToken&,
                     GlobalRenderFrameHostId) override {}
  void OnClientRemoved(const blink::SharedWorkerToken&,
                       GlobalRenderFrameHostId) override {}

 private:
  std::vector<GURL> final_response_urls_;
  base::ScopedObservation<DedicatedWorkerService,
                          DedicatedWorkerService::Observer>
      dedicated_worker_observation_{this};
  base::ScopedObservation<SharedWorkerService, SharedWorkerService::Observer>
      shared_worker_observation_{this};
};

// Serves CSP-sandboxed worker scripts over HTTP(S) (both classic and ES module
// workers). By default the response carries `Content-Security-Policy: sandbox
// allow-scripts` (sandboxed to an opaque origin), but you can add
// `allow-same-origin` to the response by including it in the URL query params.
std::unique_ptr<net::test_server::HttpResponse> ServeCSPSandboxedWorkerScript(
    const net::test_server::HttpRequest& request) {
  const GURL url = request.GetURL();
  if (url.path() != "/workers/csp_sandbox_worker.js" &&
      url.path() != "/workers/csp_sandbox_module_worker.js") {
    return nullptr;
  }
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/javascript");
  response->AddCustomHeader("Content-Security-Policy",
                            url.query().contains("allow-same-origin")
                                ? "sandbox allow-scripts allow-same-origin"
                                : "sandbox allow-scripts");
  if (url.path() == "/workers/csp_sandbox_module_worker.js") {
    // Serves an ES module worker that statically imports `/workers/empty.js`
    // (exercising `CreateOutsideSettingsFetcher` + `WorkerFetchContext`) and
    // posts `'done'` once evaluated.
    response->set_content(
        base::StrCat({"import '/workers/empty.js?", url.query(),
                      "';\nself.postMessage('done');\n"}));
    return response;
  }
  // Serves a classic worker script that receives probe options via `onmessage`
  // and exercises origin- and StorageKey-scoped capabilities inside the worker:
  // 1. `params.fetchUrl`: Credentialed subresource `fetch()` so
  //    `MonitorRequestCookies` records which cookies were sent.
  // 2. `params.checkBlobFetch`: Creates and fetches a `Blob` URL inside the
  //    worker to verify Blink's opaque origin nonce matches `BlobUrlRegistry`.
  // 3. `params.checkNestedBlobWorker`: Spawns a nested `new Worker(blobUrl)`
  //    that opens a `WebSocket` to `params.wsUrl`, testing that nested `blob:`
  //    workers inherit the opaque origin and WebSocket isolation.
  // 4. `params.channelName`: Posts on `BroadcastChannel` to test whether it is
  //    isolated from (or shared with) the creator page.
  // 5. `params.wsUrl`: Connects a `WebSocket` to `/echo-request-headers` to
  //    capture the handshake `Origin` and `Cookie` headers, then replies with
  //    `{workerOrigin, blobText, nestedResult, wsHeaders}`.
  response->set_content(R"(
    const runChecks = async (params, reply) => {
      if (params.fetchUrl) {
        await fetch(params.fetchUrl, {mode: 'no-cors', credentials: 'include'});
      }
      let blobText = null;
      if (params.checkBlobFetch !== false) {
        const u = URL.createObjectURL(new Blob(['blob-ok']));
        blobText = await (await fetch(u)).text();
        URL.revokeObjectURL(u);
      }
      let nestedResult = null;
      if (params.checkNestedBlobWorker) {
        const code = `const ws = new WebSocket(${JSON.stringify(params.wsUrl)});
          ws.onmessage = e => { ws.close(); postMessage(
            {nestedOrigin: self.origin, wsHeaders: JSON.parse(e.data)}); };
          ws.onerror = () => postMessage({error: 'nested-ws-error'});`;
        const u = URL.createObjectURL(
            new Blob([code], {type: 'text/javascript'}));
        nestedResult = await new Promise(r => {
          const w = new Worker(u);
          w.onmessage = e => { URL.revokeObjectURL(u); r(e.data); };
          w.onerror = () => { URL.revokeObjectURL(u); r({error: 'err'}); };
        });
      }
      if (params.channelName) {
        const bc = new BroadcastChannel(params.channelName);
        bc.postMessage('from-worker');
        bc.close();
      }
      const wsHeaders = params.wsUrl ? await new Promise(r => {
        const ws = new WebSocket(params.wsUrl);
        ws.onmessage = e => { ws.close(); r(JSON.parse(e.data)); };
        ws.onerror = () => r({error: 'ws-error'});
      }) : null;
      const notificationPermission =
          params.checkPerm && 'permissions' in navigator
              ? (await navigator.permissions.query({name: 'notifications'}))
                    .state
              : null;
      reply({
        workerOrigin: self.origin,
        blobText,
        nestedResult,
        wsHeaders,
        notificationPermission,
      });
    };
    self.onmessage = e => runChecks(e.data, d => self.postMessage(d));
    self.onconnect = e => {
      const port = e.ports[0];
      port.onmessage = m => runChecks(m.data, d => port.postMessage(d));
    };
  )");
  return response;
}

}  // namespace

class WorkerTest : public ContentBrowserTest {
 public:
  WorkerTest() : select_certificate_count_(0) {}

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ShellContentBrowserClient::Get()->set_select_client_certificate_callback(
        base::BindOnce(&WorkerTest::OnSelectClientCertificate,
                       base::Unretained(this)));
    ssl_server_.AddDefaultHandlers(GetTestDataFilePath());
    net::test_server::InstallDefaultWebSocketHandlers(&ssl_server_);
    ssl_server_.RegisterRequestHandler(base::BindRepeating(
        &WorkerTest::MonitorRequestCookies, base::Unretained(this)));
    ssl_server_.RegisterRequestHandler(
        base::BindRepeating(&ServeCSPSandboxedWorkerScript));
    ssl_server_.SetSSLConfig(
        net::test_server::EmbeddedTestServer::CERT_TEST_NAMES);
    ASSERT_TRUE(ssl_server_.Start());
  }

  void TearDownOnMainThread() override {
    EXPECT_TRUE(ssl_server_.ShutdownAndWaitUntilComplete());
  }

  int select_certificate_count() const { return select_certificate_count_; }

  GURL GetTestFileURL(const std::string& test_case) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    base::FilePath path;
    EXPECT_TRUE(base::PathService::Get(content::DIR_TEST_DATA, &path));
    path = path.AppendASCII("workers").AppendASCII(test_case);
    return net::FilePathToFileURL(path);
  }

  GURL GetTestURL(const std::string& test_case, const std::string& query) {
    std::string url_string = "/workers/" + test_case + "?" + query;
    return ssl_server_.GetURL("a.test", url_string);
  }

  void RunTest(Shell* window, const GURL& url, bool expect_failure = false) {
    const std::u16string ok_title = u"OK";
    const std::u16string fail_title = u"FAIL";
    TitleWatcher title_watcher(window->web_contents(), ok_title);
    title_watcher.AlsoWaitForTitle(fail_title);
    EXPECT_TRUE(NavigateToURL(window, url));
    std::u16string final_title = title_watcher.WaitAndGetTitle();
    EXPECT_EQ(expect_failure ? fail_title : ok_title, final_title);
  }

  void RunTest(const GURL& url, bool expect_failure = false) {
    RunTest(shell(), url, expect_failure);
  }

  static void QuitUIMessageLoop(
      base::OnceClosure callback,
      bool is_primary_main_frame_navigation /* unused */,
      bool is_navigation /* unused */) {
    GetUIThreadTaskRunner({})->PostTask(FROM_HERE, std::move(callback));
  }

  void NavigateAndWaitForAuth(const GURL& url) {
    ShellContentBrowserClient* browser_client =
        ShellContentBrowserClient::Get();
    scoped_refptr<MessageLoopRunner> runner = new MessageLoopRunner();
    browser_client->set_login_request_callback(
        base::BindOnce(&QuitUIMessageLoop, runner->QuitClosure()));
    shell()->LoadURL(url);
    runner->Run();
  }

  void SetSameSiteLaxCookie(std::string_view host) {
    ASSERT_TRUE(SetCookie(
        shell()->web_contents()->GetBrowserContext(),
        ssl_server_.GetURL(host, "/"),
        base::StrCat({kSameSiteLaxCookie, "; SameSite=Lax; Secure"})));
  }

  void SetPartitionedCookie(
      std::string_view host,
      std::string_view cookie_name_value,
      net::CookiePartitionKey::AncestorChainBit ancestor_chain_bit) {
    GURL cookie_url = ssl_server_.GetURL(host, "/");
    net::CookiePartitionKey partition_key = net::CookiePartitionKey::FromWire(
        net::SchemefulSite(cookie_url), ancestor_chain_bit);
    ASSERT_TRUE(
        SetCookie(shell()->web_contents()->GetBrowserContext(), cookie_url,
                  base::StrCat({cookie_name_value,
                                "; SameSite=None; Secure; Partitioned"}),
                  net::CookieOptions::SameSiteCookieContext::MakeInclusive(),
                  partition_key));
  }

  // Returns the cookie received with the request for the specified path. If the
  // path was requested but no cookie was received, return kNoCookie. Waits for
  // the path to be requested if it hasn't been requested already.
  std::string GetReceivedCookie(const std::string& path) {
    {
      base::AutoLock auto_lock(path_cookie_map_lock_);
      DCHECK(path_to_wait_for_.empty());
      DCHECK(!path_wait_loop_);
      if (path_cookie_map_.find(path) != path_cookie_map_.end())
        return path_cookie_map_[path];
      path_to_wait_for_ = path;
      path_wait_loop_ = std::make_unique<base::RunLoop>();
    }

    path_wait_loop_->Run();

    base::AutoLock auto_lock(path_cookie_map_lock_);
    path_to_wait_for_.clear();
    path_wait_loop_.reset();
    return path_cookie_map_[path];
  }

  void ClearReceivedCookies() {
    base::AutoLock auto_lock(path_cookie_map_lock_);
    path_cookie_map_.clear();
  }

  SharedWorkerHost* GetSharedWorkerHost(const GURL& url) {
    return GetSharedWorkerHostForOrigin(url, "", url::Origin::Create(url));
  }

  SharedWorkerHost* GetSharedWorkerHostForOrigin(const GURL& url,
                                                 const std::string& name,
                                                 const url::Origin& origin) {
    StoragePartition* partition = shell()
                                      ->web_contents()
                                      ->GetBrowserContext()
                                      ->GetDefaultStoragePartition();
    DCHECK(partition);
    auto* service = static_cast<SharedWorkerServiceImpl*>(
        partition->GetSharedWorkerService());
    return service->FindMatchingSharedWorkerHost(
        url, name, blink::StorageKey::CreateFirstParty(origin),
        blink::mojom::SharedWorkerSameSiteCookies::kAll);
  }

  net::test_server::EmbeddedTestServer* ssl_server() { return &ssl_server_; }

  void SetAllCookiesForHost(std::string_view host) {
    BrowserContext* context = shell()->web_contents()->GetBrowserContext();
    const GURL cookie_url = ssl_server_.GetURL(host, "/");
    ASSERT_TRUE(SetCookie(
        context, cookie_url,
        base::StrCat({kSameSiteStrictCookie, "; SameSite=Strict; Secure"})));
    SetSameSiteLaxCookie(host);
    ASSERT_TRUE(SetCookie(
        context, cookie_url,
        base::StrCat({kSameSiteNoneCookie, "; SameSite=None; Secure"})));
    SetPartitionedCookie(host, kFirstPartyPartitionedCookie,
                         net::CookiePartitionKey::AncestorChainBit::kSameSite);
    SetPartitionedCookie(host, kCrossSitePartitionedCookie,
                         net::CookiePartitionKey::AncestorChainBit::kCrossSite);
  }

  static std::string ExpectedCrossSiteCookies() {
    return base::JoinString({kSameSiteNoneCookie, kCrossSitePartitionedCookie},
                            "; ");
  }

  static std::string ExpectedFirstPartyCookies() {
    return base::JoinString({kSameSiteStrictCookie, kSameSiteLaxCookie,
                             kSameSiteNoneCookie, kFirstPartyPartitionedCookie},
                            "; ");
  }

  void GrantPermission(const GURL& requesting_url,
                       const GURL& embedding_url,
                       blink::PermissionType permission) {
    base::test::TestFuture<PermissionControllerImpl::OverrideStatus> future;
    static_cast<PermissionControllerImpl*>(
        shell()->web_contents()->GetBrowserContext()->GetPermissionController())
        ->SetPermissionOverride(url::Origin::Create(requesting_url),
                                url::Origin::Create(embedding_url), permission,
                                blink::mojom::PermissionStatus::GRANTED,
                                future.GetCallback());
    ASSERT_EQ(future.Get(),
              PermissionControllerImpl::OverrideStatus::kOverrideSet);
  }

  static void ExpectWebSocketHeaders(
      const base::DictValue& dict,
      std::string_view expected_origin,
      std::optional<std::string_view> expected_cookie) {
    const base::DictValue* ws_headers = dict.FindDict("wsHeaders");
    ASSERT_TRUE(ws_headers);
    const std::string* origin = ws_headers->FindString("origin");
    ASSERT_TRUE(origin);
    EXPECT_EQ(expected_origin, *origin);
    const std::string* cookie = ws_headers->FindString("cookie");
    if (expected_cookie.has_value()) {
      ASSERT_TRUE(cookie);
      EXPECT_EQ(*expected_cookie, *cookie);
    } else {
      EXPECT_EQ(nullptr, cookie);
    }
  }

  // Spawns a worker at `worker_path` from the active page, probes the worker
  // from `ServeCSPSandboxedWorkerScript`, and returns the worker's reply.
  base::DictValue RunCSPSandboxedWorkerProbe(std::string_view kind,
                                             std::string_view worker_path,
                                             const GURL& ws_url,
                                             std::string_view fetch_path,
                                             bool expect_same_origin) {
    const GURL fetch_url = ssl_server_.GetURL("a.test", fetch_path);
    base::Value result =
        EvalJs(shell(), JsReplace(R"(
      (async () => {
        const channel = $1 + '-' + ($5 ? 'same-origin' : 'sandboxed');
        let receivedBroadcast = false;
        const bc = new BroadcastChannel(channel);
        const bcDone = new Promise(r => {
          bc.onmessage = () => { receivedBroadcast = true; r(); };
          if (!$5) setTimeout(r, 50);
        });
        const msg = {
          wsUrl: $3,
          fetchUrl: $4,
          channelName: channel,
          checkBlobFetch: $1 === 'shared' || $5,
          checkPerm: $1 === 'shared',
        };
        const data = await new Promise(async (resolve, reject) => {
          if ($1 === 'dedicated') {
            const w = new Worker($2);
            w.onmessage = e => resolve(e.data);
            w.onerror = () => reject('dedicated-worker-error');
            w.postMessage(msg);
          } else {
            const w = new SharedWorker($2);
            w.port.onmessage = e => resolve(e.data);
            w.onerror = () => reject('shared-worker-error');
            w.port.postMessage(msg);
          }
        });
        await bcDone;
        bc.close();
        return {...data, receivedBroadcast};
      })()
    )",
                                  kind, worker_path, ws_url, fetch_url,
                                  expect_same_origin))
            .TakeValue();
    EXPECT_TRUE(result.is_dict());
    return std::move(result).TakeDict();
  }

  GURL SetUpHTTPWorkerTestPage() {
    net::test_server::InstallDefaultWebSocketHandlers(embedded_test_server());
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&ServeCSPSandboxedWorkerScript));
    EXPECT_TRUE(embedded_test_server()->Start());
    EXPECT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(),
                          embedded_test_server()->GetURL("a.test", "/"),
                          "http-lax-cookie=1; SameSite=Lax"));
    EXPECT_TRUE(NavigateToURL(shell(), embedded_test_server()->GetURL(
                                           "a.test", "/workers/simple.html")));
    return net::test_server::ToWebSocketUrl(
        embedded_test_server()->GetURL("a.test", "/echo-request-headers"));
  }

 private:
  base::OnceClosure OnSelectClientCertificate(
      content::WebContents* web_contents,
      net::SSLCertRequestInfo* cert_request_info,
      net::ClientCertIdentityList client_certs,
      std::unique_ptr<content::ClientCertificateDelegate> delegate) {
    select_certificate_count_++;
    return base::OnceClosure();
  }

  std::unique_ptr<net::test_server::HttpResponse> MonitorRequestCookies(
      const net::test_server::HttpRequest& request) {
    // Ignore every host but "a.test", to help catch cases of sending requests
    // to the wrong host.
    auto host_header = request.headers.find("Host");
    if (host_header == request.headers.end() ||
        !base::StartsWith(host_header->second,
                          "a.test:", base::CompareCase::SENSITIVE)) {
      return nullptr;
    }

    base::AutoLock auto_lock(path_cookie_map_lock_);

    if (path_cookie_map_.find(request.relative_url) != path_cookie_map_.end()) {
      path_cookie_map_[request.relative_url] = "path requested multiple times";
      return nullptr;
    }

    auto cookie_header = request.headers.find("Cookie");
    if (cookie_header == request.headers.end()) {
      path_cookie_map_[request.relative_url] = kNoCookie;
    } else {
      path_cookie_map_[request.relative_url] = cookie_header->second;
    }
    if (path_to_wait_for_ == request.relative_url) {
      path_wait_loop_->Quit();
    }
    return nullptr;
  }

  // Mapping of paths requested from "a.test" to cookies they were requested
  // with. Paths may only be requested once without clearing the map.
  std::map<std::string, std::string> path_cookie_map_
      GUARDED_BY(path_cookie_map_lock_);
  // If non-empty, path to wait for the test server to see a request for on the
  // "a.test" server.
  std::string path_to_wait_for_ GUARDED_BY(path_cookie_map_lock_);
  // If non-null, quit when a request for |path_to_wait_for_| is observed. May
  // only be created or dereferenced off of the UI thread while holding
  // |path_cookie_map_lock_|, its run method must be called while not holding
  // the lock.
  std::unique_ptr<base::RunLoop> path_wait_loop_;
  // Lock that must be held while modifying |path_cookie_map_|, as it's used on
  // both the test server's thread and the UI thread.
  base::Lock path_cookie_map_lock_;

  // The cookie tests require an SSL server, since SameSite None cookies can
  // only be set on secure origins. Most other tests use this, too, to keep
  // things simpler, though they could use an HTTP server instead.
  net::test_server::EmbeddedTestServer ssl_server_{
      net::test_server::EmbeddedTestServer::TYPE_HTTPS};

  int select_certificate_count_;

  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WorkerTest, CanceledWorkerScriptAtStart) {
  const GURL blocked_script = GetTestURL("post_ready.js", "blocked");
  const GURL allowed_script = GetTestURL("post_ready.js", "allowed");
  BlockWorkerScriptBrowserClient browser_client(blocked_script);
  URLLoaderMonitor monitor;
  ASSERT_TRUE(NavigateToURL(shell(), GetTestURL("empty.html", "")));

  constexpr char kStartWorker[] = R"JS(
    new Promise(resolve => {
      const worker = new Worker($1);
      worker.onmessage = event => resolve(event.data);
      worker.onerror = event => {
        event.preventDefault();
        resolve('error');
      };
    })
  )JS";
  EXPECT_EQ("error", EvalJs(shell(), JsReplace(kStartWorker, blocked_script)));
  EXPECT_FALSE(monitor.GetRequestInfo(blocked_script).has_value());
  EXPECT_EQ("ready", EvalJs(shell(), JsReplace(kStartWorker, allowed_script)));
  EXPECT_TRUE(monitor.GetRequestInfo(allowed_script).has_value());
}

// Regression test: a throttle that synchronously cancels a shared worker's
// script fetch inside Start() must not destroy SharedWorkerHost re-entrantly
// inside SharedWorkerServiceImpl::CreateWorker().
IN_PROC_BROWSER_TEST_F(WorkerTest, CanceledSharedWorkerScriptAtStart) {
  if (!SupportsSharedWorker()) {
    return;
  }
  const GURL blocked_script = GetTestURL("shared_post_ready.js", "blocked");
  const GURL allowed_script = GetTestURL("shared_post_ready.js", "allowed");
  BlockWorkerScriptBrowserClient browser_client(blocked_script);
  URLLoaderMonitor monitor;
  ASSERT_TRUE(NavigateToURL(shell(), GetTestURL("empty.html", "")));

  constexpr char kStartWorker[] = R"JS(
    new Promise(resolve => {
      const worker = new SharedWorker($1);
      worker.port.onmessage = event => resolve(event.data);
      worker.onerror = () => resolve('error');
    })
  )JS";
  EXPECT_EQ("error", EvalJs(shell(), JsReplace(kStartWorker, blocked_script)));
  EXPECT_FALSE(monitor.GetRequestInfo(blocked_script).has_value());
  EXPECT_FALSE(GetSharedWorkerHost(blocked_script));
  EXPECT_EQ("ready", EvalJs(shell(), JsReplace(kStartWorker, allowed_script)));
  EXPECT_TRUE(monitor.GetRequestInfo(allowed_script).has_value());
}

IN_PROC_BROWSER_TEST_F(WorkerTest, SingleWorker) {
  RunTest(GetTestURL("single_worker.html", std::string()));
}

IN_PROC_BROWSER_TEST_F(WorkerTest, SingleWorkerFromFile) {
  RunTest(GetTestFileURL("single_worker.html"), true /* expect_failure */);
}

// Verifies that a default `file:` document (without
// `--allow-file-access-from-files`, where `URL.createObjectURL` mints an
// opaque `blob:null/<uuid>` URL) can still start a `Blob` DedicatedWorker.
IN_PROC_BROWSER_TEST_F(WorkerTest, BlobWorkerFromFile) {
  ASSERT_TRUE(NavigateToURL(shell(), GetTestFileURL("single_worker.html")));
  EXPECT_EQ("blob_ok", EvalJs(shell(), R"(
    new Promise(resolve => {
      const blob = new Blob(['self.postMessage("blob_ok");'],
                            {type: 'text/javascript'});
      const worker = new Worker(URL.createObjectURL(blob));
      worker.onmessage = e => resolve(e.data);
      worker.onerror = () => resolve('error');
    })
  )"));
}

class WorkerTestWithAllowFileAccessFromFiles : public WorkerTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    WorkerTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kAllowFileAccessFromFiles);
  }
};

IN_PROC_BROWSER_TEST_F(WorkerTestWithAllowFileAccessFromFiles,
                       SingleWorkerFromFile) {
  RunTest(GetTestFileURL("single_worker.html"));
}

class WorkerTestWithoutSiteIsolation : public WorkerTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    WorkerTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kDisableSiteIsolation);
  }
};

// Verify that when a `file://` page with
// `allow_universal_access_from_file_urls` spawns a cross-origin worker whose
// response has `Content-Security-Policy: sandbox allow-scripts`, the worker
// transitions to an opaque origin without hitting
// `WorkerGlobalScope::InitializeURL()`'s universal-access `DCHECK` and drops
// universal cross-origin access in both Blink and the Network Service.
IN_PROC_BROWSER_TEST_F(
    WorkerTestWithoutSiteIsolation,
    CSPSandboxedWorkerFromUniversalAccessFileDropsUniversalAccess) {
  blink::web_pref::WebPreferences prefs =
      shell()->web_contents()->GetOrCreateWebPreferences();
  prefs.allow_universal_access_from_file_urls = true;
  shell()->web_contents()->SetWebPreferences(prefs);
  ASSERT_TRUE(NavigateToURL(shell(), GetTestFileURL("simple.html")));

  // Intercept the worker main script request to `a.test` and serve a script
  // with `CSP: sandbox allow-scripts`. When messaged with `cors_url`, the
  // worker attempts a cross-origin CORS `fetch()` and posts back `self.origin`
  // and whether `fetch()` was rejected.
  const GURL worker_url =
      ssl_server()->GetURL("a.test", "/workers/csp_sandbox_from_file.js");
  const GURL cors_url = ssl_server()->GetURL("b.test", "/title1.html");
  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url != worker_url) {
          return false;
        }
        static constexpr char kHeaders[] =
            "HTTP/1.1 200 OK\nContent-Type: text/javascript\n"
            "Content-Security-Policy: sandbox allow-scripts\n\n";
        static constexpr char kBody[] = R"(
          self.onmessage = async e => {
            const corsFetchError = await fetch(e.data, {mode: 'cors'}).then(
                () => 'unexpected-success', err => err.name);
            self.postMessage({workerOrigin: self.origin, corsFetchError});
          };
        )";
        URLLoaderInterceptor::WriteResponse(kHeaders, kBody,
                                            params->client.get(), std::nullopt,
                                            params->url_request.url);
        return true;
      }));

  // Start the worker from the `file://` page and pass `cors_url` (`b.test`).
  base::Value result = EvalJs(shell(), JsReplace(R"(
    new Promise((resolve, reject) => {
      const w = new Worker($1);
      w.onmessage = e => resolve(e.data);
      w.onerror = () => reject('worker-error');
      w.postMessage($2);
    })
  )",
                                                 worker_url, cors_url))
                           .TakeValue();
  ASSERT_TRUE(result.is_dict());
  // The CSP-sandboxed worker must have an opaque `"null"` origin and its CORS
  // fetch to `b.test` must fail with `TypeError` rather than succeeding via
  // inherited `file://` universal access.
  EXPECT_EQ(*result.GetDict().FindString("workerOrigin"), "null");
  EXPECT_EQ(*result.GetDict().FindString("corsFetchError"), "TypeError");
}

// Verifies that `WebPreferences` universal-access exemptions
// (`allow_universal_access_from_file_urls` on `file:` origins in unlocked
// WebView-like processes, and `!web_security_enabled`) allow creating and
// committing cross-origin HTTP(S) DedicatedWorkers.
IN_PROC_BROWSER_TEST_F(
    WorkerTestWithoutSiteIsolation,
    WebPreferencesUniversalAccessAllowsCrossOriginScriptUrl) {
  const GURL file_worker_url =
      ssl_server()->GetURL("a.test", "/workers/universal_access_worker.js");
  const GURL cross_origin_worker_url =
      ssl_server()->GetURL("b.test", "/workers/web_security_disabled.js");
  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url != file_worker_url &&
            params->url_request.url != cross_origin_worker_url) {
          return false;
        }
        URLLoaderInterceptor::WriteResponse(
            "HTTP/1.1 200 OK\nContent-Type: text/javascript\n\n",
            "self.postMessage('ok');", params->client.get(), std::nullopt,
            params->url_request.url);
        return true;
      }));

  // 1. `file:` creator with `allow_universal_access_from_file_urls` in an
  // unlocked process (as in Android WebView).
  {
    blink::web_pref::WebPreferences prefs =
        shell()->web_contents()->GetOrCreateWebPreferences();
    prefs.allow_universal_access_from_file_urls = true;
    shell()->web_contents()->SetWebPreferences(prefs);
    ASSERT_TRUE(NavigateToURL(shell(), GetTestFileURL("simple.html")));

    EXPECT_EQ("ok", EvalJs(shell(), JsReplace(R"(
      new Promise((resolve, reject) => {
        const w = new Worker($1);
        w.onmessage = e => resolve(e.data);
        w.onerror = () => reject('worker-error');
      })
    )",
                                              file_worker_url)));
  }

  // 2. `!web_security_enabled` across cross-origin HTTPS URLs.
  {
    blink::web_pref::WebPreferences prefs =
        shell()->web_contents()->GetOrCreateWebPreferences();
    prefs.allow_universal_access_from_file_urls = false;
    prefs.web_security_enabled = false;
    shell()->web_contents()->SetWebPreferences(prefs);
    ASSERT_TRUE(
        NavigateToURL(shell(), ssl_server()->GetURL("a.test", "/title1.html")));

    EXPECT_EQ("ok", EvalJs(shell(), JsReplace(R"(
      new Promise((resolve, reject) => {
        const w = new Worker($1);
        w.onmessage = e => resolve(e.data);
        w.onerror = () => reject('worker-error');
      })
    )",
                                              cross_origin_worker_url)));
  }
}

IN_PROC_BROWSER_TEST_F(WorkerTest, HttpPageCantCreateFileWorker) {
  GURL url = GetTestURL(
      "single_worker.html",
      "workerUrl=" + base::EscapeQueryParamValue(
                         GetTestFileURL("worker_common.js").spec(), true));
  RunTest(url, /*expect_failure=*/true);
}

// Tests that a dedicated worker main script response whose service worker
// supplied URL list resolves to a URL that the worker process cannot commit
// is rejected.
IN_PROC_BROWSER_TEST_F(WorkerTest,
                       DedicatedWorkerRejectsNonCommittableFinalResponseUrl) {
  const GURL main_url = ssl_server()->GetURL("a.test", "/title1.html");
  const GURL worker_url = ssl_server()->GetURL("a.test", "/workers/worker.js");
  const GURL non_committable_url("file:///non_committable_path");

  WorkerFinalResponseURLObserver observer(shell()
                                              ->web_contents()
                                              ->GetBrowserContext()
                                              ->GetDefaultStoragePartition());

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url != worker_url) {
          return false;
        }
        WriteWorkerScriptResponseWithServiceWorkerUrlList(
            params->client.get(), {non_committable_url});
        return true;
      }));

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  EXPECT_FALSE(ChildProcessSecurityPolicyImpl::GetInstance()->CanCommitURL(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID(),
      non_committable_url));

  EXPECT_EQ("error", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker = new Worker('/workers/worker.js');
      worker.onerror = () => resolve('error');
      worker.onmessage = e => resolve(e.data);
    })
  )"));

  // The worker process is not allowed to commit `non_committable_url`, so it
  // must not have been adopted as the worker's final response URL.
  EXPECT_TRUE(observer.final_response_urls().empty())
      << "unexpected final response URL: "
      << observer.final_response_urls().front();
}

// Same as DedicatedWorkerRejectsNonCommittableFinalResponseUrl, but for shared
// workers.
IN_PROC_BROWSER_TEST_F(WorkerTest,
                       SharedWorkerRejectsNonCommittableFinalResponseUrl) {
  if (!SupportsSharedWorker()) {
    return;
  }

  const GURL main_url = ssl_server()->GetURL("a.test", "/title1.html");
  const GURL worker_url = ssl_server()->GetURL("a.test", "/workers/worker.js");
  const GURL non_committable_url("file:///non_committable_path");

  WorkerFinalResponseURLObserver observer(shell()
                                              ->web_contents()
                                              ->GetBrowserContext()
                                              ->GetDefaultStoragePartition());

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url != worker_url) {
          return false;
        }
        WriteWorkerScriptResponseWithServiceWorkerUrlList(
            params->client.get(), {non_committable_url});
        return true;
      }));

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  EXPECT_EQ("error", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker = new SharedWorker('/workers/worker.js');
      worker.onerror = () => resolve('error');
      worker.port.onmessage = e => resolve(e.data);
    })
  )"));

  // The worker process is not allowed to commit `non_committable_url`, so it
  // must not have been adopted as the worker's final response URL.
  EXPECT_TRUE(observer.final_response_urls().empty())
      << "unexpected final response URL: "
      << observer.final_response_urls().front();
  EXPECT_FALSE(GetSharedWorkerHost(worker_url));
}

// Tests that a dedicated worker main script response whose service worker
// supplied URL list resolves to a same-site cross-origin URL (which passes
// CanCommitURL in a site-locked process) is still rejected.
IN_PROC_BROWSER_TEST_F(
    WorkerTest,
    DedicatedWorkerRejectsSameSiteCrossOriginFinalResponseUrl) {
  const GURL main_url = ssl_server()->GetURL(
      "sub1.a.test", "/set-header?Origin-Agent-Cluster: ?0");
  const GURL worker_url =
      ssl_server()->GetURL("sub1.a.test", "/workers/worker.js");
  const GURL same_site_other_url =
      ssl_server()->GetURL("sub2.a.test", "/workers/worker.js");

  WorkerFinalResponseURLObserver observer(shell()
                                              ->web_contents()
                                              ->GetBrowserContext()
                                              ->GetDefaultStoragePartition());

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url != worker_url) {
          return false;
        }
        WriteWorkerScriptResponseWithServiceWorkerUrlList(
            params->client.get(), {same_site_other_url});
        return true;
      }));

  ASSERT_TRUE(NavigateToURL(shell(), main_url));

  // When origin-keyed processes are not enabled by default, a site-locked
  // process for `a.test` can commit `sub2.a.test`, so this exercises the
  // explicit worker same-origin check rather than `CanCommitURL()`.
  if (!SiteIsolationPolicy::AreOriginKeyedProcessesEnabledByDefault(
          shell()->web_contents()->GetBrowserContext())) {
    ASSERT_TRUE(ChildProcessSecurityPolicyImpl::GetInstance()->CanCommitURL(
        shell()
            ->web_contents()
            ->GetPrimaryMainFrame()
            ->GetProcess()
            ->GetDeprecatedID(),
        same_site_other_url));
  }

  EXPECT_EQ("error", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker = new Worker('/workers/worker.js');
      worker.onerror = () => resolve('error');
      worker.onmessage = e => resolve(e.data);
    })
  )"));

  EXPECT_TRUE(observer.final_response_urls().empty())
      << "unexpected final response URL: "
      << observer.final_response_urls().front();
}

// Same as DedicatedWorkerRejectsSameSiteCrossOriginFinalResponseUrl, but for
// shared workers.
IN_PROC_BROWSER_TEST_F(WorkerTest,
                       SharedWorkerRejectsSameSiteCrossOriginFinalResponseUrl) {
  if (!SupportsSharedWorker()) {
    return;
  }

  const GURL main_url = ssl_server()->GetURL("sub1.a.test", "/title1.html");
  const GURL worker_url =
      ssl_server()->GetURL("sub1.a.test", "/workers/worker.js");
  const GURL same_site_other_url =
      ssl_server()->GetURL("sub2.a.test", "/workers/worker.js");

  WorkerFinalResponseURLObserver observer(shell()
                                              ->web_contents()
                                              ->GetBrowserContext()
                                              ->GetDefaultStoragePartition());

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url != worker_url) {
          return false;
        }
        WriteWorkerScriptResponseWithServiceWorkerUrlList(
            params->client.get(), {same_site_other_url});
        return true;
      }));

  ASSERT_TRUE(NavigateToURL(shell(), main_url));

  EXPECT_EQ("error", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker = new SharedWorker('/workers/worker.js');
      worker.onerror = () => resolve('error');
      worker.port.onmessage = e => resolve(e.data);
    })
  )"));

  EXPECT_TRUE(observer.final_response_urls().empty())
      << "unexpected final response URL: "
      << observer.final_response_urls().front();
  EXPECT_FALSE(GetSharedWorkerHost(worker_url));
}

IN_PROC_BROWSER_TEST_F(WorkerTest, MultipleWorkers) {
  RunTest(GetTestURL("multi_worker.html", std::string()));
}

IN_PROC_BROWSER_TEST_F(WorkerTest, SingleSharedWorker) {
  if (!SupportsSharedWorker())
    return;

  RunTest(GetTestURL("single_worker.html", "shared=true"));
}

// A frame committed as PDF content (like the PDF viewer's content frame) runs
// in a process whose SiteInfo has `is_pdf` set. PDF documents never run
// script that could create dedicated workers, so the browser must refuse to
// bind blink.mojom.DedicatedWorkerHostFactory for such processes and
// terminate them instead.
IN_PROC_BROWSER_TEST_F(WorkerTest, DedicatedWorkerBlockedForPdfProcess) {
  WebContentsImpl* tab = static_cast<WebContentsImpl*>(shell()->web_contents());
  const GURL url = ssl_server()->GetURL("a.test", "/title1.html");

  // Commit `url` as PDF content so that the resulting frame runs in a process
  // whose SiteInfo has `is_pdf` set.
  ASSERT_TRUE(NavigateToURLWithPdf(tab, url));

  RenderFrameHostImpl* frame = tab->GetPrimaryMainFrame();

  // Attempting to create a dedicated worker from a PDF frame triggers the
  // renderer to request blink.mojom.DedicatedWorkerHostFactory from
  // RenderFrameHost. The browser must reject this and terminate the process.
  if (base::FeatureList::IsEnabled(features::kPdfOpaqueOrigin)) {
    // With an opaque origin, the worker script URL is cross-origin to the
    // document, so Blink throws a SecurityError before the renderer ever asks
    // the browser for a DedicatedWorkerHostFactory. Nothing to terminate.
    EXPECT_EQ("SecurityError", EvalJs(frame, R"(
      (() => {
        try {
          new Worker('/workers/worker_common.js');
          return 'no error';
        } catch (e) {
          return e.name;
        }
      })()
    )"));
    EXPECT_TRUE(frame->IsRenderFrameLive());
  } else {
    RenderProcessHostBadIpcMessageWaiter kill_waiter(frame->GetProcess());
    ExecuteScriptAsync(frame, "new Worker('/workers/worker_common.js');");
    EXPECT_EQ(
        bad_message::RFH_DEDICATED_WORKER_HOST_FACTORY_PDF_PROCESS_BLOCKED,
        kill_waiter.Wait());
  }

  // Control: the same page committed normally can create dedicated workers.
  EXPECT_TRUE(NavigateToURL(shell(), url));
  EXPECT_FALSE(
      tab->GetPrimaryMainFrame()->GetSiteInstance()->GetSiteInfo().is_pdf());
  EXPECT_EQ("pong", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker = new Worker('/workers/worker_common.js');
      worker.onmessage = e => resolve(e.data);
      worker.postMessage('ping');
    })
  )"));
}

// Verifies that a data: subframe inside a PDF subframe (which shares the PDF
// renderer process even when its SiteInstance has IsPdf() == false) cannot bind
// blink.mojom.DedicatedWorkerHostFactory.
IN_PROC_BROWSER_TEST_F(WorkerTest,
                       DedicatedWorkerBlockedForDataSubframeInPdfProcess) {
  ASSERT_TRUE(NavigateToURL(
      shell(), ssl_server()->GetURL("a.test", "/page_with_iframe.html")));

  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  ASSERT_EQ(1u, root->child_count());
  FrameTreeNode* child = root->child_at(0);

  NavigationController::LoadURLParams params(
      ssl_server()->GetURL("a.test", "/title1.html"));
  params.frame_tree_node_id = child->frame_tree_node_id();
  params.is_pdf = true;
  TestNavigationObserver nav_observer(shell()->web_contents());
  shell()->web_contents()->GetController().LoadURLWithParams(params);
  nav_observer.Wait();

  RenderFrameHostImpl* pdf_frame = child->current_frame_host();
  ASSERT_TRUE(pdf_frame->GetSiteInstance()->IsPdf());
  ASSERT_TRUE(pdf_frame->GetProcess()->IsPdf());

  TestNavigationObserver data_nav_observer(shell()->web_contents());
  ASSERT_TRUE(ExecJs(pdf_frame, R"(
      const f = document.createElement('iframe');
      f.src = 'data:text/html,<body></body>';
      document.body.appendChild(f);
  )"));
  data_nav_observer.Wait();

  ASSERT_EQ(1u, child->child_count());
  RenderFrameHostImpl* data_frame = child->child_at(0)->current_frame_host();
  ASSERT_EQ(pdf_frame->GetProcess(), data_frame->GetProcess());
  ASSERT_TRUE(data_frame->GetProcess()->IsPdf());
  ASSERT_FALSE(data_frame->GetSiteInstance()->IsPdf());

  RenderProcessHostBadIpcMessageWaiter kill_waiter(data_frame->GetProcess());
  ExecuteScriptAsync(data_frame, "new Worker('data:text/javascript,');");
  EXPECT_EQ(bad_message::RFH_DEDICATED_WORKER_HOST_FACTORY_PDF_PROCESS_BLOCKED,
            kill_waiter.Wait());
}

class WorkerPrerenderBrowserTest : public WorkerTest {
 public:
  WorkerPrerenderBrowserTest()
      : prerender_helper_(
            base::BindRepeating(&WorkerPrerenderBrowserTest::web_contents,
                                base::Unretained(this))) {}
  WorkerPrerenderBrowserTest(const WorkerPrerenderBrowserTest&) = delete;
  WorkerPrerenderBrowserTest& operator=(const WorkerPrerenderBrowserTest&) =
      delete;
  ~WorkerPrerenderBrowserTest() override = default;

  void SetUp() override {
    prerender_helper_.RegisterServerRequestMonitor(ssl_server());
    WorkerTest::SetUp();
  }

  WebContents* web_contents() { return shell()->web_contents(); }

 protected:
  test::PrerenderTestHelper prerender_helper_;
};

// `blink.mojom.DedicatedWorkerHostFactory` is deferred during prerendering via
// `MojoBinderPolicy::kDefer`, so creating a dedicated worker in a prerendered
// page does not hit `IsInactiveAndDisallowActivation()` or cancel prerendering.
// Verify that activation succeeds and the worker runs once activated.
IN_PROC_BROWSER_TEST_F(WorkerPrerenderBrowserTest,
                       DedicatedWorkerCreatedDuringPrerendering) {
  const GURL initial_url = ssl_server()->GetURL("a.test", "/empty.html");
  const GURL prerender_url = ssl_server()->GetURL("a.test", "/title1.html");

  ASSERT_TRUE(NavigateToURL(shell(), initial_url));

  PrerenderHostId host_id = prerender_helper_.AddPrerender(prerender_url);
  ASSERT_TRUE(host_id);
  RenderFrameHost* prerender_rfh =
      prerender_helper_.GetPrerenderedMainFrameHost(host_id);
  ASSERT_TRUE(prerender_rfh);

  test::PrerenderHostObserver host_observer(*web_contents(), host_id);

  // Create a dedicated worker while prerendering. The `BrowserInterfaceBroker`
  // request for `DedicatedWorkerHostFactory` is deferred until activation.
  ASSERT_TRUE(ExecJs(prerender_rfh, R"(
    window.worker = new Worker('/workers/worker_common.js');
    window.workerReply = new Promise(resolve => {
      window.worker.onmessage = e => resolve(e.data);
    });
    window.worker.postMessage('ping');
  )"));
  static_cast<RenderFrameHostImpl*>(prerender_rfh)
      ->browser_interface_broker_receiver_for_testing()
      .FlushForTesting();
  ASSERT_EQ(prerender_helper_.GetHostForUrl(prerender_url), host_id);

  prerender_helper_.NavigatePrimaryPage(prerender_url);
  EXPECT_TRUE(host_observer.was_activated());
  EXPECT_EQ(web_contents()->GetPrimaryMainFrame(), prerender_rfh);
  EXPECT_EQ("pong", EvalJs(prerender_rfh, "window.workerReply"));
}

// A WebContents created with `disallow_shared_workers` must not be able to
// connect to a shared worker (which would otherwise bridge its process to
// ordinary content of the same origin, since shared worker matching ignores
// SiteInstance). An ordinary WebContents at the same URL still can.
IN_PROC_BROWSER_TEST_F(WorkerTest, PrivilegedWebContentsCannotUseSharedWorker) {
  if (!SupportsSharedWorker()) {
    return;
  }

  const GURL page_url = ssl_server()->GetURL("a.test", "/title1.html");
  const GURL worker_url =
      ssl_server()->GetURL("a.test", "/workers/messageport_worker.js");
  static constexpr char kConnectSharedWorker[] = R"(
    new Promise(resolve => {
      const worker = new SharedWorker("/workers/messageport_worker.js");
      worker.onerror = (e) => resolve("Worker blocked.");
      worker.port.onmessage = (e) => resolve(e.data);
    })
  )";

  // A privileged WebContents that disallows shared workers does not expose the
  // SharedWorker constructor in Blink.
  WebContents::CreateParams privileged_params(
      shell()->web_contents()->GetBrowserContext());
  WebContents::PrivilegedParams marker;
  marker.feature_id = 42;
  marker.disallow_shared_workers = true;
  privileged_params.privileged_params = marker;
  std::unique_ptr<WebContents> privileged(
      WebContents::Create(privileged_params));
  ASSERT_TRUE(NavigateToURL(privileged.get(), page_url));
  EXPECT_EQ(false, EvalJs(privileged.get(), "'SharedWorker' in window"));

  // Even if a renderer still has the SharedWorker interface enabled (e.g. a
  // compromised renderer), the browser process blocks the connection and no
  // shared worker host is created for it.
  class ForceEnableSharedWorkerObserver : public WebContentsObserver {
   public:
    explicit ForceEnableSharedWorkerObserver(WebContents* web_contents)
        : WebContentsObserver(web_contents) {}
    void ReadyToCommitNavigation(NavigationHandle* navigation_handle) override {
      navigation_handle->GetMutableRuntimeFeatureStateContext()
          .SetSharedWorkerEnabled(true);
    }
  } force_enable_observer(privileged.get());
  ASSERT_TRUE(NavigateToURL(privileged.get(), page_url));
  EXPECT_EQ("Worker blocked.", EvalJs(privileged.get(), kConnectSharedWorker));
  EXPECT_FALSE(GetSharedWorkerHost(worker_url));

  // Control: an ordinary WebContents at the same URL exposes SharedWorker and
  // connects normally.
  ASSERT_TRUE(NavigateToURL(shell(), page_url));
  EXPECT_EQ(true, EvalJs(shell(), "'SharedWorker' in window"));
  EXPECT_EQ("Worker connected.", EvalJs(shell(), kConnectSharedWorker));
  EXPECT_TRUE(GetSharedWorkerHost(worker_url));
}

class PdfWorkerTest : public WorkerTest {
 public:
  PdfWorkerTest() {
    // In content_shell (content_browsertests), ContentRendererClient does not
    // override IsDomStorageDisabled() for PDF processes (unlike Chrome). As a
    // result, calling `new SharedWorker(...)` in JS invokes
    // LocalDOMWindow::GetPublicURLManager(), which attempts to bind
    // BlobURLStore and triggers a renderer kill under
    // kEnforcePdfBlobRestrictions before SharedWorkerConnector::Connect reaches
    // the browser process. Disable kEnforcePdfBlobRestrictions so that the
    // SharedWorker connection request reaches SharedWorkerServiceImpl.
    feature_list_.InitAndDisableFeature(
        blink::features::kEnforcePdfBlobRestrictions);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verify that frames in a PDF process do not connect to or create shared
// workers, while an ordinary WebContents at the same URL connects normally.
IN_PROC_BROWSER_TEST_F(PdfWorkerTest, PdfCannotUseSharedWorker) {
  if (!SupportsSharedWorker()) {
    return;
  }

  const GURL page_url = ssl_server()->GetURL("a.test", "/title1.html");
  const GURL worker_url =
      ssl_server()->GetURL("a.test", "/workers/messageport_worker.js");
  static constexpr char kConnectSharedWorker[] = R"(
    new Promise(resolve => {
      try {
        window.worker = new SharedWorker("/workers/messageport_worker.js");
      } catch (e) {
        resolve(e.name);
        return;
      }
      window.worker.onerror = (e) => resolve("Worker blocked.");
      window.worker.port.onmessage = (e) => resolve(e.data);
    })
  )";

  // With `features::kPdfOpaqueOrigin`, the PDF frame has an opaque origin, so
  // Blink throws a SecurityError before the renderer ever asks the browser for
  // a SharedWorkerConnector. Otherwise, the browser blocks the connection and
  // the worker's error event fires.
  const char* expected_pdf_result =
      base::FeatureList::IsEnabled(features::kPdfOpaqueOrigin)
          ? "SecurityError"
          : "Worker blocked.";

  // 1. A PDF frame attempting to create a shared worker is blocked.
  ASSERT_TRUE(NavigateToURLWithPdf(shell()->web_contents(), page_url));
  EXPECT_EQ(expected_pdf_result,
            EvalJs(shell()->web_contents(), kConnectSharedWorker));
  EXPECT_FALSE(GetSharedWorkerHost(worker_url));

  // 2. Control: an ordinary WebContents at the same URL connects and creates
  // the shared worker normally.
  Shell* ordinary_shell = CreateBrowser();
  ASSERT_TRUE(NavigateToURL(ordinary_shell, page_url));
  RenderFrameHostImpl* ordinary_rfh = static_cast<RenderFrameHostImpl*>(
      ordinary_shell->web_contents()->GetPrimaryMainFrame());
  EXPECT_FALSE(ordinary_rfh->GetProcess()->IsPdf());
  EXPECT_EQ("Worker connected.", EvalJs(ordinary_shell, kConnectSharedWorker));
  SharedWorkerHost* host = GetSharedWorkerHost(worker_url);
  ASSERT_TRUE(host);
  EXPECT_EQ(std::vector<GlobalRenderFrameHostId>{ordinary_rfh->GetGlobalId()},
            host->GetRenderFrameIDsForWorker());

  // 3. A PDF frame is also blocked from connecting to the existing shared
  // worker, and the existing worker host remains unaffected.
  EXPECT_EQ(expected_pdf_result,
            EvalJs(shell()->web_contents(), kConnectSharedWorker));
  EXPECT_EQ(host, GetSharedWorkerHost(worker_url));
  EXPECT_EQ(std::vector<GlobalRenderFrameHostId>{ordinary_rfh->GetGlobalId()},
            host->GetRenderFrameIDsForWorker());
}

// Create a SharedWorker from a COEP:required-corp document.
IN_PROC_BROWSER_TEST_F(WorkerTest, SharedWorkerInCOEPRequireCorpDocument) {
  if (!SupportsSharedWorker())
    return;

  // Navigate to a page living in an isolated process.
  EXPECT_TRUE(NavigateToURL(
      shell(), ssl_server()->GetURL("a.test", "/cross-origin-isolated.html")));
  RenderFrameHostImpl* page_rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  auto page_lock =
      ProcessLock::FromSiteInfo(page_rfh->GetSiteInstance()->GetSiteInfo());
  EXPECT_TRUE(page_lock.GetWebExposedIsolationInfo().is_isolated());
  EXPECT_GT(page_rfh->GetWebExposedIsolationLevel(),
            WebExposedIsolationLevel::kNotIsolated);

  // Create a shared worker from the cross-origin-isolated page:

  // COEP:unsafe-none
  //
  // With CoepForSharedWorker: the worker's COEP policy is laxer than its
  // creator, it is blocked as a result. It can't communicate with the document,
  // outside of the worker.onerror message.
  // Without CoepForSharedWorker: the worker isn't blocked, but it should at
  // least not be loaded in the cross-origin isolated process.
  EXPECT_EQ("Worker connected.", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker =
        new SharedWorker("/workers/messageport_worker.js");
      worker.onerror = (e) => resolve("Worker blocked.");
      worker.port.onmessage = (e) => resolve(e.data);
    })
  )"));
  auto* host = GetSharedWorkerHost(
      ssl_server()->GetURL("a.test", "/workers/messageport_worker.js"));
  EXPECT_TRUE(host);
  RenderProcessHost* worker_rph = host->GetProcessHost();
  EXPECT_NE(worker_rph, page_rfh->GetProcess());
  auto worker_lock =
      ProcessLock::FromSiteInfo(host->site_instance()->GetSiteInfo());
  EXPECT_FALSE(worker_lock.GetWebExposedIsolationInfo().is_isolated());

  // COEP:credentialless
  EXPECT_EQ("Worker connected.", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker =
        new SharedWorker("/workers/messageport_worker_coep_credentialless.js");
      worker.onerror = (e) => resolve("Worker blocked.");
      worker.port.onmessage = (e) => resolve(e.data);
    })
  )"));
  auto* host_credentialless = GetSharedWorkerHost(ssl_server()->GetURL(
      "a.test", "/workers/messageport_worker_coep_credentialless.js"));
  EXPECT_TRUE(host_credentialless);
  RenderProcessHost* worker_rph_credentialless =
      host_credentialless->GetProcessHost();
  EXPECT_NE(worker_rph_credentialless, page_rfh->GetProcess());
  auto worker_lock_credentialless = ProcessLock::FromSiteInfo(
      host_credentialless->site_instance()->GetSiteInfo());
  // Cross-origin isolation is not yet supported in COEP:credentialless
  // SharedWorker.
  EXPECT_FALSE(
      worker_lock_credentialless.GetWebExposedIsolationInfo().is_isolated());

  // COEP:require-corp
  EXPECT_EQ("Worker connected.", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker =
        new SharedWorker("/workers/messageport_worker_coep_require_corp.js");
      worker.onerror = (e) => resolve("Worker blocked.");
      worker.port.onmessage = (e) => resolve(e.data);
    })
  )"));
  auto* host_require_corp = GetSharedWorkerHost(ssl_server()->GetURL(
      "a.test", "/workers/messageport_worker_coep_require_corp.js"));
  RenderProcessHost* worker_rph_require_corp =
      host_require_corp->GetProcessHost();
  EXPECT_NE(worker_rph_require_corp, page_rfh->GetProcess());
  auto worker_lock_require_corp = ProcessLock::FromSiteInfo(
      host_require_corp->site_instance()->GetSiteInfo());
  // Cross-origin isolation is not yet supported in COEP:require-corp
  // SharedWorker.
  EXPECT_FALSE(
      worker_lock_require_corp.GetWebExposedIsolationInfo().is_isolated());
}

class SitePerProcessWorkerTest : public WorkerTest {
 public:
  SitePerProcessWorkerTest() {
    feature_list_.InitAndEnableFeature(
        blink::features::kIsolateSandboxedIframes);
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    WorkerTest::SetUpCommandLine(command_line);
    command_line->RemoveSwitch(switches::kDisableSiteIsolation);
#if BUILDFLAG(IS_ANDROID)
    command_line->RemoveSwitch(switches::kDisableSiteIsolationForPolicy);
#endif
    IsolateAllSitesForTesting(command_line);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verify that a cross-origin-isolated subframe locked to a `blob:null/`
// process whose opaque origin carries a cross-site precursor cannot allocate a
// `data:` SharedWorker in a process for that precursor site, while a
// legitimate non-opaque cross-origin-isolated creator on that site succeeds.
IN_PROC_BROWSER_TEST_F(
    SitePerProcessWorkerTest,
    CrossOriginIsolatedBlobNullCreatorCannotAllocatePrecursorWorker) {
  if (!SupportsSharedWorker()) {
    GTEST_SKIP();
  }
  ASSERT_TRUE(SiteIsolationPolicy::UseDedicatedProcessesForAllSites());
  ASSERT_TRUE(SiteIsolationPolicy::AreIsolatedSandboxedIframesEnabled(
      *shell()->web_contents()->GetBrowserContext()));

  class TestSharedWorkerClient : public blink::mojom::SharedWorkerClient {
   public:
    mojo::PendingRemote<blink::mojom::SharedWorkerClient>
    BindNewPipeAndPassRemote() {
      auto remote = receiver_.BindNewPipeAndPassRemote();
      receiver_.set_disconnect_handler(run_loop_.QuitClosure());
      return remote;
    }

    void WaitUntilFinished() { run_loop_.Run(); }
    bool created() const { return created_; }
    bool connected() const { return connected_; }
    bool script_load_failed() const { return script_load_failed_; }

    void OnCreated(blink::mojom::SharedWorkerCreationContextType) override {
      created_ = true;
    }
    void OnConnected(const std::vector<blink::mojom::WebFeature>&) override {
      connected_ = true;
      run_loop_.Quit();
    }
    void OnScriptLoadFailed(const std::string&) override {
      script_load_failed_ = true;
      run_loop_.Quit();
    }
    void OnReportException(
        blink::mojom::SharedWorkerExceptionDetailsPtr) override {}
    void OnFeatureUsed(blink::mojom::WebFeature) override {}

   private:
    base::RunLoop run_loop_;
    bool created_ = false;
    bool connected_ = false;
    bool script_load_failed_ = false;
    mojo::Receiver<blink::mojom::SharedWorkerClient> receiver_{this};
  };

  ASSERT_TRUE(NavigateToURL(
      shell(), ssl_server()->GetURL("a.test", "/cross-origin-isolated.html")));
  RenderFrameHostImpl* main_rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(main_rfh->GetSiteInstance()->IsCrossOriginIsolated());

  // 1. Load a sandboxed cross-origin subframe on `b.test` so its opaque origin
  // carries `b.test` as precursor.
  const GURL b_subframe_url = ssl_server()->GetURL(
      "b.test",
      "/set-header?Cross-Origin-Embedder-Policy: require-corp&"
      "Cross-Origin-Resource-Policy: cross-origin");
  const url::Origin b_origin = url::Origin::Create(b_subframe_url);
  ASSERT_TRUE(ExecJs(main_rfh, JsReplace(R"(
    new Promise(resolve => {
      const f = document.createElement('iframe');
      f.id = 'target_frame';
      f.sandbox = 'allow-scripts';
      f.src = $1;
      f.onload = resolve;
      document.body.appendChild(f);
    })
  )",
                                         b_subframe_url)));
  RenderFrameHostImpl* subframe =
      static_cast<RenderFrameHostImpl*>(ChildFrameAt(main_rfh, 0));
  ASSERT_TRUE(subframe);
  ASSERT_TRUE(subframe->GetSiteInstance()->GetSiteInfo().IsSandboxed());
  ASSERT_TRUE(subframe->GetStorageKey().origin().opaque());
  ASSERT_EQ(
      subframe->GetStorageKey().origin().GetTupleOrPrecursorTupleIfOpaque(),
      b_origin.GetTupleOrPrecursorTupleIfOpaque());

  // 2. Remove the iframe sandbox attribute and navigate the subframe to a
  // `blob:null/` document created by the opaque-origin subframe.
  ASSERT_TRUE(ExecJs(main_rfh, R"(
    document.getElementById('target_frame').removeAttribute('sandbox');
  )"));
  TestNavigationObserver blob_nav_observer(shell()->web_contents());
  ASSERT_TRUE(ExecJs(subframe, R"(
    const blob = new Blob(['<!doctype html>blob'], {type: 'text/html'});
    location.href = URL.createObjectURL(blob);
  )"));
  blob_nav_observer.Wait();

  RenderFrameHostImpl* blob_rfh =
      static_cast<RenderFrameHostImpl*>(ChildFrameAt(main_rfh, 0));
  ASSERT_TRUE(blob_rfh);
  ASSERT_TRUE(blob_rfh->GetSiteInstance()->IsCrossOriginIsolated());
  ASSERT_FALSE(blob_rfh->GetSiteInstance()->GetSiteInfo().IsSandboxed());
  ASSERT_TRUE(blob_rfh->GetProcess()
                  ->GetProcessLock()
                  .GetProcessLockURL()
                  .SchemeIsBlob());
  ASSERT_TRUE(blob_rfh->GetStorageKey().origin().opaque());
  ASSERT_EQ(
      blob_rfh->GetStorageKey().origin().GetTupleOrPrecursorTupleIfOpaque(),
      b_origin.GetTupleOrPrecursorTupleIfOpaque());
  auto* policy = ChildProcessSecurityPolicyImpl::GetInstance();
  ASSERT_TRUE(
      policy->CanAccessDataForOrigin(blob_rfh->GetProcess()->GetID().value(),
                                     blob_rfh->GetStorageKey().origin()));
  ASSERT_FALSE(
      policy->CanCommitNewOrigin(blob_rfh->GetProcess()->GetID(), b_origin));

  // 3. Send a SharedWorkerConnector.Connect request for a `data:` SharedWorker
  // from the `blob:null/` subframe and verify the browser rejects it before
  // allocating or adopting any new RenderProcessHost (including transiently).
  class ScopedProcessAllocationRecorder
      : public RenderProcessHostFactory,
        public SpareRenderProcessHostManager::Observer {
   public:
    ScopedProcessAllocationRecorder()
        : previous_factory_(RenderProcessHostImpl::
                                get_render_process_host_factory_for_testing()) {
      RenderProcessHostImpl::set_render_process_host_factory_for_testing(this);
      spare_observation_.Observe(&SpareRenderProcessHostManager::Get());
    }
    ~ScopedProcessAllocationRecorder() override {
      RenderProcessHostImpl::set_render_process_host_factory_for_testing(
          previous_factory_);
    }

    void CleanupSpares() {
      ignoring_spare_cleanup_ = true;
      SpareRenderProcessHostManager::Get().CleanupSparesForTesting();
      ignoring_spare_cleanup_ = false;
    }

    RenderProcessHost* CreateRenderProcessHost(
        BrowserContext* browser_context,
        SiteInstance* site_instance) override {
      if (site_instance) {
        ++allocated_or_adopted_count_;
      }
      RenderProcessHostImpl::set_render_process_host_factory_for_testing(
          previous_factory_);
      RenderProcessHost* host =
          site_instance
              ? RenderProcessHostImpl::CreateRenderProcessHostForTesting(
                    browser_context,
                    static_cast<SiteInstanceImpl*>(site_instance))
              : RenderProcessHostImpl::CreateSpareRenderProcessHost(
                    browser_context, nullptr);
      RenderProcessHostImpl::set_render_process_host_factory_for_testing(this);
      return host;
    }

    void OnSpareRenderProcessHostRemoved(RenderProcessHost* host) override {
      if (!ignoring_spare_cleanup_) {
        ++allocated_or_adopted_count_;
      }
    }

    size_t allocated_or_adopted_count() const {
      return allocated_or_adopted_count_;
    }

   private:
    raw_ptr<RenderProcessHostFactory> previous_factory_ = nullptr;
    base::ScopedObservation<SpareRenderProcessHostManager,
                            SpareRenderProcessHostManager::Observer>
        spare_observation_{this};
    bool ignoring_spare_cleanup_ = false;
    size_t allocated_or_adopted_count_ = 0;
  };
  ScopedProcessAllocationRecorder allocation_recorder;
  allocation_recorder.CleanupSpares();
  ASSERT_TRUE(SpareRenderProcessHostManager::Get().GetSpareIds().empty());

  const GURL data_worker_url(
      "data:text/javascript,onconnect=e=>e.ports[0].postMessage('ready');");
  auto options = blink::mojom::WorkerOptions::New();
  options->name = "blob-null-precursor-worker";
  auto policies = blink::mojom::PolicyContainerPolicies::New();
  policies->referrer_policy = network::mojom::ReferrerPolicy::kDefault;
  auto info = blink::mojom::SharedWorkerInfo::New(
      data_worker_url, std::move(options),
      std::vector<network::mojom::ContentSecurityPolicyPtr>(),
      blink::mojom::FetchClientSettingsObject::New(
          std::move(policies), GURL(),
          blink::mojom::InsecureRequestsPolicy::kDoNotUpgrade),
      /*outside_settings_reporter=*/mojo::NullRemote(),
      blink::mojom::SharedWorkerSameSiteCookies::kNone,
      /*extended_lifetime=*/false, network::PermissionsPolicyFeaturesBitset());

  mojo::Remote<blink::mojom::SharedWorkerConnector> connector;
  SharedWorkerConnectorImpl::Create(*blob_rfh,
                                    connector.BindNewPipeAndPassReceiver());
  TestSharedWorkerClient client;
  blink::MessagePortDescriptorPair pipe;
  connector->Connect(std::move(info), client.BindNewPipeAndPassRemote(),
                     blink::mojom::SharedWorkerCreationContextType::kSecure,
                     pipe.TakePort1(), mojo::NullRemote());
  client.WaitUntilFinished();

  EXPECT_TRUE(client.script_load_failed());
  EXPECT_FALSE(client.created());
  EXPECT_FALSE(client.connected());
  EXPECT_TRUE(blob_rfh->IsRenderFrameLive());
  EXPECT_EQ(allocation_recorder.allocated_or_adopted_count(), 0u);
  for (RenderProcessHost::iterator it(RenderProcessHost::AllHostsIterator());
       !it.IsAtEnd(); it.Advance()) {
    EXPECT_FALSE(CanWorkerProcessHostOrigin(it.GetCurrentValue(), b_origin));
  }

  // 4. Positive control: a legitimate non-opaque cross-origin-isolated page on
  // `b.test` creates a `data:` SharedWorker in a non-COI process locked to
  // `b.test` (and exercises `allocation_recorder` to confirm it is active).
  Shell* b_shell = CreateBrowser();
  ASSERT_TRUE(NavigateToURL(
      b_shell, ssl_server()->GetURL("b.test", "/cross-origin-isolated.html")));
  RenderFrameHostImpl* b_rfh = static_cast<RenderFrameHostImpl*>(
      b_shell->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(b_rfh->GetSiteInstance()->IsCrossOriginIsolated());

  allocation_recorder.CleanupSpares();
  ASSERT_TRUE(SpareRenderProcessHostManager::Get().GetSpareIds().empty());
  const size_t count_before_control_worker =
      allocation_recorder.allocated_or_adopted_count();

  EXPECT_EQ("ready", EvalJs(b_rfh, JsReplace(R"(
    new Promise((resolve, reject) => {
      window.controlWorker = new SharedWorker($1, 'b-control-data-worker');
      window.controlWorker.onerror = () => reject(new Error('worker error'));
      window.controlWorker.port.onmessage = e => resolve(e.data);
    })
  )",
                                             data_worker_url)));
  SharedWorkerHost* b_host = GetSharedWorkerHostForOrigin(
      data_worker_url, "b-control-data-worker", b_origin);
  ASSERT_TRUE(b_host);
  EXPECT_FALSE(b_host->site_instance()->IsCrossOriginIsolated());
  EXPECT_NE(b_host->GetProcessHost(), b_rfh->GetProcess());
  EXPECT_TRUE(CanWorkerProcessHostOrigin(b_host->GetProcessHost(), b_origin));
  EXPECT_GT(allocation_recorder.allocated_or_adopted_count(),
            count_before_control_worker);
}

// Create a SharedWorker from a COEP:credentialless document.
IN_PROC_BROWSER_TEST_F(WorkerTest, SharedWorkerInCOEPCredentiallessDocument) {
  if (!SupportsSharedWorker())
    return;

  // Navigate to a page living in an isolated process.
  EXPECT_TRUE(NavigateToURL(
      shell(), ssl_server()->GetURL(
                   "a.test", "/cross-origin-isolated-credentialless.html")));
  RenderFrameHostImpl* page_rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  auto page_lock =
      ProcessLock::FromSiteInfo(page_rfh->GetSiteInstance()->GetSiteInfo());
  EXPECT_TRUE(page_lock.GetWebExposedIsolationInfo().is_isolated());

  // Create a SharedWorker from the cross-origin-isolated page.

  // COEP:unsafe-none
  //
  // With CoepForSharedWorker: the worker's COEP policy is laxer than its
  // creator, it is blocked as a result. It can't communicate with the document,
  // outside of the worker.onerror message.
  // Without CoepForSharedWorker: the worker isn't blocked, but it should at
  // least not be loaded in the cross-origin isolated process.
  EXPECT_EQ("Worker connected.", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker =
        new SharedWorker("/workers/messageport_worker.js");
      worker.onerror = (e) => resolve("Worker blocked.");
      worker.port.onmessage = (e) => resolve(e.data);
    })
  )"));
  auto* host = GetSharedWorkerHost(
      ssl_server()->GetURL("a.test", "/workers/messageport_worker.js"));
  EXPECT_TRUE(host);
  RenderProcessHost* worker_rph = host->GetProcessHost();
  EXPECT_NE(worker_rph, page_rfh->GetProcess());
  auto worker_lock =
      ProcessLock::FromSiteInfo(host->site_instance()->GetSiteInfo());
  EXPECT_FALSE(worker_lock.GetWebExposedIsolationInfo().is_isolated());

  // COEP:credentialless
  EXPECT_EQ("Worker connected.", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker =
        new SharedWorker("/workers/messageport_worker_coep_credentialless.js");
      worker.onerror = (e) => resolve("Worker blocked.");
      worker.port.onmessage = (e) => resolve(e.data);
    })
  )"));
  auto* host_credentialless = GetSharedWorkerHost(ssl_server()->GetURL(
      "a.test", "/workers/messageport_worker_coep_credentialless.js"));
  EXPECT_TRUE(host_credentialless);
  RenderProcessHost* worker_rph_credentialless =
      host_credentialless->GetProcessHost();
  EXPECT_NE(worker_rph_credentialless, page_rfh->GetProcess());
  auto worker_lock_credentialless = ProcessLock::FromSiteInfo(
      host_credentialless->site_instance()->GetSiteInfo());
  // Cross-origin isolation is not yet supported in COEP:credentialless
  // SharedWorker.
  EXPECT_FALSE(
      worker_lock_credentialless.GetWebExposedIsolationInfo().is_isolated());

  // COEP:require-corp
  EXPECT_EQ("Worker connected.", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker =
        new SharedWorker("/workers/messageport_worker_coep_require_corp.js");
      worker.onerror = (e) => resolve("Worker blocked.");
      worker.port.onmessage = (e) => resolve(e.data);
    })
  )"));
  auto* host_require_corp = GetSharedWorkerHost(ssl_server()->GetURL(
      "a.test", "/workers/messageport_worker_coep_require_corp.js"));
  RenderProcessHost* worker_rph_require_corp =
      host_require_corp->GetProcessHost();
  EXPECT_NE(worker_rph_require_corp, page_rfh->GetProcess());
  auto worker_lock_require_corp = ProcessLock::FromSiteInfo(
      host_require_corp->site_instance()->GetSiteInfo());
  // Cross-origin isolation is not yet supported in COEP:require-corp
  // SharedWorker.
  EXPECT_FALSE(
      worker_lock_require_corp.GetWebExposedIsolationInfo().is_isolated());
}

// http://crbug.com/96435
IN_PROC_BROWSER_TEST_F(WorkerTest, MultipleSharedWorkers) {
  if (!SupportsSharedWorker())
    return;

  RunTest(GetTestURL("multi_worker.html", "shared=true"));
}

// Incognito windows should not share workers with non-incognito windows
// http://crbug.com/30021
IN_PROC_BROWSER_TEST_F(WorkerTest, IncognitoSharedWorkers) {
  if (!SupportsSharedWorker())
    return;

  // Load a non-incognito tab and have it create a shared worker
  RunTest(ssl_server()->GetURL("a.test", "/workers/incognito_worker.html"));

  // Incognito worker should not share with non-incognito
  RunTest(CreateOffTheRecordBrowser(),
          ssl_server()->GetURL("a.test", "/workers/incognito_worker.html"));
}

// Make sure that auth dialog is displayed from worker context.
// http://crbug.com/33344
IN_PROC_BROWSER_TEST_F(WorkerTest, WorkerHttpAuth) {
  GURL url = ssl_server()->GetURL("a.test", "/workers/worker_auth.html");

  NavigateAndWaitForAuth(url);
}

// Tests that TLS client auth prompts for normal workers's importScripts.
IN_PROC_BROWSER_TEST_F(WorkerTest, WorkerTlsClientAuthImportScripts) {
  // Launch HTTPS server.
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  net::SSLServerConfig ssl_config;
  ssl_config.client_cert_type =
      net::SSLServerConfig::ClientCertType::REQUIRE_CLIENT_CERT;
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_OK, ssl_config);
  ASSERT_TRUE(https_server.Start());

  RunTest(GetTestURL(
      "worker_tls_client_auth.html",
      "test=import&url=" +
          base::EscapeQueryParamValue(https_server.GetURL("/").spec(), true)));
  EXPECT_EQ(1, select_certificate_count());
}

// Tests that TLS client auth prompts for normal workers's fetch() call.
IN_PROC_BROWSER_TEST_F(WorkerTest, WorkerTlsClientAuthFetch) {
  // Launch HTTPS server.
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  net::SSLServerConfig ssl_config;
  ssl_config.client_cert_type =
      net::SSLServerConfig::ClientCertType::REQUIRE_CLIENT_CERT;
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_OK, ssl_config);
  ASSERT_TRUE(https_server.Start());

  RunTest(GetTestURL(
      "worker_tls_client_auth.html",
      "test=fetch&url=" +
          base::EscapeQueryParamValue(https_server.GetURL("/").spec(), true)));
  EXPECT_EQ(1, select_certificate_count());
}

// Tests that TLS client auth does not prompt for a shared worker; shared
// workers are not associated with a WebContents.
IN_PROC_BROWSER_TEST_F(WorkerTest, SharedWorkerTlsClientAuthImportScripts) {
  if (!SupportsSharedWorker())
    return;

  // Launch HTTPS server.
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  net::SSLServerConfig ssl_config;
  ssl_config.client_cert_type =
      net::SSLServerConfig::ClientCertType::REQUIRE_CLIENT_CERT;
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_OK, ssl_config);
  ASSERT_TRUE(https_server.Start());

  RunTest(GetTestURL(
      "worker_tls_client_auth.html",
      "test=import&shared=true&url=" +
          base::EscapeQueryParamValue(https_server.GetURL("/").spec(), true)));
  EXPECT_EQ(0, select_certificate_count());
}

IN_PROC_BROWSER_TEST_F(WorkerTest, WebSocketSharedWorker) {
  if (!SupportsSharedWorker())
    return;

  // Launch WebSocket server.
  net::EmbeddedTestServer ws_server(net::EmbeddedTestServer::TYPE_HTTP);
  net::test_server::InstallDefaultWebSocketHandlers(&ws_server);
  // Needed to add the file handler.
  ws_server.AddDefaultHandlers(GetTestDataFilePath());
  ASSERT_TRUE(ws_server.Start());

  // Run test.
  Shell* window = shell();
  const std::u16string expected_title = u"OK";
  TitleWatcher title_watcher(window->web_contents(), expected_title);
  EXPECT_TRUE(NavigateToURL(
      window, ws_server.GetURL("/workers/websocket_shared_worker.html")));
  std::u16string final_title = title_watcher.WaitAndGetTitle();
  EXPECT_EQ(expected_title, final_title);
}

IN_PROC_BROWSER_TEST_F(WorkerTest, PassMessagePortToSharedWorker) {
  if (!SupportsSharedWorker())
    return;

  RunTest(GetTestURL("pass_messageport_to_sharedworker.html", ""));
}

IN_PROC_BROWSER_TEST_F(WorkerTest,
                       PassMessagePortToSharedWorkerDontWaitForConnect) {
  if (!SupportsSharedWorker())
    return;

  RunTest(GetTestURL(
      "pass_messageport_to_sharedworker_dont_wait_for_connect.html", ""));
}

// Tests the value of |request_initiator| for shared worker resources.
IN_PROC_BROWSER_TEST_F(WorkerTest,
                       VerifyInitiatorAndSameSiteCookiesSharedWorker) {
  if (!SupportsSharedWorker())
    return;

  const GURL start_url(ssl_server()->GetURL("b.test", "/frame_tree/top.html"));
  EXPECT_TRUE(NavigateToURL(shell(), start_url));

  // To make things tricky about |top_frame_origin|, this test navigates to
  // a page on |ssl_server()| which has a cross-origin iframe that registers the
  // worker.
  std::string cross_site_domain("a.test");
  const GURL test_url(ssl_server()->GetURL(
      cross_site_domain, "/workers/simple_shared_worker.html"));

  // There are three requests to test:
  // 1) The request for the worker itself ("worker.js")
  // 2) importScripts("empty.js") from the worker
  // 3) fetch("empty.html") from the worker
  const GURL worker_url(
      ssl_server()->GetURL(cross_site_domain, "/workers/worker.js"));
  const GURL script_url(
      ssl_server()->GetURL(cross_site_domain, "/workers/empty.js"));
  const GURL resource_url(
      ssl_server()->GetURL(cross_site_domain, "/workers/empty.html"));

  // Set a cookie for verifying which requests send SameSite cookies.
  SetSameSiteLaxCookie(cross_site_domain);

  std::set<GURL> expected_request_urls = {worker_url, script_url, resource_url};
  const url::Origin expected_origin =
      url::Origin::Create(worker_url.DeprecatedGetOriginAsURL());

  base::RunLoop waiter;
  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        auto it = expected_request_urls.find(params->url_request.url);
        if (it != expected_request_urls.end()) {
          EXPECT_TRUE(params->url_request.request_initiator.has_value());
          EXPECT_EQ(expected_origin,
                    params->url_request.request_initiator.value());
          expected_request_urls.erase(it);
        }
        if (expected_request_urls.empty())
          waiter.Quit();
        return false;
      }));

  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  EXPECT_TRUE(NavigateToURLFromRenderer(root->child_at(0), test_url));
  waiter.Run();

  // Check cookies sent with each request to "a.test".
  // Neither the frame nor the SharedWorker should get SameSite cookies.
  EXPECT_EQ(kNoCookie, GetReceivedCookie(test_url.GetPath()));
  EXPECT_EQ(kNoCookie, GetReceivedCookie(worker_url.GetPath()));
  EXPECT_EQ(kNoCookie, GetReceivedCookie(script_url.GetPath()));
  EXPECT_EQ(kNoCookie, GetReceivedCookie(resource_url.GetPath()));
}

// Test that an "a.test" worker sends "a.test" SameSite cookies, both when
// requesting the worker script and when fetching other resources.
IN_PROC_BROWSER_TEST_F(WorkerTest, WorkerSameSiteCookies1) {
  SetSameSiteLaxCookie("a.test");
  ASSERT_TRUE(NavigateToURL(
      shell(),
      ssl_server()->GetURL(
          "a.test",
          "/workers/create_worker.html?worker_url=fetch_from_worker.js")));
  EXPECT_EQ(kSameSiteLaxCookie,
            EvalJs(shell()->web_contents(),
                   "worker.postMessage({url: '/echoheader?Cookie'}); "
                   "waitForMessage();"));
  EXPECT_EQ(kSameSiteLaxCookie,
            GetReceivedCookie(
                "/workers/create_worker.html?worker_url=fetch_from_worker.js"));
  EXPECT_EQ(kSameSiteLaxCookie,
            GetReceivedCookie("/workers/fetch_from_worker.js"));
  EXPECT_EQ(kSameSiteLaxCookie, GetReceivedCookie("/echoheader?Cookie"));
}

// Test that a "b.test" worker does not send "a.test" SameSite cookies when
// fetching resources.
IN_PROC_BROWSER_TEST_F(WorkerTest, WorkerSameSiteCookies2) {
  SetSameSiteLaxCookie("a.test");
  ASSERT_TRUE(NavigateToURL(
      shell(),
      ssl_server()->GetURL(
          "b.test",
          "/workers/create_worker.html?worker_url=fetch_from_worker.js")));
  EXPECT_EQ(kNoCookie,
            EvalJs(shell()->web_contents(),
                   JsReplace("worker.postMessage({url: $1}); waitForMessage();",
                             ssl_server()
                                 ->GetURL("a.test", "/echoheader?Cookie")
                                 .spec()
                                 .c_str())));
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/echoheader?Cookie"));
}

// Test that an "a.test" nested worker sends "a.test" SameSite cookies, both
// when requesting the worker script and when fetching other resources.
IN_PROC_BROWSER_TEST_F(WorkerTest, NestedWorkerSameSiteCookies) {
  SetSameSiteLaxCookie("a.test");
  ASSERT_TRUE(NavigateToURL(
      shell(),
      ssl_server()->GetURL(
          "a.test",
          "/workers/"
          "create_worker.html?worker_url=fetch_from_nested_worker.js")));
  EXPECT_EQ(kSameSiteLaxCookie,
            EvalJs(shell()->web_contents(),
                   "worker.postMessage({url: '/echoheader?Cookie'}); "
                   "waitForMessage();"));
  EXPECT_EQ(kSameSiteLaxCookie,
            GetReceivedCookie(
                "/workers/"
                "create_worker.html?worker_url=fetch_from_nested_worker.js"));
  EXPECT_EQ(kSameSiteLaxCookie,
            GetReceivedCookie("/workers/fetch_from_nested_worker.js"));
  EXPECT_EQ(kSameSiteLaxCookie,
            GetReceivedCookie("/workers/fetch_from_worker.js"));
  EXPECT_EQ(kSameSiteLaxCookie, GetReceivedCookie("/echoheader?Cookie"));
}

// Test that an "a.test" iframe in a "b.test" frame does not send same-site
// cookies when requesting an "a.test" worker or when that worker requests
// "a.test" resources.
IN_PROC_BROWSER_TEST_F(WorkerTest,
                       CrossOriginIframeWorkerDoesNotSendSameSiteCookies1) {
  SetSameSiteLaxCookie("a.test");

  ASSERT_TRUE(NavigateToURL(
      shell(), ssl_server()->GetURL("b.test", "/workers/frame_factory.html")));

  content::TestNavigationObserver navigation_observer(
      shell()->web_contents(), /*number_of_navigations*/ 1);

  const char kSubframeName[] = "foo";
  EvalJsResult result = EvalJs(
      shell()->web_contents()->GetPrimaryMainFrame(),
      JsReplace(
          "createFrame($1, $2)",
          ssl_server()
              ->GetURL(
                  "a.test",
                  "/workers/create_worker.html?worker_url=fetch_from_worker.js")
              .spec()
              .c_str(),
          kSubframeName));
  ASSERT_TRUE(result.is_ok());
  navigation_observer.Wait();

  RenderFrameHost* subframe_rfh = FrameMatchingPredicate(
      shell()->web_contents()->GetPrimaryPage(),
      base::BindRepeating(&FrameMatchesName, kSubframeName));
  ASSERT_TRUE(subframe_rfh);
  EXPECT_EQ(kNoCookie,
            EvalJs(subframe_rfh,
                   "worker.postMessage({url: '/echoheader?Cookie'}); "
                   "waitForMessage();"));
  EXPECT_EQ(kNoCookie,
            GetReceivedCookie(
                "/workers/create_worker.html?worker_url=fetch_from_worker.js"));
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/workers/fetch_from_worker.js"));
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/echoheader?Cookie"));
}

// Test that an "b.test" iframe in a "a.test" frame does not send same-site
// cookies when its "b.test" worker requests "a.test" resources.
IN_PROC_BROWSER_TEST_F(WorkerTest,
                       CrossOriginIframeWorkerDoesNotSendSameSiteCookies2) {
  SetSameSiteLaxCookie("a.test");

  ASSERT_TRUE(NavigateToURL(
      shell(), ssl_server()->GetURL("a.test", "/workers/frame_factory.html")));

  content::TestNavigationObserver navigation_observer(
      shell()->web_contents(), /*number_of_navigations*/ 1);

  const char kSubframeName[] = "foo";
  EvalJsResult result = EvalJs(
      shell()->web_contents()->GetPrimaryMainFrame(),
      JsReplace(
          "createFrame($1, $2)",
          ssl_server()
              ->GetURL(
                  "b.test",
                  "/workers/create_worker.html?worker_url=fetch_from_worker.js")
              .spec()
              .c_str(),
          kSubframeName));
  ASSERT_TRUE(result.is_ok());
  navigation_observer.Wait();

  RenderFrameHost* subframe_rfh = FrameMatchingPredicate(
      shell()->web_contents()->GetPrimaryPage(),
      base::BindRepeating(&FrameMatchesName, kSubframeName));
  ASSERT_TRUE(subframe_rfh);
  EXPECT_EQ(kNoCookie,
            EvalJs(subframe_rfh,
                   JsReplace("worker.postMessage({url: $1}); waitForMessage();",
                             ssl_server()
                                 ->GetURL("a.test", "/echoheader?Cookie")
                                 .spec()
                                 .c_str())));
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/echoheader?Cookie"));
}

class WorkerFromCredentiallessIframeNikBrowserTest : public WorkerTest {
 public:
  WorkerFromCredentiallessIframeNikBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        net::features::kPartitionConnectionsByNetworkIsolationKey);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Enable parsing the iframe 'credentialless' attribute.
    command_line->AppendSwitch(switches::kEnableBlinkTestFeatures);
    WorkerTest::SetUpCommandLine(command_line);
  }

  void SetUpOnMainThread() override {
    connection_tracker_ = std::make_unique<net::test_server::ConnectionTracker>(
        embedded_test_server());
    ASSERT_TRUE(embedded_test_server()->Start());
    WorkerTest::SetUpOnMainThread();
  }

  void ResetNetworkState() {
    auto* network_context = shell()
                                ->web_contents()
                                ->GetBrowserContext()
                                ->GetDefaultStoragePartition()
                                ->GetNetworkContext();
    base::RunLoop close_all_connections_loop;
    network_context->CloseAllConnections(
        close_all_connections_loop.QuitClosure());
    close_all_connections_loop.Run();

    connection_tracker_->ResetCounts();
  }

 protected:
  std::unique_ptr<net::test_server::ConnectionTracker> connection_tracker_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(WorkerFromCredentiallessIframeNikBrowserTest,
                       SharedWorkerRequestIsDoneWithPartitionedNetworkState) {
  if (!SupportsSharedWorker())
    return;

  GURL main_url = embedded_test_server()->GetURL("/title1.html");

  for (bool credentialless : {false, true}) {
    SCOPED_TRACE(credentialless ? "credentialless iframe" : "normal iframe");
    EXPECT_TRUE(NavigateToURL(shell(), main_url));

    RenderFrameHostImpl* main_rfh = static_cast<RenderFrameHostImpl*>(
        shell()->web_contents()->GetPrimaryMainFrame());

    // Create an iframe.
    EXPECT_TRUE(ExecJs(main_rfh,
                       JsReplace("let child = document.createElement('iframe');"
                                 "child.src = $1;"
                                 "child.credentialless = $2;"
                                 "document.body.appendChild(child);",
                                 main_url, credentialless)));
    WaitForLoadStop(shell()->web_contents());
    EXPECT_EQ(1U, main_rfh->child_count());
    RenderFrameHostImpl* iframe = main_rfh->child_at(0)->current_frame_host();
    EXPECT_EQ(credentialless, iframe->IsCredentialless());
    EXPECT_EQ(credentialless, EvalJs(iframe, "window.credentialless"));
    ResetNetworkState();

    GURL worker_url = embedded_test_server()->GetURL("/workers/worker.js");

    // Preconnect a socket with the NetworkAnonymizationKey of the main frame.
    // TODO(crbug.com/447954811): pass the `network_restrictions_id` from the
    // caller.
    shell()
        ->web_contents()
        ->GetBrowserContext()
        ->GetDefaultStoragePartition()
        ->GetNetworkContext()
        ->PreconnectSockets(1, worker_url.DeprecatedGetOriginAsURL(),
                            network::mojom::CredentialsMode::kInclude,
                            main_rfh->GetIsolationInfoForSubresources()
                                .network_anonymization_key(),
                            network::GetTestNetworkRestrictionsId(),
                            net::MutableNetworkTrafficAnnotationTag(
                                TRAFFIC_ANNOTATION_FOR_TESTS),
                            std::nullopt, mojo::NullRemote());

    connection_tracker_->WaitForAcceptedConnections(1);
    EXPECT_EQ(1u, connection_tracker_->GetAcceptedSocketCount());
    EXPECT_EQ(0u, connection_tracker_->GetReadSocketCount());

    std::string start_worker = JsReplace("new SharedWorker($1);", worker_url);

    ExecuteScriptAsync(iframe, start_worker);
    connection_tracker_->WaitUntilConnectionRead();

    // The normal iframe should reuse the preconnected socket, the
    // credentialless iframe should open a new one.
    if (credentialless) {
      EXPECT_EQ(2u, connection_tracker_->GetAcceptedSocketCount());
    } else {
      EXPECT_EQ(1u, connection_tracker_->GetAcceptedSocketCount());
    }
    EXPECT_EQ(1u, connection_tracker_->GetReadSocketCount());
  }
}

// Test that an "a.test" frame starting a worker without any `sameSiteCookies`
// option sends SameSite cookies on the request.
IN_PROC_BROWSER_TEST_F(WorkerTest, SameSiteCookiesSharedWorkerSameDefault) {
  if (!SupportsSharedWorker()) {
    return;
  }
  SetSameSiteLaxCookie("a.test");
  ASSERT_TRUE(NavigateToURL(
      shell(), ssl_server()->GetURL("a.test", "/workers/simple.html")));
  EvalJsResult result =
      EvalJs(shell(), "new SharedWorker('/workers/worker.js');");
  ASSERT_TRUE(result.is_ok());
  EXPECT_EQ(kSameSiteLaxCookie, GetReceivedCookie("/workers/worker.js"));
  EXPECT_EQ(kSameSiteLaxCookie, GetReceivedCookie("/workers/empty.js"));
  EXPECT_EQ(kSameSiteLaxCookie, GetReceivedCookie("/workers/empty.html"));
}

// Test that an "a.test" frame starting a worker with `sameSiteCookies: 'none'`
// doesn't send SameSite cookies on the request.
IN_PROC_BROWSER_TEST_F(WorkerTest, SameSiteCookiesSharedWorkerSameNone) {
  if (!SupportsSharedWorker()) {
    return;
  }
  SetSameSiteLaxCookie("a.test");
  ASSERT_TRUE(NavigateToURL(
      shell(), ssl_server()->GetURL("a.test", "/workers/simple.html")));
  EvalJsResult result = EvalJs(
      shell(),
      "new SharedWorker('/workers/worker.js', {sameSiteCookies: 'none'});");
  ASSERT_TRUE(result.is_ok());
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/workers/worker.js"));
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/workers/empty.js"));
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/workers/empty.html"));
}

// Test that an "a.test" frame starting a worker with `sameSiteCookies: 'none'`
// sends SameSite cookies on the request.
IN_PROC_BROWSER_TEST_F(WorkerTest, SameSiteCookiesSharedWorkerSameAll) {
  if (!SupportsSharedWorker()) {
    return;
  }
  SetSameSiteLaxCookie("a.test");
  ASSERT_TRUE(NavigateToURL(
      shell(), ssl_server()->GetURL("a.test", "/workers/simple.html")));
  EvalJsResult result = EvalJs(
      shell(),
      "new SharedWorker('/workers/worker.js', {sameSiteCookies: 'all'});");
  ASSERT_TRUE(result.is_ok());
  EXPECT_EQ(kSameSiteLaxCookie, GetReceivedCookie("/workers/worker.js"));
  EXPECT_EQ(kSameSiteLaxCookie, GetReceivedCookie("/workers/empty.js"));
  EXPECT_EQ(kSameSiteLaxCookie, GetReceivedCookie("/workers/empty.html"));
}

// Test that an "a.test" iframe in a "b.test" frame starting a worker without
// any `sameSiteCookies` option doesn't send SameSite cookies on the request.
IN_PROC_BROWSER_TEST_F(WorkerTest, SameSiteCookiesSharedWorkerCrossDefault) {
  if (!SupportsSharedWorker()) {
    return;
  }
  SetSameSiteLaxCookie("a.test");
  ASSERT_TRUE(NavigateToURL(
      shell(), ssl_server()->GetURL("b.test", "/workers/frame_factory.html")));
  content::TestNavigationObserver navigation_observer(
      shell()->web_contents(), /*number_of_navigations*/ 1);
  const char kSubframeName[] = "foo";
  EvalJsResult frame_result = EvalJs(
      shell()->web_contents()->GetPrimaryMainFrame(),
      JsReplace(
          "createFrame($1, $2)",
          ssl_server()->GetURL("a.test", "/workers/simple.html").spec().c_str(),
          kSubframeName));
  ASSERT_TRUE(frame_result.is_ok());
  navigation_observer.Wait();
  RenderFrameHost* subframe_rfh = FrameMatchingPredicate(
      shell()->web_contents()->GetPrimaryPage(),
      base::BindRepeating(&FrameMatchesName, kSubframeName));
  ASSERT_TRUE(subframe_rfh);
  EvalJsResult worker_result =
      EvalJs(subframe_rfh, "new SharedWorker('/workers/worker.js');");
  ASSERT_TRUE(worker_result.is_ok());
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/workers/worker.js"));
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/workers/empty.js"));
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/workers/empty.html"));
}

// Test that an "a.test" iframe in a "b.test" frame starting a worker with
// `sameSiteCookies: 'none'` doesn't send SameSite cookies on the request.
IN_PROC_BROWSER_TEST_F(WorkerTest, SameSiteCookiesSharedWorkerCrossNone) {
  if (!SupportsSharedWorker()) {
    return;
  }
  SetSameSiteLaxCookie("a.test");
  ASSERT_TRUE(NavigateToURL(
      shell(), ssl_server()->GetURL("b.test", "/workers/frame_factory.html")));
  content::TestNavigationObserver navigation_observer(
      shell()->web_contents(), /*number_of_navigations*/ 1);
  const char kSubframeName[] = "foo";
  EvalJsResult frame_result = EvalJs(
      shell()->web_contents()->GetPrimaryMainFrame(),
      JsReplace(
          "createFrame($1, $2)",
          ssl_server()->GetURL("a.test", "/workers/simple.html").spec().c_str(),
          kSubframeName));
  ASSERT_TRUE(frame_result.is_ok());
  navigation_observer.Wait();
  RenderFrameHost* subframe_rfh = FrameMatchingPredicate(
      shell()->web_contents()->GetPrimaryPage(),
      base::BindRepeating(&FrameMatchesName, kSubframeName));
  ASSERT_TRUE(subframe_rfh);
  EvalJsResult worker_result = EvalJs(
      subframe_rfh,
      "new SharedWorker('/workers/worker.js', {sameSiteCookies: 'none'});");
  ASSERT_TRUE(worker_result.is_ok());
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/workers/worker.js"));
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/workers/empty.js"));
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/workers/empty.html"));
}

// Test that an "a.test" iframe in a "b.test" frame cannot set
// `sameSiteCookies: 'all'` option when starting a shared worker.
IN_PROC_BROWSER_TEST_F(WorkerTest, SameSiteCookiesSharedWorkerCrossAll) {
  if (!SupportsSharedWorker()) {
    return;
  }
  SetSameSiteLaxCookie("a.test");
  ASSERT_TRUE(NavigateToURL(
      shell(), ssl_server()->GetURL("b.test", "/workers/frame_factory.html")));
  content::TestNavigationObserver navigation_observer(
      shell()->web_contents(), /*number_of_navigations*/ 1);
  const char kSubframeName[] = "foo";
  EvalJsResult result_frame = EvalJs(
      shell()->web_contents()->GetPrimaryMainFrame(),
      JsReplace(
          "createFrame($1, $2)",
          ssl_server()->GetURL("a.test", "/workers/simple.html").spec().c_str(),
          kSubframeName));
  ASSERT_TRUE(result_frame.is_ok());
  navigation_observer.Wait();
  RenderFrameHost* subframe_rfh = FrameMatchingPredicate(
      shell()->web_contents()->GetPrimaryPage(),
      base::BindRepeating(&FrameMatchesName, kSubframeName));
  ASSERT_TRUE(subframe_rfh);
  EvalJsResult worker_result = EvalJs(
      subframe_rfh,
      "new SharedWorker('/workers/worker.js', {sameSiteCookies: 'all'});");
  ASSERT_FALSE(worker_result.is_ok());
}

// Test that an "a.test" iframe in a "b.test" frame starting a first-party
// shared worker via the Storage Access API (`handle.SharedWorker(...)`) sends
// "a.test"'s unpartitioned SameSite=None and cross-site-partition
// (AncestorChainBit::kCrossSite) SameSite=None; Partitioned cookies, rather
// than SameSite=Strict/Lax or first-party-partition
// (AncestorChainBit::kSameSite) cookies, on worker subresource requests.
IN_PROC_BROWSER_TEST_F(
    WorkerTest,
    StorageAccessSharedWorkerSubresourcesDoNotSendFirstPartyPartitionedCookies) {
  if (!SupportsSharedWorker()) {
    GTEST_SKIP() << "SharedWorker not supported";
  }
  BrowserContext* browser_context =
      shell()->web_contents()->GetBrowserContext();
  const GURL a_cookie_url = ssl_server()->GetURL("a.test", "/");
  ASSERT_TRUE(SetCookie(
      browser_context, a_cookie_url,
      base::StrCat({kSameSiteStrictCookie, "; SameSite=Strict; Secure"})));
  SetSameSiteLaxCookie("a.test");
  ASSERT_TRUE(SetCookie(
      browser_context, a_cookie_url,
      base::StrCat({kSameSiteNoneCookie, "; SameSite=None; Secure"})));
  SetPartitionedCookie("a.test", kFirstPartyPartitionedCookie,
                       net::CookiePartitionKey::AncestorChainBit::kSameSite);
  SetPartitionedCookie("a.test", kCrossSitePartitionedCookie,
                       net::CookiePartitionKey::AncestorChainBit::kCrossSite);

  const GURL top_url =
      ssl_server()->GetURL("b.test", "/workers/frame_factory.html");
  const GURL subframe_url =
      ssl_server()->GetURL("a.test", "/workers/simple.html");
  ASSERT_TRUE(NavigateToURL(shell(), top_url));
  content::TestNavigationObserver navigation_observer(
      shell()->web_contents(), /*expected_number_of_navigations=*/1);
  const char kSubframeName[] = "foo";
  EXPECT_TRUE(ExecJs(
      shell()->web_contents()->GetPrimaryMainFrame(),
      JsReplace("createFrame($1, $2)", subframe_url.spec(), kSubframeName)));
  navigation_observer.Wait();
  RenderFrameHost* subframe_rfh = FrameMatchingPredicate(
      shell()->web_contents()->GetPrimaryPage(),
      base::BindRepeating(&FrameMatchesName, kSubframeName));
  ASSERT_TRUE(subframe_rfh);

  base::test::TestFuture<PermissionControllerImpl::OverrideStatus> future;
  static_cast<PermissionControllerImpl*>(
      subframe_rfh->GetBrowserContext()->GetPermissionController())
      ->SetPermissionOverride(
          /*requesting_origin=*/url::Origin::Create(subframe_url),
          /*embedding_origin=*/url::Origin::Create(top_url),
          blink::PermissionType::STORAGE_ACCESS_GRANT,
          blink::mojom::PermissionStatus::GRANTED, future.GetCallback());
  ASSERT_EQ(future.Get(),
            PermissionControllerImpl::OverrideStatus::kOverrideSet);

  EXPECT_TRUE(ExecJs(subframe_rfh, R"(
    (async () => {
      const handle = await document.requestStorageAccess({SharedWorker: true});
      handle.SharedWorker('/workers/worker.js');
    })()
  )"));
  const std::string expected_cookies = base::JoinString(
      {kSameSiteNoneCookie, kCrossSitePartitionedCookie}, "; ");
  EXPECT_EQ(expected_cookies, GetReceivedCookie("/workers/worker.js"));
  EXPECT_EQ(expected_cookies, GetReceivedCookie("/workers/empty.js"));
  EXPECT_EQ(expected_cookies, GetReceivedCookie("/workers/empty.html"));
}

// Verify a CSP-sandboxed worker created from a cross-site frame with an active
// Storage Access API grant has it's storage access status cleared.
IN_PROC_BROWSER_TEST_F(
    WorkerTest,
    CSPSandboxedStorageAccessWorkersClearStorageAccessStatus) {
  // Set an unpartitioned `SameSite=None` cookie on `a.test` and block
  // third-party cookies so a cross-site `a.test` iframe can only send that
  // cookie when Storage Access API (`kAccessViaAPI`) is active.
  BrowserContext* context = shell()->web_contents()->GetBrowserContext();
  ASSERT_TRUE(SetCookie(
      context, ssl_server()->GetURL("a.test", "/"),
      base::StrCat({kSameSiteNoneCookie, "; SameSite=None; Secure"})));
  StoragePartition* partition = context->GetDefaultStoragePartition();
  partition->GetCookieManagerForBrowserProcess()->BlockThirdPartyCookies(true);
  partition->FlushNetworkInterfaceForTesting();

  // Navigate the top-level page to `b.test`, embed a cross-site `a.test`
  // iframe, and grant `STORAGE_ACCESS_GRANT` permission to `(a.test, b.test)`.
  const GURL top_url = ssl_server()->GetURL("b.test", "/title1.html");
  const GURL subframe_url =
      ssl_server()->GetURL("a.test", "/workers/simple.html");
  ASSERT_TRUE(NavigateToURL(shell(), top_url));
  RenderFrameHost* main_rfh = shell()->web_contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(ExecJs(main_rfh, JsReplace(R"(
    new Promise(resolve => {
      const f = document.createElement('iframe');
      f.src = $1;
      f.onload = resolve;
      document.body.appendChild(f);
    })
  )",
                                         subframe_url)));
  RenderFrameHost* subframe_rfh = ChildFrameAt(main_rfh, 0);
  ASSERT_TRUE(subframe_rfh);
  GrantPermission(subframe_url, top_url,
                  blink::PermissionType::STORAGE_ACCESS_GRANT);

  // Monitor the subresource requests made by the workers.
  const GURL sandboxed_mod_url =
      ssl_server()->GetURL("a.test", "/workers/empty.js?saa-sandboxed");
  const GURL same_origin_mod_url =
      ssl_server()->GetURL("a.test", "/workers/empty.js?saa-allow-same-origin");
  const GURL sw_sub_url =
      ssl_server()->GetURL("a.test", "/workers/empty.js?sw-saa-sandboxed");
  URLLoaderMonitor monitor(
      {sandboxed_mod_url, same_origin_mod_url, sw_sub_url});

  // Activate Storage Access in the `a.test` iframe and start two
  // DedicatedWorkers: one with `CSP: sandbox allow-scripts` (opaque origin) and
  // one with `CSP: sandbox allow-scripts allow-same-origin`.
  EXPECT_EQ("done", EvalJs(subframe_rfh, R"(
    (async () => {
      await document.requestStorageAccess();
      const runMod = url => new Promise((resolve, reject) => {
        const w = new Worker(url, {type: 'module'});
        w.onmessage = e => resolve(e.data);
        w.onerror = () => reject('module-worker-error');
      });
      await runMod('/workers/csp_sandbox_module_worker.js?saa-sandboxed');
      return await runMod(
          '/workers/csp_sandbox_module_worker.js?saa-allow-same-origin');
    })()
  )"));

  // Without `allow-same-origin`, the worker's fetch must clear storage access
  // status to `kNone` and withhold the `a.test` cookie.
  std::optional<network::ResourceRequest> sandboxed_req =
      monitor.GetRequestInfo(sandboxed_mod_url);
  ASSERT_TRUE(sandboxed_req.has_value());
  EXPECT_EQ(net::StorageAccessApiStatus::kNone,
            sandboxed_req->storage_access_api_status);
  EXPECT_EQ(kNoCookie, GetReceivedCookie("/workers/empty.js?saa-sandboxed"));

  // With `allow-same-origin`, the worker retains `kAccessViaAPI` and sends the
  // unpartitioned `SameSite=None` cookie.
  std::optional<network::ResourceRequest> same_origin_req =
      monitor.GetRequestInfo(same_origin_mod_url);
  ASSERT_TRUE(same_origin_req.has_value());
  EXPECT_EQ(net::StorageAccessApiStatus::kAccessViaAPI,
            same_origin_req->storage_access_api_status);
  EXPECT_EQ(kSameSiteNoneCookie,
            GetReceivedCookie("/workers/empty.js?saa-allow-same-origin"));

  // SharedWorker subresource requests also clear storage access status to
  // `kNone`.
  if (SupportsSharedWorker()) {
    ASSERT_TRUE(EvalJs(subframe_rfh, JsReplace(R"(
      (async () => {
        const handle =
            await document.requestStorageAccess({SharedWorker: true});
        return await new Promise((resolve, reject) => {
          const sw = handle.SharedWorker('/workers/csp_sandbox_worker.js');
          sw.port.onmessage = e => resolve(e.data);
          sw.onerror = () => reject('shared-worker-error');
          sw.port.postMessage({fetchUrl: $1, checkBlobFetch: false});
        });
      })()
    )",
                                               sw_sub_url))
                    .TakeValue()
                    .is_dict());
    std::optional<network::ResourceRequest> sw_req =
        monitor.GetRequestInfo(sw_sub_url);
    ASSERT_TRUE(sw_req.has_value());
    EXPECT_EQ(sw_req->storage_access_api_status,
              net::StorageAccessApiStatus::kNone);
    EXPECT_EQ(GetReceivedCookie("/workers/empty.js?sw-saa-sandboxed"),
              kNoCookie);
  }
}

// Verify that CSP-sandboxed DedicatedWorkers use an opaque origin and
// cross-site cookie semantics unless `allow-same-origin` is specified.
IN_PROC_BROWSER_TEST_F(WorkerTest,
                       CSPSandboxedDedicatedWorkerWebSocketAndSubresources) {
  // Populate `a.test` with cookies and then navigate to it.
  SetAllCookiesForHost("a.test");
  const GURL page_url = ssl_server()->GetURL("a.test", "/workers/simple.html");
  ASSERT_TRUE(NavigateToURL(shell(), page_url));
  const GURL ws_url = net::test_server::ToWebSocketUrl(
      ssl_server()->GetURL("a.test", "/echo-request-headers"));

  // 1. HTTPS classic DedicatedWorker sandboxed without `allow-same-origin`.
  base::DictValue sandboxed = RunCSPSandboxedWorkerProbe(
      "dedicated", "/workers/csp_sandbox_worker.js", ws_url,
      "/workers/empty.js?dw-sandboxed", /*expect_same_origin=*/false);
  EXPECT_EQ(*sandboxed.FindString("workerOrigin"), "null");
  ASSERT_TRUE(sandboxed.FindBool("receivedBroadcast").has_value());
  EXPECT_FALSE(sandboxed.FindBool("receivedBroadcast").value());
  ExpectWebSocketHeaders(sandboxed, "null", ExpectedCrossSiteCookies());
  EXPECT_EQ(GetReceivedCookie("/workers/empty.js?dw-sandboxed"),
            ExpectedCrossSiteCookies());

  // 2. ES module DedicatedWorker sandboxed without `allow-same-origin`.
  EXPECT_EQ("done", EvalJs(shell(), R"(
    new Promise((resolve, reject) => {
      const w = new Worker('/workers/csp_sandbox_module_worker.js?m-sandboxed',
                           {type: 'module'});
      w.onmessage = e => resolve(e.data);
      w.onerror = () => reject('module-worker-error');
    })
  )"));
  EXPECT_EQ(GetReceivedCookie("/workers/empty.js?m-sandboxed"),
            ExpectedCrossSiteCookies());

  // 3. HTTPS classic DedicatedWorker sandboxed with `allow-same-origin`.
  base::DictValue same_origin = RunCSPSandboxedWorkerProbe(
      "dedicated", "/workers/csp_sandbox_worker.js?allow-same-origin", ws_url,
      "/workers/empty.js?dw-allow-same-origin", /*expect_same_origin=*/true);
  const std::string page_origin = url::Origin::Create(page_url).Serialize();
  EXPECT_EQ(*same_origin.FindString("workerOrigin"), page_origin);
  EXPECT_EQ(*same_origin.FindString("blobText"), "blob-ok");
  ASSERT_TRUE(same_origin.FindBool("receivedBroadcast").has_value());
  EXPECT_TRUE(same_origin.FindBool("receivedBroadcast").value());
  ExpectWebSocketHeaders(same_origin, page_origin, ExpectedFirstPartyCookies());
  EXPECT_EQ(GetReceivedCookie("/workers/empty.js?dw-allow-same-origin"),
            ExpectedFirstPartyCookies());

  // 4. HTTP CSP-sandboxed DedicatedWorker with nested `blob:` worker.
  const GURL http_ws_url = SetUpHTTPWorkerTestPage();
  base::Value http_res = EvalJs(shell(), JsReplace(R"(
    new Promise((resolve, reject) => {
      const w = new Worker('/workers/csp_sandbox_worker.js');
      w.onmessage = e => resolve(e.data);
      w.onerror = () => reject('http-worker-error');
      w.postMessage({wsUrl: $1, checkNestedBlobWorker: true});
    })
  )",
                                                   http_ws_url))
                             .TakeValue();
  ASSERT_TRUE(http_res.is_dict());

  // Verify worker blob URL fetch succeeds (browser and Blink share the same
  // opaque origin nonce), WebSocket sends null origin and no `SameSite=Lax`
  // cookie, and the nested blob worker inherits an opaque null origin and
  // WebSocket isolation.
  EXPECT_EQ(*http_res.GetDict().FindString("workerOrigin"), "null");
  EXPECT_EQ(*http_res.GetDict().FindString("blobText"), "blob-ok");
  ExpectWebSocketHeaders(http_res.GetDict(), "null", std::nullopt);
  const base::DictValue* nested = http_res.GetDict().FindDict("nestedResult");
  ASSERT_TRUE(nested);
  EXPECT_EQ(*nested->FindString("nestedOrigin"), "null");
  ExpectWebSocketHeaders(*nested, "null", std::nullopt);
}

IN_PROC_BROWSER_TEST_F(WorkerTest,
                       CSPSandboxedSharedWorkerWebSocketAndSubresources) {
  if (!SupportsSharedWorker()) {
    GTEST_SKIP() << "SharedWorker not supported";
  }
  SetAllCookiesForHost("a.test");
  const GURL page_url = ssl_server()->GetURL("a.test", "/workers/simple.html");
  ASSERT_TRUE(NavigateToURL(shell(), page_url));
  GrantPermission(page_url, page_url, blink::PermissionType::NOTIFICATIONS);
  const GURL ws_url = net::test_server::ToWebSocketUrl(
      ssl_server()->GetURL("a.test", "/echo-request-headers"));

  // 1. HTTPS SharedWorker sandboxed without `allow-same-origin`.
  base::DictValue sandboxed = RunCSPSandboxedWorkerProbe(
      "shared", "/workers/csp_sandbox_worker.js", ws_url,
      "/workers/empty.js?sw-sandboxed", /*expect_same_origin=*/false);
  EXPECT_EQ(sandboxed.FindStr("workerOrigin"), "null");
  EXPECT_EQ(sandboxed.FindStr("blobText"), "blob-ok");
  EXPECT_EQ(sandboxed.FindStr("notificationPermission"), "denied");
  ASSERT_TRUE(sandboxed.FindBool("receivedBroadcast").has_value());
  EXPECT_FALSE(sandboxed.FindBool("receivedBroadcast").value());
  ExpectWebSocketHeaders(sandboxed, "null", ExpectedCrossSiteCookies());
  EXPECT_EQ(GetReceivedCookie("/workers/empty.js?sw-sandboxed"),
            ExpectedCrossSiteCookies());

  // 2. HTTPS SharedWorker sandboxed with `allow-same-origin`.
  base::DictValue same_origin = RunCSPSandboxedWorkerProbe(
      "shared", "/workers/csp_sandbox_worker.js?allow-same-origin", ws_url,
      "/workers/empty.js?sw-allow-same-origin", /*expect_same_origin=*/true);
  const std::string page_origin = url::Origin::Create(page_url).Serialize();
  EXPECT_EQ(same_origin.FindStr("workerOrigin"), page_origin);
  EXPECT_EQ(same_origin.FindStr("blobText"), "blob-ok");
  EXPECT_EQ(same_origin.FindStr("notificationPermission"), "granted");
  ASSERT_TRUE(same_origin.FindBool("receivedBroadcast").has_value());
  EXPECT_TRUE(same_origin.FindBool("receivedBroadcast").value());
  ExpectWebSocketHeaders(same_origin, page_origin, ExpectedFirstPartyCookies());
  EXPECT_EQ(GetReceivedCookie("/workers/empty.js?sw-allow-same-origin"),
            ExpectedFirstPartyCookies());

  // Also verify HTTP SharedWorker WebSocket + Blob URL isolation.
  const GURL http_ws_url = SetUpHTTPWorkerTestPage();
  base::Value http_res = EvalJs(shell(), JsReplace(R"(
    new Promise((resolve, reject) => {
      const w = new SharedWorker('/workers/csp_sandbox_worker.js');
      w.port.onmessage = e => resolve(e.data);
      w.onerror = () => reject('http-shared-worker-error');
      w.port.postMessage({wsUrl: $1});
    })
  )",
                                                   http_ws_url))
                             .TakeValue();
  ASSERT_TRUE(http_res.is_dict());
  EXPECT_EQ(http_res.GetDict().FindStr("workerOrigin"), "null");
  EXPECT_EQ(http_res.GetDict().FindStr("blobText"), "blob-ok");
  ExpectWebSocketHeaders(http_res.GetDict(), "null", std::nullopt);
}

// Test for the SharedWorker extendedLifetime option.
// See: https://github.com/whatwg/html/issues/10997
class SharedWorkerExtendedLifetimeBrowserTest : public ContentBrowserTest {
 public:
  SharedWorkerExtendedLifetimeBrowserTest()
      : features_({blink::features::kSharedWorkerExtendedLifetime}) {}

  void SetUpOnMainThread() override {
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  SharedWorkerHost* CreateSharedWorkerInMainURL() {
    GURL main_url = embedded_test_server()->GetURL("/title1.html");
    EXPECT_TRUE(NavigateToURL(shell(), main_url));

    EXPECT_EQ("Worker connected.", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker =
        new SharedWorker("/workers/messageport_worker.js",
                          {extendedLifetime: true});
      worker.onerror = (e) => resolve("Worker blocked.");
      worker.port.onmessage = (e) => resolve(e.data);
    })
  )"));
    auto* host = GetSharedWorkerHost(
        embedded_test_server()->GetURL("/workers/messageport_worker.js"));
    return host;
  }
  SharedWorkerHost* GetSharedWorkerHostFromToken(
      const blink::SharedWorkerToken& token) {
    return GetSharedWorkerService()->GetSharedWorkerHostFromToken(token);
  }

 private:
  SharedWorkerServiceImpl* GetSharedWorkerService() {
    StoragePartition* partition = shell()
                                      ->web_contents()
                                      ->GetBrowserContext()
                                      ->GetDefaultStoragePartition();
    DCHECK(partition);
    return static_cast<SharedWorkerServiceImpl*>(
        partition->GetSharedWorkerService());
  }
  SharedWorkerHost* GetSharedWorkerHost(const GURL& url) {
    auto* service = GetSharedWorkerService();
    return service->FindMatchingSharedWorkerHost(
        url, "", blink::StorageKey::CreateFirstParty(url::Origin::Create(url)),
        blink::mojom::SharedWorkerSameSiteCookies::kAll);
  }

  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(SharedWorkerExtendedLifetimeBrowserTest,
                       EnsureExtendLifetime) {
  if (!SupportsSharedWorker()) {
    return;
  }

  auto* host = CreateSharedWorkerInMainURL();
  EXPECT_TRUE(host);
  EXPECT_TRUE(host->instance().extended_lifetime());
  auto token = host->token();

  // Navigate to the other page to the other URL.
  GURL other_url = embedded_test_server()->GetURL("/title2.html");
  EXPECT_TRUE(NavigateToURL(shell(), other_url));
  // Ensure the SharedWorker exist.
  EXPECT_TRUE(GetSharedWorkerHostFromToken(token));

  // Navigate back to the main URL.
  auto* host2 = CreateSharedWorkerInMainURL();
  EXPECT_TRUE(host2);
  EXPECT_TRUE(host2->instance().extended_lifetime());

  // Since the extended lifetime is enabled, SharedWorkerHost should be the
  // same.
  EXPECT_EQ(host, host2);
}

class SharedWorkerExtendedLifetimeBrowserOriginTrialTest
    : public SharedWorkerExtendedLifetimeBrowserTest {
 public:
  SharedWorkerExtendedLifetimeBrowserOriginTrialTest() {
    // Explicitly disable the feature.
    features_.InitWithFeatures(
        {}, {blink::features::kSharedWorkerExtendedLifetime});
  }

  void SetUpOnMainThread() override {
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    // The public key for the default privatey key used by the
    // tools/origin_trials/generate_token.py tool.
    static constexpr char kOriginTrialTestPublicKey[] =
        "dRCs+TocuKkocNKa0AtZ4awrt9XKH2SQCI6o4FY6BNA=";
    command_line->AppendSwitchASCII("origin-trial-public-key",
                                    kOriginTrialTestPublicKey);
  }

  SharedWorkerHost* GetSharedWorkerHost(const GURL& url) {
    StoragePartition* partition = shell()
                                      ->web_contents()
                                      ->GetBrowserContext()
                                      ->GetDefaultStoragePartition();
    DCHECK(partition);
    auto* service = static_cast<SharedWorkerServiceImpl*>(
        partition->GetSharedWorkerService());
    return service->FindMatchingSharedWorkerHost(
        url, "", blink::StorageKey::CreateFirstParty(url::Origin::Create(url)),
        blink::mojom::SharedWorkerSameSiteCookies::kAll);
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(SharedWorkerExtendedLifetimeBrowserOriginTrialTest,
                       Basic) {
  if (!SupportsSharedWorker()) {
    return;
  }

  embedded_test_server()->StartAcceptingConnections();

  // The URL that was used to register the Origin Trial token.
  static constexpr char kOriginUrl[] = "https://127.0.0.1:44444";
  // Generated by running (in tools/origin_trials):
  // $ tools/origin_trials/generate_token.py https://127.0.0.1:44444 \
  // SharedWorkerExtendedLifetime --expire-timestamp=2000000000
  static constexpr char kOriginTrialToken[] =
      "AzjgBY2MbbdL8LkRTaCTW9YVLuvei0SwokOz+"
      "XqA24rqL3DV5QunyXddT1SkivH7curgzFjvXj83ZefHUD5SgAYAAABmeyJvcmlnaW4iOiAia"
      "HR0cHM6Ly8xMjcuMC4wLjE6NDQ0NDQiLCAiZmVhdHVyZSI6ICJTaGFyZWRXb3JrZXJFeHRlb"
      "mRlZExpZmV0aW1lIiwgImV4cGlyeSI6IDIwMDAwMDAwMDB9";

  const GURL main_url(base::StrCat({kOriginUrl, "/title1.html"}));
  const GURL shared_worker_url(
      base::StrCat({kOriginUrl, "/workers/messageport_worker.js"}));

  std::map<GURL, int /* number_of_invocations */> expected_request_urls = {
      {main_url, 1},
      {shared_worker_url, 1},
  };

  base::RunLoop run_loop;

  // The origin trial token is associated with an origin. We can't guarantee the
  // EmbeddedTestServer to use a specific port. So the URLLoaderInterceptor is
  // used instead.
  URLLoaderInterceptor shared_worker_loader(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        auto it = expected_request_urls.find(params->url_request.url);
        if (it == expected_request_urls.end()) {
          return false;
        }

        const std::string content_type =
            base::EndsWith(params->url_request.url.path(), ".js")
                ? "text/javascript"
                : "text/html";

        const std::string headers = base::ReplaceStringPlaceholders(
            "HTTP/1.1 200 OK\n"
            "Content-type: $1\n"
            "Origin-Trial: $2\n"
            "\n",
            {content_type, kOriginTrialToken}, {});

        URLLoaderInterceptor::WriteResponse(
            "content/test/data" + params->url_request.url.GetPath(),
            params->client.get(), &headers, std::optional<net::SSLInfo>(),
            params->url_request.url);

        if (--it->second == 0) {
          expected_request_urls.erase(it);
        }
        if (expected_request_urls.empty()) {
          run_loop.Quit();
        }
        return true;
      }));

  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  EXPECT_EQ("Worker connected.", EvalJs(shell(), R"(
    new Promise(resolve => {
      const worker =
        new SharedWorker("/workers/messageport_worker.js",
                          {extendedLifetime: true});
      worker.onerror = (e) => resolve("Worker blocked.");
      worker.port.onmessage = (e) => resolve(e.data);
    })
  )"));

  auto* host = GetSharedWorkerHost(shared_worker_url);
  EXPECT_TRUE(host);
  EXPECT_TRUE(host->instance().extended_lifetime());

  run_loop.Run();
}

class CrossOriginWorkerScriptTest : public WorkerTest,
                                    public ::testing::WithParamInterface<bool> {
 public:
  CrossOriginWorkerScriptTest() {
    feature_list_.InitWithFeatureState(
        blink::features::kNoSynchronousThrowForCrossOriginBlockedWorker,
        FeatureEnabled());
  }

  void SetUpOnMainThread() override {
    ssl_server()->RegisterRequestHandler(base::BindRepeating(
        &CrossOriginWorkerScriptTest::HandleRedirectTestRequest,
        base::Unretained(this)));
    WorkerTest::SetUpOnMainThread();
  }

 protected:
  bool FeatureEnabled() { return GetParam(); }

  EvalJsResult CreateWorker(const GURL& worker_url) {
    return EvalJs(shell(), JsReplace(R"(
      new Promise(resolve => {
        let worker;
        try {
          worker = new Worker($1);
        } catch (e) {
          resolve('exception: ' + e.name);
          return;
        }
        worker.onmessage = () => resolve('message');
        worker.onerror = () => resolve('error');
      })
    )",
                                     worker_url));
  }

  EvalJsResult CreateModuleWorker(const GURL& worker_url) {
    return EvalJs(shell(), JsReplace(R"(
      new Promise(resolve => {
        let worker;
        try {
          worker = new Worker($1, {type: 'module'});
        } catch (e) {
          resolve('exception: ' + e.name);
          return;
        }
        worker.onmessage = () => resolve('message');
        worker.onerror = () => resolve('error');
      })
    )",
                                     worker_url));
  }

  EvalJsResult CreateSharedWorker(const GURL& worker_url,
                                  const std::string& name) {
    return EvalJs(shell(), JsReplace(R"(
      new Promise(resolve => {
        let worker;
        try {
          worker = new SharedWorker($1, $2);
        } catch (e) {
          resolve('exception: ' + e.name);
          return;
        }
        worker.port.onmessage = () => resolve('message');
        worker.onerror = () => resolve('error');
      })
    )",
                                     worker_url, name));
  }

 private:
  std::unique_ptr<net::test_server::HttpResponse> HandleRedirectTestRequest(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url == "/worker_redirect_test_sw.js") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      response->set_content(R"(
        let handledFetchCount = 0;
        self.addEventListener('install', e => e.waitUntil(self.skipWaiting()));
        self.addEventListener('activate',
                              e => e.waitUntil(self.clients.claim()));
        self.addEventListener('fetch', event => {
          const url = new URL(event.request.url);
          if (url.pathname === '/sw_redirect') {
            event.respondWith(
                Response.redirect(url.searchParams.get('to'), 302));
            return;
          }
          if (event.request.destination === 'worker' ||
              event.request.destination === 'sharedworker') {
            handledFetchCount++;
          }
          if (url.pathname === '/sw_data_script.js') {
            event.respondWith(
                fetch("data:text/javascript,postMessage('from-data-script');"));
            return;
          }
          event.respondWith(fetch(event.request));
        });
        self.addEventListener('message', event => {
          event.source.postMessage(handledFetchCount);
        });
      )");
      return response;
    }
    if (request.relative_url == "/shared_worker_ready.js") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      response->set_content(
          "self.onconnect = e => e.ports[0].postMessage('ready');");
      return response;
    }
    return nullptr;
  }

  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All, CrossOriginWorkerScriptTest, ::testing::Bool());

IN_PROC_BROWSER_TEST_P(CrossOriginWorkerScriptTest,
                       CrossOriginScriptIsBlockedBeforeFetching) {
  const GURL page_url = ssl_server()->GetURL("a.test", "/title1.html");
  const GURL worker_url =
      ssl_server()->GetURL("b.test", "/workers/post_ready.js");

  ASSERT_TRUE(NavigateToURL(shell(), page_url));

  URLLoaderMonitor monitor;
  EXPECT_EQ(FeatureEnabled() ? "error" : "exception: SecurityError",
            CreateWorker(worker_url));

  EXPECT_FALSE(monitor.GetRequestInfo(worker_url));
}

// TODO(crbug.com/581125012): Flaky on Android because
// URLLoaderMonitor::GetCompletionStatus() is queried without waiting for the
// aborted initial redirect request's OnComplete IPC on the IO thread.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_CrossOriginRedirectFailsFetchWithSameOriginMode \
  DISABLED_CrossOriginRedirectFailsFetchWithSameOriginMode
#else
#define MAYBE_CrossOriginRedirectFailsFetchWithSameOriginMode \
  CrossOriginRedirectFailsFetchWithSameOriginMode
#endif
IN_PROC_BROWSER_TEST_P(CrossOriginWorkerScriptTest,
                       MAYBE_CrossOriginRedirectFailsFetchWithSameOriginMode) {
  const GURL page_url = ssl_server()->GetURL("a.test", "/title1.html");
  const GURL redirect_target =
      ssl_server()->GetURL("b.test", "/workers/post_ready.js");
  const GURL worker_url = ssl_server()->GetURL(
      "a.test", "/server-redirect?" + redirect_target.spec());

  ASSERT_TRUE(NavigateToURL(shell(), page_url));

  URLLoaderMonitor monitor;
  EXPECT_EQ("error", CreateWorker(worker_url));

  std::optional<network::ResourceRequest> request =
      monitor.GetRequestInfo(worker_url);
  ASSERT_TRUE(request);
  EXPECT_EQ(network::mojom::RequestMode::kSameOrigin, request->mode);

  std::optional<network::URLLoaderCompletionStatus> status =
      monitor.GetCompletionStatus(worker_url);
  ASSERT_TRUE(status);
  EXPECT_EQ(net::ERR_ABORTED, status->error_code);
  EXPECT_FALSE(status->cors_error_status);
}

IN_PROC_BROWSER_TEST_P(CrossOriginWorkerScriptTest, SameOriginScriptStillRuns) {
  const GURL page_url = ssl_server()->GetURL("a.test", "/title1.html");
  const GURL worker_url =
      ssl_server()->GetURL("a.test", "/workers/post_ready.js");

  ASSERT_TRUE(NavigateToURL(shell(), page_url));

  URLLoaderMonitor monitor;
  EXPECT_EQ("message", CreateWorker(worker_url));

  std::optional<network::URLLoaderCompletionStatus> status =
      monitor.GetCompletionStatus(worker_url);
  ASSERT_TRUE(status);
  EXPECT_EQ(net::OK, status->error_code);
  EXPECT_FALSE(status->cors_error_status);
}

IN_PROC_BROWSER_TEST_P(CrossOriginWorkerScriptTest,
                       SameSiteCrossOriginRedirectRejectedBeforeFollowing) {
  const GURL sub_page_url = ssl_server()->GetURL("sub.a.test", "/title1.html");
  const GURL page_url = ssl_server()->GetURL("a.test", "/title1.html");
  const GURL sub_classic_target =
      ssl_server()->GetURL("sub.a.test", "/workers/post_ready.js");
  const GURL sub_data_target =
      ssl_server()->GetURL("sub.a.test", "/sw_data_script.js");
  const GURL sub_shared_target =
      ssl_server()->GetURL("sub.a.test", "/shared_worker_ready.js");
  const GURL same_origin_worker_target =
      ssl_server()->GetURL("a.test", "/workers/post_ready.js");
  const GURL same_origin_shared_target =
      ssl_server()->GetURL("a.test", "/shared_worker_ready.js");

  ASSERT_EQ(net::SchemefulSite(page_url), net::SchemefulSite(sub_page_url));
  ASSERT_FALSE(url::Origin::Create(page_url).IsSameOriginWith(sub_page_url));

  // Activate a Service Worker on `sub.a.test` (same-site, cross-origin with
  // `a.test`) that counts worker fetch events and responds to
  // `/sw_data_script.js` with a `data:` script response.
  ASSERT_TRUE(NavigateToURL(shell(), sub_page_url));
  ASSERT_TRUE(ExecJs(shell(), R"(
    (async () => {
      await navigator.serviceWorker.register('/worker_redirect_test_sw.js',
                                             {scope: '/'});
      await navigator.serviceWorker.ready;
      if (!navigator.serviceWorker.controller) {
        await new Promise(resolve => {
          navigator.serviceWorker.addEventListener('controllerchange', resolve,
                                                   {once: true});
        });
      }
    })()
  )"));

  // Navigate to `a.test` (initially without a Service Worker on `a.test` so
  // HTTP 302 redirects go through `CorsURLLoader` -> `WorkerScriptLoader`).
  ASSERT_TRUE(NavigateToURL(shell(), page_url));

  URLLoaderMonitor monitor;

  // Same-site, cross-origin HTTP 302 redirects must fail in
  // `WorkerScriptLoader::OnReceiveRedirect` without starting a second loader
  // for `sub.a.test`.
  const GURL classic_cross_origin_redirect = ssl_server()->GetURL(
      "a.test", "/server-redirect?" + sub_classic_target.spec());
  EXPECT_EQ("error", CreateWorker(classic_cross_origin_redirect));
  EXPECT_TRUE(monitor.GetRequestInfo(classic_cross_origin_redirect));
  EXPECT_FALSE(monitor.GetRequestInfo(sub_classic_target));

  const GURL module_cross_origin_redirect = ssl_server()->GetURL(
      "a.test", "/server-redirect?" + sub_data_target.spec());
  EXPECT_EQ("error", CreateModuleWorker(module_cross_origin_redirect));
  EXPECT_TRUE(monitor.GetRequestInfo(module_cross_origin_redirect));
  EXPECT_FALSE(monitor.GetRequestInfo(sub_data_target));

  if (SupportsSharedWorker()) {
    const GURL shared_cross_origin_redirect = ssl_server()->GetURL(
        "a.test", "/server-redirect?" + sub_shared_target.spec());
    EXPECT_EQ("error", CreateSharedWorker(shared_cross_origin_redirect,
                                          "http_cross_origin_redirect"));
    EXPECT_TRUE(monitor.GetRequestInfo(shared_cross_origin_redirect));
    EXPECT_FALSE(monitor.GetRequestInfo(sub_shared_target));
  }

  // Positive non-regression check: same-origin HTTP 302 redirects still
  // succeed for dedicated (classic & module) and shared workers.
  const GURL same_origin_redirect = ssl_server()->GetURL(
      "a.test", "/server-redirect?" + same_origin_worker_target.spec());
  EXPECT_EQ("message", CreateWorker(same_origin_redirect));
  EXPECT_EQ("message", CreateModuleWorker(same_origin_redirect));
  if (SupportsSharedWorker()) {
    const GURL same_origin_shared_redirect = ssl_server()->GetURL(
        "a.test", "/server-redirect?" + same_origin_shared_target.spec());
    EXPECT_EQ("message", CreateSharedWorker(same_origin_shared_redirect,
                                            "http_same_origin_redirect"));
  }

  // Activate a Service Worker on `a.test` to test synthetic
  // `Response.redirect()` handling in `WorkerScriptLoader`.
  ASSERT_TRUE(ExecJs(shell(), R"(
    (async () => {
      await navigator.serviceWorker.register('/worker_redirect_test_sw.js',
                                             {scope: '/'});
      await navigator.serviceWorker.ready;
      if (!navigator.serviceWorker.controller) {
        await new Promise(resolve => {
          navigator.serviceWorker.addEventListener('controllerchange', resolve,
                                                   {once: true});
        });
      }
    })()
  )"));

  const GURL sw_cross_origin_redirect = ssl_server()->GetURL(
      "a.test",
      "/sw_redirect?to=" + base::EscapeQueryParamValue(sub_data_target.spec(),
                                                       /*use_plus=*/false));
  EXPECT_EQ("error", CreateModuleWorker(sw_cross_origin_redirect));
  EXPECT_FALSE(monitor.GetRequestInfo(sub_data_target));

  if (SupportsSharedWorker()) {
    const GURL sw_shared_cross_origin_redirect = ssl_server()->GetURL(
        "a.test",
        "/sw_redirect?to=" + base::EscapeQueryParamValue(
                                 sub_shared_target.spec(), /*use_plus=*/false));
    EXPECT_EQ("error", CreateSharedWorker(sw_shared_cross_origin_redirect,
                                          "sw_cross_origin_redirect"));
    EXPECT_FALSE(monitor.GetRequestInfo(sub_shared_target));
  }

  // Non-network scheme redirect target (`chrome-extension://`) via synthetic
  // Service Worker `Response.redirect()` is also rejected.
  const GURL sw_extension_redirect = ssl_server()->GetURL(
      "a.test",
      "/sw_redirect?to=" +
          base::EscapeQueryParamValue(
              "chrome-extension://abcdefghijklmnopabcdefghijklmnop/worker.js",
              /*use_plus=*/false));
  EXPECT_EQ("error", CreateWorker(sw_extension_redirect));

  const GURL sw_same_origin_redirect = ssl_server()->GetURL(
      "a.test", "/sw_redirect?to=" +
                    base::EscapeQueryParamValue(
                        same_origin_worker_target.spec(), /*use_plus=*/false));
  EXPECT_EQ("message", CreateWorker(sw_same_origin_redirect));

  // Verify `sub.a.test`'s Service Worker received zero worker fetch events
  // across all cross-origin redirect attempts.
  ASSERT_TRUE(NavigateToURL(shell(), sub_page_url));
  EXPECT_EQ(0, EvalJs(shell(), R"(
    (async () => {
      const reg = await navigator.serviceWorker.ready;
      return await new Promise(resolve => {
        navigator.serviceWorker.addEventListener(
            'message', e => resolve(e.data), {once: true});
        reg.active.postMessage('count');
      });
    })()
  )"));
}

IN_PROC_BROWSER_TEST_F(WorkerTest, WorkerLoadIgnoreLimits) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/workers/simple.html")));

  GURL worker_async_url = embedded_test_server()->GetURL("/echo?async");
  GURL worker_sync_url = embedded_test_server()->GetURL("/echo?sync");

  URLLoaderMonitor monitor({worker_async_url, worker_sync_url});

  // Async XHR in a Worker context should not set LOAD_IGNORE_LIMITS on the TCP
  // request and bypass socket pool size limitations.
  EXPECT_EQ("Echo", EvalJs(shell(), JsReplace(R"(
    new Promise((resolve, reject) => {
      const blob = new Blob([`
        const xhr = new XMLHttpRequest();
        xhr.open('GET', $1);
        xhr.onload = function () {
          postMessage(xhr.responseText);
        };
        xhr.send();
      `], {type: 'application/javascript'});
      const worker = new Worker(URL.createObjectURL(blob));
      worker.onmessage = (e) => resolve(e.data);
      worker.onerror = (e) => reject(e.message);
    })
  )",
                                              worker_async_url)));
  std::optional<network::ResourceRequest> worker_async_request =
      monitor.GetRequestInfo(worker_async_url);
  ASSERT_TRUE(worker_async_request.has_value());
  EXPECT_FALSE((bool)worker_async_request->load_flags &
               net::LOAD_IGNORE_LIMITS);

  // Sync XHR in a Worker context should also not set LOAD_IGNORE_LIMITS.
  EXPECT_EQ("Echo", EvalJs(shell(), JsReplace(R"(
    new Promise((resolve, reject) => {
      const blob = new Blob([`
        const xhr = new XMLHttpRequest();
        xhr.open('GET', $1, false);
        xhr.onload = function () {
          postMessage(xhr.responseText);
        };
        xhr.send();
      `], {type: 'application/javascript'});
      const worker = new Worker(URL.createObjectURL(blob));
      worker.onmessage = (e) => resolve(e.data);
      worker.onerror = (e) => reject(e.message);
    })
  )",
                                              worker_sync_url)));
  std::optional<network::ResourceRequest> worker_sync_request =
      monitor.GetRequestInfo(worker_sync_url);
  ASSERT_TRUE(worker_sync_request.has_value());
  EXPECT_FALSE((bool)worker_sync_request->load_flags & net::LOAD_IGNORE_LIMITS);
}

// Regression test for https://crbug.com/571966729.
IN_PROC_BROWSER_TEST_F(WorkerTest,
                       SharedWorkerInPagehideDuringCrossOriginCommit) {
  if (!SupportsSharedWorker()) {
    return;
  }

  // Opt out of Origin-Agent-Cluster so `a.test` and `sub.a.test` share a
  // site-keyed SiteInstance even when kOriginKeyedProcessesByDefault is
  // enabled, ensuring the initial empty document navigation reuses the same
  // RenderFrameHostImpl.
  const GURL main_url =
      ssl_server()->GetURL("a.test", "/set-header?Origin-Agent-Cluster: ?0");
  const GURL target_url = ssl_server()->GetURL(
      "sub.a.test", "/set-header?Origin-Agent-Cluster: ?0");
  const GURL data_worker_url(
      "data:text/javascript,let count = 0; onconnect = (e) => { count++; "
      "e.ports[0].postMessage('count:' + count); };");

  ASSERT_TRUE(NavigateToURL(shell(), main_url));

  // Create a subframe on `sub.a.test` and start a named data: URL SharedWorker.
  ASSERT_TRUE(ExecJs(shell(), JsReplace(R"(
    new Promise(resolve => {
      const f1 = document.createElement('iframe');
      f1.id = 'f1';
      f1.src = $1;
      f1.onload = resolve;
      document.body.appendChild(f1);
    })
  )",
                                        target_url)));

  RenderFrameHostImpl* main_rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_EQ(1u, main_rfh->child_count());
  RenderFrameHostImpl* target_rfh = main_rfh->child_at(0)->current_frame_host();

  EXPECT_EQ("count:1", EvalJs(target_rfh, JsReplace(R"(
    new Promise(resolve => {
      window.w1 = new SharedWorker($1, 'shared_name');
      window.w1.port.onmessage = (e) => resolve(e.data);
    })
  )",
                                                    data_worker_url)));

  // Create a second blank iframe (initial empty document on `a.test`).
  // Navigating this initial empty document to `sub.a.test` (same-site,
  // cross-origin) reuses the same RenderFrameHostImpl. Calling `new
  // SharedWorker()` inside `pagehide` must not connect to `sub.a.test`'s
  // SharedWorker.
  ASSERT_TRUE(ExecJs(shell(), R"(
    const f2 = document.createElement('iframe');
    f2.id = 'f2';
    document.body.appendChild(f2);
  )"));
  ASSERT_EQ(2u, main_rfh->child_count());
  RenderFrameHostImpl* navigating_rfh =
      main_rfh->child_at(1)->current_frame_host();

  ASSERT_TRUE(ExecJs(shell(), JsReplace(R"(
    new Promise(resolve => {
      const f2 = document.getElementById('f2');
      const win = f2.contentWindow;
      win.addEventListener('pagehide', () => {
        window.pagehideWorker = new win.SharedWorker($1, 'shared_name');
      });
      f2.onload = resolve;
      f2.src = $2;
    })
  )",
                                        data_worker_url, target_url)));

  EXPECT_EQ(navigating_rfh, main_rfh->child_at(1)->current_frame_host());

  // Verify that `sub.a.test`'s worker did not receive a connection from the
  // `pagehide` handler: connecting again from `target_rfh` should observe
  // `count:2` rather than `count:3`.
  EXPECT_EQ("count:2", EvalJs(target_rfh, JsReplace(R"(
    new Promise(resolve => {
      window.w2 = new SharedWorker($1, 'shared_name');
      window.w2.port.onmessage = (e) => resolve(e.data);
    })
  )",
                                                    data_worker_url)));

  // Also verify that when an initial empty document creates a SharedWorker and
  // then navigates same-origin (reusing LocalDOMWindow in Blink while resetting
  // DocumentAssociatedData in the browser), the newly committed document can
  // immediately create a SharedWorker upon load.
  EXPECT_EQ("count:1", EvalJs(shell(), JsReplace(R"(
    new Promise(resolve => {
      const f3 = document.createElement('iframe');
      f3.id = 'f3';
      document.body.appendChild(f3);
      const initialWorker = new f3.contentWindow.SharedWorker($1, 'initial');
      initialWorker.port.onmessage = () => {
        f3.onload = () => {
          const w3 = new f3.contentWindow.SharedWorker(
              $1, 'after_same_origin_nav');
          w3.port.onmessage = (e) => resolve(e.data);
        };
        f3.src = $2;
      };
    })
  )",
                                                 data_worker_url, main_url)));
}

namespace {

class TestDedicatedWorkerHostFactoryClient
    : public blink::mojom::DedicatedWorkerHostFactoryClient {
 public:
  TestDedicatedWorkerHostFactoryClient() = default;
  ~TestDedicatedWorkerHostFactoryClient() override = default;

  mojo::PendingRemote<blink::mojom::DedicatedWorkerHostFactoryClient>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void WaitUntilFinished() { run_loop_.Run(); }

  bool script_load_started() const { return script_load_started_; }
  bool script_load_start_failed() const { return script_load_start_failed_; }
  const blink::mojom::ServiceWorkerContainerInfoForClientPtr&
  service_worker_container_info() const {
    return service_worker_container_info_;
  }
  const blink::mojom::ControllerServiceWorkerInfoPtr& controller_info() const {
    return controller_info_;
  }
  const blink::mojom::WorkerMainScriptLoadParamsPtr& main_script_load_params()
      const {
    return main_script_load_params_;
  }

  // blink::mojom::DedicatedWorkerHostFactoryClient:
  void OnWorkerHostCreated(
      mojo::PendingRemote<blink::mojom::BrowserInterfaceBroker>
          browser_interface_broker,
      mojo::PendingRemote<blink::mojom::DedicatedWorkerHost> host,
      const url::Origin& origin,
      const blink::DevToolsWorkerToken& devtools_worker_token) override {
    browser_interface_broker_.Bind(std::move(browser_interface_broker));
    remote_host_.Bind(std::move(host));
  }

  void OnScriptLoadStarted(
      blink::mojom::ServiceWorkerContainerInfoForClientPtr
          service_worker_container_info,
      blink::mojom::WorkerMainScriptLoadParamsPtr main_script_load_params,
      std::unique_ptr<blink::PendingURLLoaderFactoryBundle>
          pending_subresource_loader_factory_bundle,
      mojo::PendingReceiver<blink::mojom::SubresourceLoaderUpdater>
          subresource_loader_updater,
      blink::mojom::ControllerServiceWorkerInfoPtr controller_info,
      mojo::PendingRemote<blink::mojom::BackForwardCacheControllerHost>
          back_forward_cache_controller_host,
      blink::mojom::PolicyContainerPtr policy_container,
      mojo::PendingReceiver<blink::mojom::ReportingObserver>
          coep_reporting_observer,
      mojo::PendingReceiver<blink::mojom::ReportingObserver>
          dip_reporting_observer,
      const std::optional<url::Origin>& updated_origin) override {
    script_load_started_ = true;
    service_worker_container_info_ = std::move(service_worker_container_info);
    main_script_load_params_ = std::move(main_script_load_params);
    controller_info_ = std::move(controller_info);
    run_loop_.Quit();
  }

  void OnScriptLoadStartFailed() override {
    script_load_start_failed_ = true;
    run_loop_.Quit();
  }

 private:
  base::RunLoop run_loop_;
  mojo::Receiver<blink::mojom::DedicatedWorkerHostFactoryClient> receiver_{
      this};
  mojo::Remote<blink::mojom::BrowserInterfaceBroker> browser_interface_broker_;
  mojo::Remote<blink::mojom::DedicatedWorkerHost> remote_host_;
  bool script_load_started_ = false;
  bool script_load_start_failed_ = false;
  blink::mojom::ServiceWorkerContainerInfoForClientPtr
      service_worker_container_info_;
  blink::mojom::WorkerMainScriptLoadParamsPtr main_script_load_params_;
  blink::mojom::ControllerServiceWorkerInfoPtr controller_info_;
};

void StartDedicatedWorkerScriptLoadForFrame(
    RenderFrameHostImpl* frame,
    const GURL& script_url,
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory>& factory_out,
    TestDedicatedWorkerHostFactoryClient& client_out) {
  frame->CreateDedicatedWorkerHostFactory(
      factory_out.BindNewPipeAndPassReceiver());
  auto fetch_settings = blink::mojom::FetchClientSettingsObject::New();
  fetch_settings->policy_container_policies =
      blink::mojom::PolicyContainerPolicies::New();
  fetch_settings->outgoing_referrer = frame->GetLastCommittedURL();
  factory_out->CreateWorkerHostAndStartScriptLoad(
      blink::DedicatedWorkerToken(), script_url,
      network::mojom::CredentialsMode::kSameOrigin, std::move(fetch_settings),
      mojo::NullRemote(), client_out.BindNewPipeAndPassRemote(),
      /*allow_parameter=*/{});
  client_out.WaitUntilFinished();
}

}  // namespace

class SandboxedDedicatedWorkerServiceWorkerBrowserTest : public WorkerTest {
 public:
  void SetUpOnMainThread() override {
    ssl_server()->RegisterRequestHandler(base::BindRepeating(
        &SandboxedDedicatedWorkerServiceWorkerBrowserTest::HandleRequest,
        base::Unretained(this)));
    WorkerTest::SetUpOnMainThread();
  }

 private:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url == "/sw_test_worker.js") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      response->set_content(R"(
        let handledScriptCount = 0;
        self.addEventListener('install', event => {
          event.waitUntil(
              caches.open('v1')
                  .then(c => c.put(
                      '/sw_cached_script.js',
                      new Response("postMessage('from-sw-cache');", {
                        headers: {'Content-Type': 'text/javascript'}
                      })))
                  .then(() => self.skipWaiting()));
        });
        self.addEventListener('activate', event => {
          event.waitUntil(self.clients.claim());
        });
        self.addEventListener('fetch', event => {
          if (event.request.url.endsWith('/sw_cached_script.js')) {
            handledScriptCount++;
          }
          const params = new URL(event.request.url).searchParams;
          if (params.has('redirect_to')) {
            event.respondWith(Response.redirect(params.get('redirect_to'), 302));
            return;
          }
          event.respondWith(
              caches.match(event.request).then(r => r || fetch(event.request)));
        });
        self.addEventListener('message', event => {
          event.source.postMessage(handledScriptCount);
        });
      )");
      return response;
    }
    return nullptr;
  }
};

IN_PROC_BROWSER_TEST_F(
    SandboxedDedicatedWorkerServiceWorkerBrowserTest,
    SandboxedFrameDedicatedWorkerDoesNotReceiveServiceWorkerCapabilities) {
  const GURL top_url = ssl_server()->GetURL("b.test", "/title1.html");
  const GURL frame_url = ssl_server()->GetURL("a.test", "/title1.html");
  const GURL cached_worker_url =
      ssl_server()->GetURL("a.test", "/sw_cached_script.js");
  const url::Origin target_origin = url::Origin::Create(frame_url);

  ASSERT_TRUE(NavigateToURL(shell(), top_url));
  RenderFrameHostImpl* main_rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());

  // 1. Positive control: `<iframe sandbox="allow-scripts allow-same-origin">`
  // under `b.test` retains `a.test` origin access (in the `{a.test, b.test,
  // kCrossSite}` partition), registers a cache-backed Service Worker, and
  // receives Service Worker container, controller, and CacheStorage side-data
  // writer capabilities for a dedicated worker load.
  ASSERT_TRUE(ExecJs(main_rfh, JsReplace(R"(
    new Promise(resolve => {
      const f = document.createElement('iframe');
      f.id = 'same_origin_sandboxed';
      f.sandbox = 'allow-scripts allow-same-origin';
      f.src = $1;
      f.onload = resolve;
      document.body.appendChild(f);
    })
  )",
                                         frame_url)));
  RenderFrameHostImpl* same_origin_rfh =
      static_cast<RenderFrameHostImpl*>(ChildFrameAt(main_rfh, 0));
  ASSERT_TRUE(same_origin_rfh);
  ASSERT_FALSE(same_origin_rfh->GetStorageKey().origin().opaque());

  ASSERT_EQ("from-sw-cache", EvalJs(same_origin_rfh, R"(
    (async () => {
      await navigator.serviceWorker.register('/sw_test_worker.js', {scope: '/'});
      await navigator.serviceWorker.ready;
      return await new Promise((resolve, reject) => {
        const w = new Worker('/sw_cached_script.js');
        w.onmessage = e => resolve(e.data);
        w.onerror = () => reject(new Error('worker load failed'));
      });
    })()
  )"));

  {
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    TestDedicatedWorkerHostFactoryClient client;
    StartDedicatedWorkerScriptLoadForFrame(same_origin_rfh, cached_worker_url,
                                           factory, client);
    EXPECT_TRUE(client.script_load_started());
    EXPECT_FALSE(client.script_load_start_failed());
    EXPECT_TRUE(client.service_worker_container_info());
    EXPECT_TRUE(client.controller_info());
    ASSERT_TRUE(client.main_script_load_params());
    EXPECT_TRUE(client.main_script_load_params()
                    ->response_head->was_fetched_via_service_worker);
    EXPECT_TRUE(client.main_script_load_params()
                    ->response_head->cache_storage_side_data_writer.is_valid());
  }

  // 2. Boundary check: `<iframe sandbox="allow-scripts">` commits with an
  // opaque StorageKey whose `.WithOrigin(a.test)` matches `same_origin_rfh`'s
  // partitioned StorageKey (and in an isolated sandboxed process when
  // `AreIsolatedSandboxedIframesEnabled()` is true).
  ASSERT_TRUE(ExecJs(main_rfh, JsReplace(R"(
    new Promise(resolve => {
      const f = document.createElement('iframe');
      f.id = 'sandboxed_frame';
      f.sandbox = 'allow-scripts';
      f.src = $1;
      f.onload = resolve;
      document.body.appendChild(f);
    })
  )",
                                         frame_url)));
  RenderFrameHostImpl* sandboxed_rfh =
      static_cast<RenderFrameHostImpl*>(ChildFrameAt(main_rfh, 1));
  ASSERT_TRUE(sandboxed_rfh);
  ASSERT_TRUE(sandboxed_rfh->GetStorageKey().origin().opaque());
  ASSERT_EQ(same_origin_rfh->GetStorageKey(),
            sandboxed_rfh->GetStorageKey().WithOrigin(target_origin));
  if (SiteIsolationPolicy::UseDedicatedProcessesForAllSites() &&
      SiteIsolationPolicy::AreIsolatedSandboxedIframesEnabled(
          *sandboxed_rfh->GetBrowserContext())) {
    EXPECT_TRUE(sandboxed_rfh->GetProcess()->GetProcessLock().is_sandboxed());
    EXPECT_FALSE(
        ChildProcessSecurityPolicyImpl::GetInstance()->CanAccessDataForOrigin(
            sandboxed_rfh->GetProcess()->GetID().value(), target_origin));
  }

  // Requesting the cached HTTPS worker URL from `sandboxed_rfh`'s
  // DedicatedWorkerHostFactory must not dispatch a FetchEvent to `a.test`'s
  // Service Worker and must not deliver Service Worker capabilities.
  {
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    TestDedicatedWorkerHostFactoryClient client;
    StartDedicatedWorkerScriptLoadForFrame(sandboxed_rfh, cached_worker_url,
                                           factory, client);
    EXPECT_TRUE(client.script_load_start_failed());
    EXPECT_FALSE(client.script_load_started());
    EXPECT_FALSE(client.service_worker_container_info());
    EXPECT_FALSE(client.controller_info());
    EXPECT_FALSE(client.main_script_load_params());
  }

  // 3. Cross-origin & redirect checks: a cross-origin request from `main_rfh`
  // (`b.test`) for `a.test`'s cached worker URL is rejected without invoking
  // `a.test`'s Service Worker, and a Service Worker cross-origin redirect
  // resets the unclaimed client cleanly.
  {
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> cross_origin_factory;
    TestDedicatedWorkerHostFactoryClient cross_origin_client;
    StartDedicatedWorkerScriptLoadForFrame(
        main_rfh, cached_worker_url, cross_origin_factory, cross_origin_client);
    EXPECT_TRUE(cross_origin_client.script_load_start_failed());
    EXPECT_FALSE(cross_origin_client.script_load_started());
  }

  // A same-origin worker script request from `main_rfh` (`b.test`) that
  // 302-redirects cross-origin to `a.test`'s cached worker URL must also clear
  // its ServiceWorkerClient and never invoke `a.test`'s Service Worker.
  {
    const GURL redirect_to_a_url = ssl_server()->GetURL(
        "b.test", "/server-redirect?" + cached_worker_url.spec());
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> redirect_factory;
    TestDedicatedWorkerHostFactoryClient redirect_client;
    StartDedicatedWorkerScriptLoadForFrame(main_rfh, redirect_to_a_url,
                                           redirect_factory, redirect_client);
    EXPECT_TRUE(redirect_client.script_load_start_failed());
    EXPECT_FALSE(redirect_client.script_load_started());
    EXPECT_FALSE(redirect_client.service_worker_container_info());
    EXPECT_FALSE(redirect_client.controller_info());
  }

  EXPECT_EQ("redirect-error", EvalJs(same_origin_rfh, JsReplace(R"(
    new Promise(resolve => {
      const w = new Worker('/redirect_worker.js?redirect_to=' +
                           encodeURIComponent($1));
      w.onmessage = () => resolve('unexpected-message');
      w.onerror = () => resolve('redirect-error');
    })
  )",
                                                                top_url)));

  // Confirm the active Service Worker only handled the two legitimate
  // `/sw_cached_script.js` loads from step 1, and never received a fetch event
  // from the sandboxed or cross-origin worker requests.
  EXPECT_EQ(2, EvalJs(same_origin_rfh, R"(
    (async () => {
      const reg = await navigator.serviceWorker.ready;
      return await new Promise(resolve => {
        navigator.serviceWorker.addEventListener(
            'message', e => resolve(e.data), {once: true});
        reg.active.postMessage('count');
      });
    })()
  )"));

  // 4. Non-regression check: local-scheme (`blob:` and `data:`) dedicated
  // workers inside `<iframe sandbox="allow-scripts">` continue to run normally.
  EXPECT_EQ("blob-ok", EvalJs(sandboxed_rfh, R"(
    new Promise((resolve, reject) => {
      const blob = new Blob(["postMessage('blob-ok');"],
                            {type: 'text/javascript'});
      const w = new Worker(URL.createObjectURL(blob));
      w.onmessage = e => resolve(e.data);
      w.onerror = () => reject(new Error('blob worker failed'));
    })
  )"));
  EXPECT_EQ("data-ok", EvalJs(sandboxed_rfh, R"(
    new Promise((resolve, reject) => {
      const w = new Worker("data:text/javascript,postMessage('data-ok');");
      w.onmessage = e => resolve(e.data);
      w.onerror = () => reject(new Error('data worker failed'));
    })
  )"));
}

namespace {

void WriteRedirectResponse(network::mojom::URLLoaderClient* client,
                           const GURL& new_url) {
  net::RedirectInfo redirect_info;
  redirect_info.status_code = net::HTTP_TEMPORARY_REDIRECT;
  redirect_info.new_method = "GET";
  redirect_info.new_url = new_url;

  auto response = network::mojom::URLResponseHead::New();
  std::string raw_headers = net::HttpUtil::AssembleRawHeaders(base::StrCat(
      {"HTTP/1.1 307 Internal Redirect\nLocation: ", new_url.spec(), "\n\n"}));
  response->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>(raw_headers);
  response->parsed_headers = network::mojom::ParsedHeaders::New();
  client->OnReceiveRedirect(redirect_info, std::move(response));
}

class RedirectingWorkerScriptThrottle : public blink::URLLoaderThrottle {
 public:
  RedirectingWorkerScriptThrottle(const GURL& match_url, const GURL& target_url)
      : match_url_(match_url), target_url_(target_url) {}
  ~RedirectingWorkerScriptThrottle() override = default;

  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    if (request->url == match_url_) {
      request->url = target_url_;
    }
  }

 private:
  const GURL match_url_;
  const GURL target_url_;
};

class WorkerThrottleTestContentBrowserClient
    : public ContentBrowserTestContentBrowserClient {
 public:
  WorkerThrottleTestContentBrowserClient(const GURL& match_url,
                                         const GURL& target_url)
      : match_url_(match_url), target_url_(target_url) {}
  ~WorkerThrottleTestContentBrowserClient() override = default;

  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      BrowserContext* browser_context,
      const base::RepeatingCallback<WebContents*()>& wc_getter,
      NavigationUIData* navigation_ui_data,
      FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    auto throttles =
        ContentBrowserTestContentBrowserClient::CreateURLLoaderThrottles(
            request, browser_context, wc_getter, navigation_ui_data,
            frame_tree_node_id, navigation_id);
    if (request.destination == network::mojom::RequestDestination::kWorker ||
        request.destination ==
            network::mojom::RequestDestination::kSharedWorker) {
      throttles.push_back(std::make_unique<RedirectingWorkerScriptThrottle>(
          match_url_, target_url_));
    }
    return throttles;
  }

 private:
  const GURL match_url_;
  const GURL target_url_;
};

}  // namespace

// Verifies that worker main-script requests starting from local schemes
// (`about:`, `filesystem:`, `data:`) reject redirects (both from URL loaders
// and from `URLLoaderThrottle::WillStartRequest`) without requesting the
// redirect target or masking a non-committable URL, sanitize unexpected
// service worker metadata on local-scheme responses, and preserve legitimate
// same-origin HTTPS redirects and unredirected local-scheme workers.
IN_PROC_BROWSER_TEST_F(WorkerTest,
                       WorkerMainScriptRejectsRedirectsFromLocalSchemes) {
  const GURL main_url = ssl_server()->GetURL("a.test", "/title1.html");
  const GURL plain_https_worker_url =
      ssl_server()->GetURL("a.test", "/workers/plain_worker.js");
  const GURL redirected_https_worker_url = ssl_server()->GetURL(
      "a.test", "/server-redirect?" + plain_https_worker_url.spec());
  const GURL non_committable_target("noncommittable-scheme:worker.js");
  const GURL non_committable_sw_url("file:///non_committable_path");
  const GURL about_blank_url(url::kAboutBlankURL);
  const GURL filesystem_worker_url(
      base::StrCat({"filesystem:", main_url.DeprecatedGetOriginAsURL().spec(),
                    "temporary/worker.js"}));
  const GURL throttle_redirected_data_url(
      "data:text/javascript,postMessage('redirected-data');");

  ASSERT_TRUE(NavigateToURL(shell(), main_url));
  RenderFrameHostImpl* main_rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(main_rfh);
  ASSERT_TRUE(IsSafeRedirectTarget(about_blank_url, non_committable_target));
  ASSERT_TRUE(
      IsSafeRedirectTarget(filesystem_worker_url, non_committable_target));
  ASSERT_FALSE(
      IsSafeRedirectTarget(non_committable_target, non_committable_sw_url));
  ASSERT_FALSE(ChildProcessSecurityPolicyImpl::GetInstance()->CanCommitURL(
      main_rfh->GetProcess()->GetDeprecatedID(), non_committable_target));
  ASSERT_FALSE(ChildProcessSecurityPolicyImpl::GetInstance()->CanCommitURL(
      main_rfh->GetProcess()->GetDeprecatedID(), non_committable_sw_url));

  WorkerFinalResponseURLObserver observer(shell()
                                              ->web_contents()
                                              ->GetBrowserContext()
                                              ->GetDefaultStoragePartition());

  // 1. DedicatedWorker `about:blank` main-script load redirected by a loader
  // must fail without following the redirect or delivering response bytes.
  {
    std::atomic<bool> initial_request_intercepted{false};
    std::atomic<bool> redirect_target_requested{false};
    URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
        [&](URLLoaderInterceptor::RequestParams* params) {
          if (params->url_request.url == about_blank_url) {
            initial_request_intercepted.store(true);
            WriteRedirectResponse(params->client.get(), non_committable_target);
            return true;
          }
          if (params->url_request.url == non_committable_target) {
            redirect_target_requested.store(true);
            URLLoaderInterceptor::WriteResponse(
                "HTTP/1.1 200 OK\nContent-Type: text/javascript\n\n",
                "self.postMessage('unexpected-body');", params->client.get(),
                /*ssl_info=*/std::nullopt, non_committable_target);
            return true;
          }
          return false;
        }));

    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    TestDedicatedWorkerHostFactoryClient client;
    StartDedicatedWorkerScriptLoadForFrame(main_rfh, about_blank_url, factory,
                                           client);
    EXPECT_TRUE(initial_request_intercepted.load());
    EXPECT_TRUE(client.script_load_start_failed());
    EXPECT_FALSE(client.script_load_started());
    EXPECT_FALSE(client.main_script_load_params());
    EXPECT_FALSE(redirect_target_requested.load());
    EXPECT_TRUE(observer.final_response_urls().empty());
  }

  // 2. SharedWorker same-origin `filesystem:` main-script load redirected by a
  // loader must also fail without requesting the redirect target or adopting a
  // final response URL.
  if (SupportsSharedWorker()) {
    std::atomic<bool> initial_request_intercepted{false};
    std::atomic<bool> redirect_target_requested{false};
    URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
        [&](URLLoaderInterceptor::RequestParams* params) {
          if (params->url_request.url == filesystem_worker_url) {
            initial_request_intercepted.store(true);
            WriteRedirectResponse(params->client.get(), non_committable_target);
            return true;
          }
          if (params->url_request.url == non_committable_target) {
            redirect_target_requested.store(true);
            URLLoaderInterceptor::WriteResponse(
                "HTTP/1.1 200 OK\nContent-Type: text/javascript\n\n",
                "onconnect = e => e.ports[0].postMessage('unexpected-body');",
                params->client.get(), /*ssl_info=*/std::nullopt,
                non_committable_target);
            return true;
          }
          return false;
        }));

    EXPECT_EQ("error", EvalJs(main_rfh, JsReplace(R"(
      new Promise(resolve => {
        const worker = new SharedWorker($1);
        worker.onerror = () => resolve('error');
        worker.port.onmessage = e => resolve(e.data);
      })
    )",
                                                  filesystem_worker_url)));
    EXPECT_TRUE(initial_request_intercepted.load());
    EXPECT_FALSE(redirect_target_requested.load());
    EXPECT_TRUE(observer.final_response_urls().empty());
    EXPECT_FALSE(GetSharedWorkerHost(filesystem_worker_url));
  }

  // 3. Worker `data:` main-script loads redirected via
  // `URLLoaderThrottle::WillStartRequest` (before `WorkerScriptLoader` is
  // created) must fail cleanly without crashing or following the redirect.
  {
    std::atomic<bool> redirect_target_requested{false};
    URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
        [&](URLLoaderInterceptor::RequestParams* params) {
          if (params->url_request.url == non_committable_target) {
            redirect_target_requested.store(true);
            URLLoaderInterceptor::WriteResponse(
                "HTTP/1.1 200 OK\nContent-Type: text/javascript\n\n",
                "self.postMessage('unexpected-body');", params->client.get(),
                /*ssl_info=*/std::nullopt, non_committable_target);
            return true;
          }
          return false;
        }));

    WorkerThrottleTestContentBrowserClient throttle_browser_client(
        throttle_redirected_data_url, non_committable_target);
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    TestDedicatedWorkerHostFactoryClient client;
    StartDedicatedWorkerScriptLoadForFrame(
        main_rfh, throttle_redirected_data_url, factory, client);
    EXPECT_TRUE(client.script_load_start_failed());
    EXPECT_FALSE(client.script_load_started());
    EXPECT_FALSE(client.main_script_load_params());
    EXPECT_FALSE(redirect_target_requested.load());
    EXPECT_TRUE(observer.final_response_urls().empty());

    if (SupportsSharedWorker()) {
      EXPECT_EQ("error",
                EvalJs(main_rfh, JsReplace(R"(
        new Promise(resolve => {
          const worker = new SharedWorker($1);
          worker.onerror = () => resolve('error');
          worker.port.onmessage = e => resolve(e.data);
        })
      )",
                                           throttle_redirected_data_url)));
      EXPECT_FALSE(redirect_target_requested.load());
      EXPECT_TRUE(observer.final_response_urls().empty());
    }
  }

  // 3b. Non-local, non-HTTP(S) main-script load redirected via
  // `URLLoaderThrottle::WillStartRequest` to an unsafe target (`file:`) must
  // also be rejected by `!IsSafeRedirectTarget(...)` in `WorkerScriptFetcher`.
  {
    std::atomic<bool> unsafe_target_requested{false};
    URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
        [&](URLLoaderInterceptor::RequestParams* params) {
          if (params->url_request.url == non_committable_sw_url) {
            unsafe_target_requested.store(true);
            URLLoaderInterceptor::WriteResponse(
                "HTTP/1.1 200 OK\nContent-Type: text/javascript\n\n",
                "self.postMessage('unexpected-body');", params->client.get(),
                /*ssl_info=*/std::nullopt, non_committable_sw_url);
            return true;
          }
          return false;
        }));

    WorkerThrottleTestContentBrowserClient throttle_browser_client(
        non_committable_target, non_committable_sw_url);
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    TestDedicatedWorkerHostFactoryClient client;
    StartDedicatedWorkerScriptLoadForFrame(main_rfh, non_committable_target,
                                           factory, client);
    EXPECT_TRUE(client.script_load_start_failed());
    EXPECT_FALSE(client.script_load_started());
    EXPECT_FALSE(client.main_script_load_params());
    EXPECT_FALSE(unsafe_target_requested.load());
    EXPECT_TRUE(observer.final_response_urls().empty());
  }

  // 4. Local-scheme response sanitization: an unredirected `about:blank`
  // response carrying unexpected `url_list_via_service_worker` metadata must
  // have its service worker metadata stripped before reaching the renderer.
  {
    URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
        [&](URLLoaderInterceptor::RequestParams* params) {
          if (params->url_request.url != about_blank_url) {
            return false;
          }
          WriteWorkerScriptResponseWithServiceWorkerUrlList(
              params->client.get(), {non_committable_sw_url});
          return true;
        }));

    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    TestDedicatedWorkerHostFactoryClient client;
    StartDedicatedWorkerScriptLoadForFrame(main_rfh, about_blank_url, factory,
                                           client);
    EXPECT_TRUE(client.script_load_started());
    EXPECT_FALSE(client.script_load_start_failed());
    ASSERT_TRUE(client.main_script_load_params());
    EXPECT_FALSE(client.main_script_load_params()
                     ->response_head->was_fetched_via_service_worker);
    EXPECT_TRUE(client.main_script_load_params()
                    ->response_head->url_list_via_service_worker.empty());
    ASSERT_EQ(1u, observer.final_response_urls().size());
    EXPECT_EQ(about_blank_url, observer.final_response_urls().back());
  }

  // 5. Positive controls: legitimate same-origin HTTPS worker redirects and
  // unredirected `blob:` and `data:` workers continue to succeed.
  {
    URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
        [&](URLLoaderInterceptor::RequestParams* params) {
          if (params->url_request.url != plain_https_worker_url) {
            return false;
          }
          URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-Type: text/javascript\n\n",
              "self.postMessage('https-redirect-ok');", params->client.get(),
              /*ssl_info=*/std::nullopt, plain_https_worker_url);
          return true;
        }));

    EXPECT_EQ("https-redirect-ok",
              EvalJs(main_rfh, JsReplace(R"(
      new Promise((resolve, reject) => {
        const worker = new Worker($1);
        worker.onmessage = e => resolve(e.data);
        worker.onerror = () => reject(new Error('https worker failed'));
      })
    )",
                                         redirected_https_worker_url)));
    EXPECT_EQ(plain_https_worker_url, observer.final_response_urls().back());
  }

  EXPECT_EQ("blob-ok", EvalJs(main_rfh, R"(
    new Promise((resolve, reject) => {
      const blob = new Blob(["postMessage('blob-ok');"],
                            {type: 'text/javascript'});
      const worker = new Worker(URL.createObjectURL(blob));
      worker.onmessage = e => resolve(e.data);
      worker.onerror = () => reject(new Error('blob worker failed'));
    })
  )"));
  EXPECT_TRUE(observer.final_response_urls().back().SchemeIsBlob());

  EXPECT_EQ("data-ok", EvalJs(main_rfh, R"(
    new Promise((resolve, reject) => {
      const worker = new Worker("data:text/javascript,postMessage('data-ok');");
      worker.onmessage = e => resolve(e.data);
      worker.onerror = () => reject(new Error('data worker failed'));
    })
  )"));
  EXPECT_TRUE(observer.final_response_urls().back().SchemeIs(url::kDataScheme));
}

class PartialSiteIsolationSharedWorkerBrowserTest : public WorkerTest {
 public:
  PartialSiteIsolationSharedWorkerBrowserTest() {
    partial_site_isolation_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kDefaultSiteInstanceGroups,
                              features::
                                  kSiteIsolationForCrossOriginOpenerPolicy},
        /*disabled_features=*/{features::kOriginKeyedProcessesByDefault,
                               features::kStrictOriginIsolation});
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    WorkerTest::SetUpCommandLine(command_line);
    command_line->RemoveSwitch(switches::kSitePerProcess);
  }

  void SetUpOnMainThread() override {
    SiteIsolationPolicy::DisableFlagCachingForTesting();
    test_browser_client_ =
        std::make_unique<PartialSiteIsolationContentBrowserClient>();
    ssl_server()->RegisterRequestHandler(base::BindRepeating(
        &PartialSiteIsolationSharedWorkerBrowserTest::HandleSameOriginModule,
        base::Unretained(this)));
    WorkerTest::SetUpOnMainThread();
  }

  void TearDownOnMainThread() override {
    RenderProcessHost::SetMaxRendererProcessCount(0);
    WorkerTest::TearDownOnMainThread();
    test_browser_client_.reset();
  }

 private:
  class PartialSiteIsolationContentBrowserClient
      : public ContentBrowserTestContentBrowserClient {
   public:
    bool ShouldDisableSiteIsolation(
        SiteIsolationMode site_isolation_mode) override {
      return site_isolation_mode == SiteIsolationMode::kStrictSiteIsolation;
    }

    bool ShouldEnableStrictSiteIsolation() override { return false; }
  };

  std::unique_ptr<net::test_server::HttpResponse> HandleSameOriginModule(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url != "/corp_same_origin_module.js") {
      return nullptr;
    }
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/javascript");
    response->AddCustomHeader("Cross-Origin-Resource-Policy", "same-origin");
    auto cookie_it = request.headers.find("Cookie");
    const std::string cookie_value =
        cookie_it != request.headers.end() ? cookie_it->second : kNoCookie;
    response->set_content(
        base::StrCat({"export const receivedCookie = '", cookie_value, "';"}));
    return response;
  }

  std::unique_ptr<PartialSiteIsolationContentBrowserClient>
      test_browser_client_;
  base::test::ScopedFeatureList partial_site_isolation_feature_list_;
};

// Verifies that under partial Site Isolation at the renderer process limit,
// SharedWorkers (data:, blob:, and HTTPS) created by a cross-origin-isolated
// page of a process-isolated site/origin remain locked to the creator's
// site/origin rather than being pooled into an unlocked renderer process, while
// non-isolated sites continue to share unlocked processes normally.
IN_PROC_BROWSER_TEST_F(
    PartialSiteIsolationSharedWorkerBrowserTest,
    CrossOriginIsolatedCreatorSharedWorkerPreservesSiteIsolation) {
  if (!SupportsSharedWorker()) {
    return;
  }

  ASSERT_FALSE(SiteIsolationPolicy::UseDedicatedProcessesForAllSites());
  ASSERT_TRUE(SiteIsolationPolicy::AreDynamicIsolatedOriginsEnabled(
      *shell()->web_contents()->GetBrowserContext()));
  ASSERT_TRUE(SiteIsolationPolicy::IsSiteIsolationForCOOPEnabled());

  RenderProcessHost::SetMaxRendererProcessCount(1);

  // 1. Load a non-isolated site (`b.test`) so that an unlocked renderer process
  // exists and the renderer process limit is reached.
  Shell* non_isolated_shell = CreateBrowser();
  ASSERT_TRUE(NavigateToURL(non_isolated_shell,
                            ssl_server()->GetURL("b.test", "/title1.html")));
  RenderFrameHostImpl* non_isolated_rfh = static_cast<RenderFrameHostImpl*>(
      non_isolated_shell->web_contents()->GetPrimaryMainFrame());
  RenderProcessHost* unlocked_rph = non_isolated_rfh->GetProcess();
  ASSERT_TRUE(unlocked_rph->GetProcessLock().AllowsAnySite());
  ASSERT_TRUE(RenderProcessHost::IsProcessLimitReached());

  // 2. Configure SameSite=None and SameSite=Strict cookies on `a.test` and load
  // a cross-origin-isolated (`COOP: same-origin` + `COEP: require-corp`) page
  // on `a.test` without user activation.
  ASSERT_TRUE(SetCookie(
      shell()->web_contents()->GetBrowserContext(),
      ssl_server()->GetURL("a.test", "/"),
      base::StrCat({kSameSiteNoneCookie, "; SameSite=None; Secure"})));
  ASSERT_TRUE(SetCookie(
      shell()->web_contents()->GetBrowserContext(),
      ssl_server()->GetURL("a.test", "/"),
      base::StrCat({kSameSiteStrictCookie, "; SameSite=Strict; Secure"})));

  const GURL a_module_url =
      ssl_server()->GetURL("a.test", "/corp_same_origin_module.js");
  const GURL a_data_worker_url(base::StrCat(
      {"data:text/javascript,",
       base::EscapeQueryParamValue(
           JsReplace("import {receivedCookie} from $1;"
                     "onconnect = e => e.ports[0].postMessage(receivedCookie);",
                     a_module_url),
           /*use_plus=*/false)}));

  // Cross-site control: `b.test`'s data: module SharedWorker cannot import
  // `a.test`'s `Cross-Origin-Resource-Policy: same-origin` module. Run before
  // creating `coi_shell` so `non_isolated_shell` stays frontmost/unoccluded.
  EXPECT_EQ("worker-error",
            EvalJs(non_isolated_rfh, JsReplace(R"(
    new Promise(resolve => {
      window.crossWorker =
          new SharedWorker($1, {type: 'module', name: 'b-cross-worker'});
      window.crossWorker.onerror = () => resolve('worker-error');
      window.crossWorker.port.onmessage = e => resolve(e.data);
    })
  )",
                                               a_data_worker_url)));

  Shell* coi_shell = CreateBrowser();
  const GURL coi_url =
      ssl_server()->GetURL("a.test", "/cross-origin-isolated.html");
  const url::Origin a_origin = url::Origin::Create(coi_url);
  ASSERT_TRUE(NavigateToURL(coi_shell, coi_url));
  RenderFrameHostImpl* coi_rfh = static_cast<RenderFrameHostImpl*>(
      coi_shell->web_contents()->GetPrimaryMainFrame());
  RenderProcessHost* coi_rph = coi_rfh->GetProcess();
  ASSERT_NE(coi_rph, unlocked_rph);
  ASSERT_TRUE(coi_rph->GetProcessLock().IsLockedToSite());
  ASSERT_TRUE(
      coi_rph->GetProcessLock().GetWebExposedIsolationInfo().is_isolated());

  // 3. Create a data: module SharedWorker from `a.test` that statically imports
  // a CORP: same-origin module from `a.test`. Because data: workers derive a
  // cross-site opaque StorageKey, the static import must succeed using outside
  // settings with the SameSite=None cookie (and without SameSite=Strict), and
  // the worker must run in a non-COI process locked to `a.test` rather than
  // `unlocked_rph`.
  EXPECT_EQ(kSameSiteNoneCookie, EvalJs(coi_rfh, JsReplace(R"(
    new Promise((resolve, reject) => {
      window.dataWorker = new SharedWorker($1, {
        type: 'module',
        name: 'coi-data-worker'
      });
      window.dataWorker.onerror = () => reject(new Error('worker error'));
      window.dataWorker.port.onmessage = e => resolve(e.data);
    })
  )",
                                                           a_data_worker_url)));

  SharedWorkerHost* a_data_host = GetSharedWorkerHostForOrigin(
      a_data_worker_url, "coi-data-worker", a_origin);
  ASSERT_TRUE(a_data_host);
  RenderProcessHost* a_data_worker_rph = a_data_host->GetProcessHost();
  EXPECT_NE(a_data_worker_rph, unlocked_rph);
  EXPECT_NE(a_data_worker_rph, coi_rph);
  EXPECT_TRUE(a_data_worker_rph->GetProcessLock().IsLockedToSite());
  EXPECT_FALSE(a_data_worker_rph->GetProcessLock()
                   .GetWebExposedIsolationInfo()
                   .is_isolated());
  EXPECT_EQ(GURL("https://a.test/"),
            a_data_worker_rph->GetProcessLock().GetProcessLockURL());

  // 4. A same-origin HTTPS SharedWorker created from `a.test` before user
  // activation must likewise preserve COOP-requested site isolation in its new
  // BrowsingInstance rather than pooling into `unlocked_rph`.
  const GURL a_https_worker_url = ssl_server()->GetURL(
      "a.test", "/workers/messageport_worker_coep_require_corp.js");
  EXPECT_EQ("Worker connected.", EvalJs(coi_rfh, R"(
    new Promise(resolve => {
      window.httpsWorker =
          new SharedWorker('/workers/messageport_worker_coep_require_corp.js');
      window.httpsWorker.onerror = () => resolve('Worker blocked.');
      window.httpsWorker.port.onmessage = e => resolve(e.data);
    })
  )"));
  SharedWorkerHost* a_https_host = GetSharedWorkerHost(a_https_worker_url);
  ASSERT_TRUE(a_https_host);
  RenderProcessHost* a_https_worker_rph = a_https_host->GetProcessHost();
  EXPECT_NE(a_https_worker_rph, unlocked_rph);
  EXPECT_TRUE(a_https_worker_rph->GetProcessLock().IsLockedToSite());
  EXPECT_EQ(GURL("https://a.test/"),
            a_https_worker_rph->GetProcessLock().GetProcessLockURL());

  // 5. Explicitly isolated origins (e.g. post-activation dynamic isolated
  // origins or `--isolate-origins`) with cross-origin isolation also isolate
  // data: SharedWorkers to their isolated origin/site.
  const GURL isolated_b_coi_url =
      ssl_server()->GetURL("isolated.b.test", "/cross-origin-isolated.html");
  const url::Origin isolated_b_origin = url::Origin::Create(isolated_b_coi_url);
  ChildProcessSecurityPolicy::GetInstance()->AddFutureIsolatedOrigins(
      {isolated_b_origin},
      ChildProcessSecurityPolicy::IsolatedOriginSource::USER_TRIGGERED,
      shell()->web_contents()->GetBrowserContext());

  Shell* isolated_origin_shell = CreateBrowser();
  ASSERT_TRUE(NavigateToURL(isolated_origin_shell, isolated_b_coi_url));
  const GURL d_data_worker_url(
      "data:text/javascript,onconnect=e=>e.ports[0].postMessage('ready');");
  EXPECT_EQ("ready",
            EvalJs(isolated_origin_shell, JsReplace(R"(
    new Promise((resolve, reject) => {
      window.dWorker = new SharedWorker($1, 'isolated-origin-data-worker');
      window.dWorker.onerror = () => reject(new Error('worker error'));
      window.dWorker.port.onmessage = e => resolve(e.data);
    })
  )",
                                                    d_data_worker_url)));
  SharedWorkerHost* d_data_host = GetSharedWorkerHostForOrigin(
      d_data_worker_url, "isolated-origin-data-worker", isolated_b_origin);
  ASSERT_TRUE(d_data_host);
  RenderProcessHost* d_worker_rph = d_data_host->GetProcessHost();
  EXPECT_NE(d_worker_rph, unlocked_rph);
  EXPECT_TRUE(d_worker_rph->GetProcessLock().IsLockedToSite());
  EXPECT_EQ(GURL("https://isolated.b.test/"),
            d_worker_rph->GetProcessLock().GetProcessLockURL());

  // 6. Origin-Agent-Cluster (`?1`) + COI creator preserves origin-keyed process
  // isolation for blob: URL SharedWorkers rather than pooling into
  // `unlocked_rph`.
  Shell* oac_shell = CreateBrowser();
  const GURL sub_d_url = ssl_server()->GetURL(
      "sub.d.test",
      "/set-header?Cross-Origin-Opener-Policy: same-origin&"
      "Cross-Origin-Embedder-Policy: require-corp&"
      "Origin-Agent-Cluster: ?1");
  const url::Origin sub_d_origin = url::Origin::Create(sub_d_url);
  ASSERT_TRUE(NavigateToURL(oac_shell, sub_d_url));
  RenderFrameHostImpl* sub_d_rfh = static_cast<RenderFrameHostImpl*>(
      oac_shell->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(sub_d_rfh->GetSiteInstance()->IsCrossOriginIsolated());

  const std::string blob_worker_url_str = EvalJs(sub_d_rfh, R"(
    new Promise((resolve, reject) => {
      const blob = new Blob(
          ["onconnect = e => e.ports[0].postMessage('blob-ready');"],
          {type: 'text/javascript'});
      const blobUrl = URL.createObjectURL(blob);
      window.oacBlobWorker = new SharedWorker(blobUrl, 'oac-blob-worker');
      window.oacBlobWorker.onerror = () => reject(new Error('blob error'));
      window.oacBlobWorker.port.onmessage = () => resolve(blobUrl);
    })
  )")
                                              .ExtractString();
  SharedWorkerHost* oac_blob_host = GetSharedWorkerHostForOrigin(
      GURL(blob_worker_url_str), "oac-blob-worker", sub_d_origin);
  ASSERT_TRUE(oac_blob_host);
  RenderProcessHost* oac_blob_worker_rph = oac_blob_host->GetProcessHost();
  EXPECT_NE(oac_blob_worker_rph, unlocked_rph);
  EXPECT_TRUE(oac_blob_worker_rph->GetProcessLock().IsLockedToSite());
  ASSERT_TRUE(oac_blob_worker_rph->GetProcessLock()
                  .agent_cluster_key()
                  .IsOriginKeyed());
  EXPECT_EQ(
      sub_d_origin,
      oac_blob_worker_rph->GetProcessLock().agent_cluster_key().GetOrigin());

  // 7. A same-site subframe (`other.d.test`, without OAC) inside the
  // pre-activation COOP+COEP+OAC main frame (`sub.d.test`) gets a distinct
  // SiteInstance whose own `does_site_request_dedicated_process_for_coop()` is
  // false; its SharedWorker still preserves BrowsingInstance-scoped COOP site
  // isolation rather than pooling into `unlocked_rph`.
  const GURL other_d_url = ssl_server()->GetURL(
      "other.d.test",
      "/set-header?Cross-Origin-Embedder-Policy: require-corp&"
      "Cross-Origin-Resource-Policy: same-site");
  const url::Origin other_d_origin = url::Origin::Create(other_d_url);
  ASSERT_TRUE(ExecJs(sub_d_rfh, JsReplace(R"(
    new Promise(resolve => {
      const f = document.createElement('iframe');
      f.src = $1;
      f.onload = resolve;
      document.body.appendChild(f);
    })
  )",
                                          other_d_url)));
  RenderFrameHostImpl* other_d_rfh =
      static_cast<RenderFrameHostImpl*>(ChildFrameAt(sub_d_rfh, 0));
  ASSERT_TRUE(other_d_rfh);
  ASSERT_NE(other_d_rfh->GetSiteInstance(), sub_d_rfh->GetSiteInstance());
  ASSERT_FALSE(other_d_rfh->GetSiteInstance()
                   ->GetSiteInfo()
                   .does_site_request_dedicated_process_for_coop());

  const GURL subframe_data_worker_url(
      "data:text/javascript,onconnect=e=>e.ports[0].postMessage('sub-ok');");
  EXPECT_EQ("sub-ok", EvalJs(other_d_rfh, JsReplace(R"(
    new Promise((resolve, reject) => {
      window.subWorker = new SharedWorker($1, 'subframe-data-worker');
      window.subWorker.onerror = () => reject(new Error('subframe error'));
      window.subWorker.port.onmessage = e => resolve(e.data);
    })
  )",
                                                    subframe_data_worker_url)));
  SharedWorkerHost* subframe_host = GetSharedWorkerHostForOrigin(
      subframe_data_worker_url, "subframe-data-worker", other_d_origin);
  ASSERT_TRUE(subframe_host);
  RenderProcessHost* subframe_worker_rph = subframe_host->GetProcessHost();
  EXPECT_NE(subframe_worker_rph, unlocked_rph);
  EXPECT_TRUE(subframe_worker_rph->GetProcessLock().IsLockedToSite());
  EXPECT_EQ(GURL("https://d.test/"),
            subframe_worker_rph->GetProcessLock().GetProcessLockURL());

  // 8. A page cross-origin isolated via Document-Isolation-Policy (without COOP
  // or OAC) likewise isolates its data: SharedWorker to its origin rather than
  // pooling into `unlocked_rph`, without over-isolating sibling origins on
  // `c.test` below.
  Shell* dip_shell = CreateBrowser();
  const GURL dip_url = ssl_server()->GetURL(
      "dip.c.test",
      "/set-header?Document-Isolation-Policy: isolate-and-require-corp");
  const url::Origin dip_origin = url::Origin::Create(dip_url);
  ASSERT_TRUE(NavigateToURL(dip_shell, dip_url));
  RenderFrameHostImpl* dip_rfh = static_cast<RenderFrameHostImpl*>(
      dip_shell->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(dip_rfh->GetSiteInstance()->IsCrossOriginIsolated());
  ASSERT_FALSE(dip_rfh->GetSiteInstance()
                   ->GetSiteInfo()
                   .does_site_request_dedicated_process_for_coop());

  const GURL dip_data_worker_url(
      "data:text/javascript,onconnect=e=>e.ports[0].postMessage('dip-ok');");
  EXPECT_EQ("dip-ok", EvalJs(dip_rfh, JsReplace(R"(
    new Promise((resolve, reject) => {
      window.dipWorker = new SharedWorker($1, 'dip-data-worker');
      window.dipWorker.onerror = () => reject(new Error('dip error'));
      window.dipWorker.port.onmessage = e => resolve(e.data);
    })
  )",
                                                dip_data_worker_url)));
  SharedWorkerHost* dip_host = GetSharedWorkerHostForOrigin(
      dip_data_worker_url, "dip-data-worker", dip_origin);
  ASSERT_TRUE(dip_host);
  RenderProcessHost* dip_worker_rph = dip_host->GetProcessHost();
  EXPECT_NE(dip_worker_rph, unlocked_rph);
  EXPECT_TRUE(dip_worker_rph->GetProcessLock().IsLockedToSite());
  ASSERT_TRUE(
      dip_worker_rph->GetProcessLock().agent_cluster_key().IsOriginKeyed());
  EXPECT_EQ(dip_origin,
            dip_worker_rph->GetProcessLock().agent_cluster_key().GetOrigin());

  // 9. Positive / non-regression check: another non-isolated site (`c.test`)
  // continues to pool into the existing unlocked renderer process and run data:
  // module SharedWorkers with static imports normally.
  Shell* other_non_isolated_shell = CreateBrowser();
  const GURL c_url = ssl_server()->GetURL("c.test", "/title1.html");
  const url::Origin c_origin = url::Origin::Create(c_url);
  ASSERT_TRUE(NavigateToURL(other_non_isolated_shell, c_url));
  RenderFrameHostImpl* c_rfh = static_cast<RenderFrameHostImpl*>(
      other_non_isolated_shell->web_contents()->GetPrimaryMainFrame());
  EXPECT_EQ(c_rfh->GetProcess(), unlocked_rph);

  const GURL c_module_url =
      ssl_server()->GetURL("c.test", "/corp_same_origin_module.js");
  const GURL c_data_worker_url(base::StrCat(
      {"data:text/javascript,",
       base::EscapeQueryParamValue(
           JsReplace("import {receivedCookie} from $1;"
                     "onconnect = e => e.ports[0].postMessage(receivedCookie);",
                     c_module_url),
           /*use_plus=*/false)}));
  EXPECT_EQ(kNoCookie, EvalJs(c_rfh, JsReplace(R"(
    new Promise((resolve, reject) => {
      window.cWorker = new SharedWorker($1, {
        type: 'module',
        name: 'non-isolated-data-worker'
      });
      window.cWorker.onerror = () => reject(new Error('worker error'));
      window.cWorker.port.onmessage = e => resolve(e.data);
    })
  )",
                                               c_data_worker_url)));
  SharedWorkerHost* c_data_host = GetSharedWorkerHostForOrigin(
      c_data_worker_url, "non-isolated-data-worker", c_origin);
  ASSERT_TRUE(c_data_host);
  EXPECT_EQ(c_data_host->GetProcessHost(), unlocked_rph);
}

}  // namespace content
