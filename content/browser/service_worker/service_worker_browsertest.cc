// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>
#include <stdint.h>

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/byte_size.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/metrics/statistics_recorder.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/services/storage/public/mojom/cache_storage_control.mojom.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/browser/preloading/prefetch/prefetch_features.h"
#include "content/browser/process_lock.h"
#include "content/browser/renderer_host/code_cache_host_impl.h"
#include "content/browser/renderer_host/commit_deferring_condition_runner.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/service_worker/service_worker_client.h"
#include "content/browser/service_worker/service_worker_consts.h"
#include "content/browser/service_worker/service_worker_container_host.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_core_observer.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_controllee_request_handler.h"
#include "content/browser/service_worker/service_worker_fetch_dispatcher.h"
#include "content/browser/service_worker/service_worker_loader_helpers.h"
#include "content/browser/service_worker/service_worker_metrics.h"
#include "content/browser/service_worker/service_worker_registration.h"
#include "content/browser/service_worker/service_worker_test_utils.h"
#include "content/browser/service_worker/service_worker_update_checker.h"
#include "content/browser/service_worker/service_worker_version.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/common/features.h"
#include "content/common/service_worker/forwarded_race_network_request_url_loader_factory.h"
#include "content/common/service_worker/race_network_request_url_loader_client.h"
#include "content/common/service_worker/race_network_request_write_buffer_manager.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/console_message.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/cors_origin_pattern_setter.h"
#include "content/public/browser/frame_accept_header.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/preload_pipeline_info.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/service_worker_context_observer.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/isolated_world_ids.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/commit_message_delayer.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/content_mock_cert_verifier.h"
#include "content/public/test/mock_client_hints_controller_delegate.h"
#include "content/public/test/navigation_handle_observer.h"
#include "content/public/test/prefetch_test_util.h"
#include "content/public/test/preloading_test_util.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "content/shell/browser/shell.h"
#include "content/shell/browser/shell_browser_context.h"
#include "content/shell/common/shell_switches.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "content/test/mock_commit_deferring_condition.h"
#include "media/media_buildflags.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "net/base/features.h"
#include "net/base/host_port_pair.h"
#include "net/base/test_completion_callback.h"
#include "net/base/url_util.h"
#include "net/cert/cert_status_flags.h"
#include "net/dns/mock_host_resolver.h"
#include "net/filter/filter_source_stream_test_util.h"
#include "net/http/http_no_vary_search_data.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/network_switches.h"
#include "services/network/public/cpp/parsed_headers.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/service_worker_router_info.mojom-shared.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "storage/browser/test/blob_test_utils.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/blink/public/common/service_worker/service_worker_status_code.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/loader/code_cache.mojom-test-utils.h"
#include "third_party/blink/public/mojom/loader/fetch_client_settings_object.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration_options.mojom.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host_factory.mojom.h"
#include "third_party/blink/public/mojom/worker/worker_main_script_load_params.mojom.h"
#include "third_party/re2/src/re2/re2.h"

using blink::mojom::CacheStorageError;

namespace content {

namespace {
using MainResourceLoadCompletedUkmEntry =
    ukm::builders::ServiceWorker_MainResourceLoadCompleted;
using net::test_server::EmbeddedTestServer;

// V8ScriptRunner::setCacheTimeStamp() stores 16 byte data (marker + tag +
// timestamp).
const int kV8CacheTimeStampDataSize =
    sizeof(uint32_t) + sizeof(uint32_t) + sizeof(double);

// Binds a TrustedURLLoaderHeaderClient on kServiceWorkerScript factories,
// exercising the WillCreateURLLoaderFactory header_client code path used when
// extensions or header-modifying proxies are active.
class HeaderClientServiceWorkerBrowserClient
    : public ContentBrowserTestContentBrowserClient,
      public network::mojom::TrustedURLLoaderHeaderClient {
 public:
  HeaderClientServiceWorkerBrowserClient() = default;
  ~HeaderClientServiceWorkerBrowserClient() override = default;

  size_t bound_count() const { return bound_count_; }

  // ContentBrowserClient:
  void WillCreateURLLoaderFactory(
      BrowserContext* browser_context,
      RenderFrameHost* frame,
      int render_process_id,
      URLLoaderFactoryType type,
      const url::Origin& request_initiator,
      const net::IsolationInfo& isolation_info,
      std::optional<int64_t> navigation_id,
      ukm::SourceIdObj ukm_source_id,
      network::URLLoaderFactoryBuilder& factory_builder,
      mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*
          header_client,
      bool* bypass_redirect_checks,
      bool* disable_secure_dns,
      network::mojom::URLLoaderFactoryOverridePtr* factory_override,
      scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner,
      bool is_for_network_service) override {
    ContentBrowserTestContentBrowserClient::WillCreateURLLoaderFactory(
        browser_context, frame, render_process_id, type, request_initiator,
        isolation_info, std::move(navigation_id), ukm_source_id,
        factory_builder, header_client, bypass_redirect_checks,
        disable_secure_dns, factory_override,
        std::move(navigation_response_task_runner), is_for_network_service);
    if (type == URLLoaderFactoryType::kServiceWorkerScript && header_client &&
        !header_client->is_valid()) {
      receivers_.Add(this, header_client->InitWithNewPipeAndPassReceiver());
      ++bound_count_;
    }
  }

  // network::mojom::TrustedURLLoaderHeaderClient:
  void OnLoaderCreated(
      int32_t request_id,
      mojo::PendingReceiver<network::mojom::TrustedHeaderClient> receiver)
      override {}
  void OnLoaderForCorsPreflightCreated(
      const network::ResourceRequest& request,
      mojo::PendingReceiver<network::mojom::TrustedHeaderClient> receiver)
      override {}
  void OnLoaderFailedWithRemoteEndpoint(
      int32_t request_id,
      const net::IPEndPoint& remote_endpoint) override {}

 private:
  mojo::ReceiverSet<network::mojom::TrustedURLLoaderHeaderClient> receivers_;
  size_t bound_count_ = 0;
};

void ExpectRegisterResultAndRun(blink::ServiceWorkerStatusCode expected,
                                base::RepeatingClosure continuation,
                                blink::ServiceWorkerStatusCode actual) {
  EXPECT_EQ(expected, actual);
  continuation.Run();
}

void ExpectUnregisterResultAndRun(
    blink::ServiceWorkerStatusCode expected_status,
    base::RepeatingClosure continuation,
    blink::ServiceWorkerStatusCode actual_status) {
  EXPECT_EQ(expected_status, actual_status);
  continuation.Run();
}

class WorkerStateObserver : public ServiceWorkerContextCoreObserver {
 public:
  WorkerStateObserver(scoped_refptr<ServiceWorkerContextWrapper> context,
                      ServiceWorkerVersion::Status target)
      : context_(std::move(context)), target_(target) {
    observation_.Observe(context_.get());
  }

  WorkerStateObserver(const WorkerStateObserver&) = delete;
  WorkerStateObserver& operator=(const WorkerStateObserver&) = delete;

  ~WorkerStateObserver() override = default;

  // ServiceWorkerContextCoreObserver overrides.
  void OnVersionStateChanged(int64_t version_id,
                             const GURL& scope,
                             const blink::StorageKey& key,
                             ServiceWorkerVersion::Status) override {
    const ServiceWorkerVersion* version = context_->GetLiveVersion(version_id);
    if (version->status() == target_) {
      context_->RemoveObserver(this);
      version_id_ = version_id;
      registration_id_ = version->registration_id();
      run_loop_.Quit();
    }
  }
  void Wait() { run_loop_.Run(); }

  int64_t registration_id() { return registration_id_; }
  int64_t version_id() { return version_id_; }

 private:
  int64_t registration_id_ = blink::mojom::kInvalidServiceWorkerRegistrationId;
  int64_t version_id_ = blink::mojom::kInvalidServiceWorkerVersionId;

  base::RunLoop run_loop_;
  scoped_refptr<ServiceWorkerContextWrapper> context_;
  const ServiceWorkerVersion::Status target_;
  base::ScopedObservation<ServiceWorkerContextWrapper,
                          ServiceWorkerContextCoreObserver>
      observation_{this};
};

class WorkerClientDestroyedObserver : public ServiceWorkerContextCoreObserver {
 public:
  explicit WorkerClientDestroyedObserver(ServiceWorkerContextWrapper* context) {
    // `context` must outlive this observer.
    scoped_observation_.Observe(context);
  }
  ~WorkerClientDestroyedObserver() override = default;

  void WaitUntilDestroyed() { run_loop_.Run(); }

  // ServiceWorkerContextCoreObserver overrides.
  void OnClientDestroyed(ukm::SourceId client_source_id,
                         const GURL& url,
                         blink::mojom::ServiceWorkerClientType type) override {
    run_loop_.Quit();
  }

 private:
  base::RunLoop run_loop_;
  base::ScopedObservation<ServiceWorkerContextWrapper,
                          ServiceWorkerContextCoreObserver>
      scoped_observation_{this};
};

std::unique_ptr<net::test_server::HttpResponse> VerifySaveDataHeaderInRequest(
    const net::test_server::HttpRequest& request) {
  if (request.relative_url != "/service_worker/generated_sw.js") {
    return nullptr;
  }
  auto it = request.headers.find("Save-Data");
  EXPECT_NE(request.headers.end(), it);
  EXPECT_EQ("on", it->second);

  std::unique_ptr<net::test_server::BasicHttpResponse> http_response(
      new net::test_server::BasicHttpResponse());
  http_response->set_content_type("text/javascript");
  return std::move(http_response);
}

std::unique_ptr<net::test_server::HttpResponse>
VerifySaveDataNotInAccessControlRequestHeader(
    const net::test_server::HttpRequest& request) {
  if (request.method == net::test_server::METHOD_OPTIONS) {
    // 'Save-Data' is not added to the CORS preflight request.
    auto it = request.headers.find("Save-Data");
    EXPECT_EQ(request.headers.end(), it);
  } else {
    // 'Save-Data' is added to the actual request, as expected.
    auto it = request.headers.find("Save-Data");
    EXPECT_NE(request.headers.end(), it);
    EXPECT_EQ("on", it->second);
  }

  std::unique_ptr<net::test_server::BasicHttpResponse> http_response(
      new net::test_server::BasicHttpResponse());
  if (request.method == net::test_server::METHOD_OPTIONS) {
    // Access-Control-Request-Headers should contain 'X-Custom-Header' and not
    // contain 'Save-Data'.
    auto acrh_iter = request.headers.find("Access-Control-Request-Headers");
    EXPECT_NE(request.headers.end(), acrh_iter);
    EXPECT_NE(std::string::npos, acrh_iter->second.find("x-custom-header"));
    EXPECT_EQ(std::string::npos, acrh_iter->second.find("save-data"));
    http_response->AddCustomHeader("Access-Control-Allow-Headers",
                                   acrh_iter->second);
    http_response->AddCustomHeader("Access-Control-Allow-Methods", "GET");
    http_response->AddCustomHeader("Access-Control-Allow-Origin", "*");
  } else {
    http_response->AddCustomHeader("Access-Control-Allow-Origin", "*");
    http_response->set_content("PASS");
  }
  return std::move(http_response);
}

std::unique_ptr<net::test_server::HttpResponse> HandleServerTimingRequest(
    const net::test_server::HttpRequest& request) {
  if (request.relative_url != "/server_timing_test" &&
      request.relative_url != "/server_timing_test_tao") {
    return nullptr;
  }
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html");
  response->AddCustomHeader("Access-Control-Allow-Origin", "*");
  response->AddCustomHeader("Access-Control-Expose-Headers", "Server-Timing");
  response->AddCustomHeader("Server-Timing", "db;dur=53");
  if (request.relative_url == "/server_timing_test_tao") {
    response->AddCustomHeader("Timing-Allow-Origin", "*");
  }
  response->set_content(
      "<html><body>sample content for timing test</body></html>");
  return response;
}

void CountScriptResources(ServiceWorkerContextWrapper* wrapper,
                          const GURL& scope,
                          int* num_resources) {
  *num_resources = -1;

  std::vector<ServiceWorkerRegistrationInfo> infos =
      wrapper->GetAllLiveRegistrationInfo();
  if (infos.empty()) {
    return;
  }

  int version_id;
  size_t index = infos.size() - 1;
  if (infos[index].installing_version.version_id !=
      blink::mojom::kInvalidServiceWorkerVersionId) {
    version_id = infos[index].installing_version.version_id;
  } else if (infos[index].waiting_version.version_id !=
             blink::mojom::kInvalidServiceWorkerVersionId) {
    version_id = infos[1].waiting_version.version_id;
  } else if (infos[index].active_version.version_id !=
             blink::mojom::kInvalidServiceWorkerVersionId) {
    version_id = infos[index].active_version.version_id;
  } else {
    return;
  }

  ServiceWorkerVersion* version = wrapper->GetLiveVersion(version_id);
  *num_resources = static_cast<int>(version->script_cache_map()->size());
}

void StoreString(std::string* result,
                 base::OnceClosure callback,
                 base::Value value) {
  if (result && value.is_string()) {
    *result = value.GetString();
  }
  std::move(callback).Run();
}

int GetInt(const base::DictValue& dict, std::string_view key) {
  std::optional<int> out = dict.FindInt(key);
  EXPECT_TRUE(out.has_value());
  return out.value_or(0);
}

std::string GetString(const base::DictValue& dict, std::string_view key) {
  const std::string* out = dict.FindString(key);
  EXPECT_TRUE(out);
  return out ? *out : std::string();
}

bool GetBoolean(const base::DictValue& dict, std::string_view key) {
  std::optional<bool> out = dict.FindBool(key);
  EXPECT_TRUE(out.has_value());
  return out.value_or(false);
}

bool CheckHeader(const base::DictValue& dict,
                 std::string_view header_name,
                 std::string_view header_value) {
  const base::ListValue* headers = dict.FindList("headers");
  if (!headers) {
    ADD_FAILURE();
    return false;
  }

  for (const auto& header : *headers) {
    if (!header.is_list()) {
      ADD_FAILURE();
      return false;
    }
    const base::ListValue& name_value_pair = header.GetList();
    if (name_value_pair.size() != 2u) {
      ADD_FAILURE();
      return false;
    }
    const std::string* name = name_value_pair[0].GetIfString();
    if (!name) {
      ADD_FAILURE();
      return false;
    }

    const std::string* value = name_value_pair[1].GetIfString();
    if (!value) {
      ADD_FAILURE();
      return false;
    }

    if (*name == header_name && *value == header_value) {
      return true;
    }
  }
  return false;
}

bool HasHeader(const base::DictValue& dict, std::string_view header_name) {
  const base::ListValue* headers = dict.FindList("headers");
  if (!headers) {
    ADD_FAILURE();
    return false;
  }

  for (const auto& header : *headers) {
    if (!header.is_list()) {
      ADD_FAILURE();
      return false;
    }
    const base::ListValue& name_value_pair = header.GetList();
    if (name_value_pair.size() != 2u) {
      ADD_FAILURE();
      return false;
    }
    const std::string* name = name_value_pair[0].GetIfString();
    if (!name) {
      ADD_FAILURE();
      return false;
    }

    if (*name == header_name) {
      return true;
    }
  }
  return false;
}

const char kNavigationPreloadNetworkError[] =
    "NetworkError: The service worker navigation preload request failed due to "
    "a network error. This may have been an actual network error, or caused by "
    "the browser simulating offline to see if the page works offline: "
    "see https://w3c.github.io/manifest/#installability-signals";

void CheckPageIsMarkedSecure(
    Shell* shell,
    scoped_refptr<net::X509Certificate> expected_certificate) {
  NavigationEntry* entry =
      shell->web_contents()->GetController().GetVisibleEntry();
  EXPECT_TRUE(entry->GetSSL().initialized);
  EXPECT_FALSE(!!(entry->GetSSL().content_status &
                  SSLStatus::DISPLAYED_INSECURE_CONTENT));
  EXPECT_TRUE(expected_certificate->EqualsExcludingChain(
      entry->GetSSL().certificate.get()));
  EXPECT_FALSE(net::IsCertStatusError(entry->GetSSL().cert_status));
}

}  // namespace

class ServiceWorkerBrowserTest : public ContentBrowserTest {
 protected:
  ServiceWorkerBrowserTest() = default;

  void SetUpOnMainThread() override {
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    SetServiceWorkerContextWrapper();
    ShellContentBrowserClient::Get()
        ->browser_context()
        ->set_client_hints_controller_delegate(
            &client_hints_controller_delegate_);
  }

  void TearDownOnMainThread() override {
    // Flush remote storage control so that all pending callbacks are executed.
    wrapper()
        ->context()
        ->registry()
        .GetRemoteStorageControl()
        .FlushForTesting();
    content::RunAllTasksUntilIdle();
    wrapper_ = nullptr;
  }

  void SetServiceWorkerContextWrapper() {
    StoragePartition* partition = shell()
                                      ->web_contents()
                                      ->GetBrowserContext()
                                      ->GetDefaultStoragePartition();
    wrapper_ = static_cast<ServiceWorkerContextWrapper*>(
        partition->GetServiceWorkerContext());
  }

  // Starts the test server and navigates the renderer to an empty page. Call
  // this after adding all request handlers to the test server. Adding handlers
  // after the test server has started is not allowed.
  void StartServerAndNavigateToSetup() {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    embedded_test_server()->StartAcceptingConnections();

    // Navigate to the page to set up a renderer page (where we can embed
    // a worker).
    NavigateToURLBlockUntilNavigationsComplete(
        shell(), embedded_test_server()->GetURL("/service_worker/empty.html"),
        1);
  }

  ServiceWorkerContextWrapper* wrapper() { return wrapper_.get(); }
  ServiceWorkerContext* public_context() { return wrapper(); }

  blink::ServiceWorkerStatusCode FindRegistration(const GURL& document_url) {
    blink::ServiceWorkerStatusCode status;
    base::RunLoop loop;
    wrapper()->FindReadyRegistrationForClientUrl(
        document_url,
        blink::StorageKey::CreateFirstParty(url::Origin::Create(document_url)),
        base::BindLambdaForTesting(
            [&](blink::ServiceWorkerStatusCode find_status,
                scoped_refptr<ServiceWorkerRegistration> registration) {
              status = find_status;
              if (!registration.get()) {
                EXPECT_NE(blink::ServiceWorkerStatusCode::kOk, status);
              }
              loop.Quit();
            }));
    loop.Run();
    return status;
  }

 private:
  scoped_refptr<ServiceWorkerContextWrapper> wrapper_;
  MockClientHintsControllerDelegate client_hints_controller_delegate_{
      content::GetShellUserAgentMetadata()};
};

class MockContentBrowserClient : public ContentBrowserTestContentBrowserClient {
 public:
  MockContentBrowserClient() : data_saver_enabled_(false) {}

  ~MockContentBrowserClient() override = default;

  void set_data_saver_enabled(bool enabled) { data_saver_enabled_ = enabled; }

  void set_synthetic_response_enabled(bool enabled) {
    synthetic_response_enabled_ = enabled;
  }

  // ContentBrowserClient overrides:
  bool IsDataSaverEnabled(BrowserContext* context) override {
    return data_saver_enabled_;
  }

  bool IsServiceWorkerSyntheticResponseAllowed(
      content::BrowserContext* browser_context,
      const GURL& url) override {
    return synthetic_response_enabled_;
  }

  void OverrideWebPreferences(WebContents* web_contents,
                              SiteInstance& main_frame_site,
                              blink::web_pref::WebPreferences* prefs) override {
    prefs->data_saver_enabled = data_saver_enabled_;
  }

 private:
  bool data_saver_enabled_;
  bool synthetic_response_enabled_ = false;
};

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
    if (version_id_ == blink::mojom::kInvalidServiceWorkerVersionId) {
      run_loop_.Run();
    }
  }

  void OnVersionStartedRunning(
      int64_t version_id,
      const ServiceWorkerRunningInfo& running_info) override {
    version_id_ = version_id;

    if (run_loop_.running()) {
      run_loop_.Quit();
    }
  }

 private:
  base::RunLoop run_loop_;
  base::ScopedObservation<ServiceWorkerContext, ServiceWorkerContextObserver>
      scoped_context_observation_{this};
  int64_t version_id_ = blink::mojom::kInvalidServiceWorkerVersionId;
};

// Tests the |top_frame_origin| and |request_initiator| on the main resource and
// subresource requests from service workers, in order to ensure proper handling
// by the SplitCache. See https://crbug.com/918868.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, RequestOrigin) {
  embedded_test_server()->StartAcceptingConnections();

  // To make things tricky about |top_frame_origin|, this test navigates to a
  // page on |embedded_test_server()| which has a cross-origin iframe that
  // registers the service worker.
  net::EmbeddedTestServer cross_origin_server;
  cross_origin_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(cross_origin_server.Start());

  // There are three requests to test:
  // 1) The request for the worker itself ("request_origin_worker.js").
  // 2) importScripts("empty.js") from the service worker.
  // 3) fetch("empty.html") from the service worker.
  std::map<GURL, bool /* is_main_script */> expected_request_urls = {
      {cross_origin_server.GetURL("/service_worker/request_origin_worker.js"),
       true},
      {cross_origin_server.GetURL("/service_worker/empty.js"), false},
      {cross_origin_server.GetURL("/service_worker/empty.html"), false}};

  base::RunLoop request_origin_expectation_waiter;
  URLLoaderInterceptor request_listener(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        auto it = expected_request_urls.find(params->url_request.url);
        if (it != expected_request_urls.end()) {
          if (it->second) {
            // The main script is loaded from the browser process. In that case,
            // `originated_from_service_worker` is set to false and the
            // `trusted_params` is available.
            EXPECT_FALSE(params->url_request.originated_from_service_worker);
            EXPECT_TRUE(
                params->url_request.trusted_params.has_value() &&
                !params->url_request.trusted_params->isolation_info.IsEmpty());
          } else {
            EXPECT_TRUE(params->url_request.originated_from_service_worker);
            EXPECT_FALSE(
                params->url_request.trusted_params.has_value() &&
                !params->url_request.trusted_params->isolation_info.IsEmpty());
          }
          EXPECT_TRUE(params->url_request.request_initiator.has_value());
          EXPECT_EQ(params->url_request.request_initiator->GetURL(),
                    cross_origin_server.base_url());
          expected_request_urls.erase(it);
        }
        if (expected_request_urls.empty()) {
          request_origin_expectation_waiter.Quit();
        }
        return false;
      }));

  NavigateToURLBlockUntilNavigationsComplete(
      shell(),
      embedded_test_server()->GetURL(
          "/service_worker/one_subframe.html?subframe_url=" +
          cross_origin_server
              .GetURL("/service_worker/create_service_worker.html")
              .spec()),
      1);
  RenderFrameHost* subframe_rfh = FrameMatchingPredicate(
      shell()->web_contents()->GetPrimaryPage(),
      base::BindRepeating(&FrameMatchesName, "subframe_name"));
  DCHECK(subframe_rfh);

  EXPECT_EQ("DONE",
            EvalJs(subframe_rfh, "register('request_origin_worker.js');"));

  request_origin_expectation_waiter.Run();
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, FetchPageWithSaveData) {
  StartServerAndNavigateToSetup();
  const char kPageUrl[] = "/service_worker/handle_fetch.html";
  const char kWorkerUrl[] = "/service_worker/add_save_data_to_title.js";
  MockContentBrowserClient content_browser_client;
  content_browser_client.set_data_saver_enabled(true);
  shell()->web_contents()->OnWebPreferencesChanged();
  WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);
  blink::mojom::ServiceWorkerRegistrationOptions options(
      embedded_test_server()->GetURL(kPageUrl),
      blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kImports);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  public_context()->RegisterServiceWorker(
      embedded_test_server()->GetURL(kWorkerUrl), key, options,
      GlobalRenderFrameHostId(),
      base::BindOnce(&ExpectRegisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
  observer.Wait();

  const std::u16string title1 = u"save-data=on";
  TitleWatcher title_watcher1(shell()->web_contents(), title1);
  EXPECT_TRUE(NavigateToURL(shell(), embedded_test_server()->GetURL(kPageUrl)));
  EXPECT_EQ(title1, title_watcher1.WaitAndGetTitle());

  shell()->Close();

  base::RunLoop run_loop;
  public_context()->UnregisterServiceWorker(
      embedded_test_server()->GetURL(kPageUrl), key,
      base::BindOnce(&ExpectUnregisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk,
                     run_loop.QuitClosure()));
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       SubresourceIntegrityRobustness) {
  StartServerAndNavigateToSetup();
  const char kPageUrl[] = "/service_worker/empty.html";
  const char kWorkerUrl[] =
      "/service_worker/synthetic_integrity_response_worker.js";
  WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);
  blink::mojom::ServiceWorkerRegistrationOptions options(
      embedded_test_server()->GetURL(kPageUrl),
      blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kImports);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  public_context()->RegisterServiceWorker(
      embedded_test_server()->GetURL(kWorkerUrl), key, options,
      GlobalRenderFrameHostId(),
      base::BindOnce(&ExpectRegisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
  observer.Wait();

  EXPECT_TRUE(NavigateToURL(shell(), embedded_test_server()->GetURL(kPageUrl)));

  // When requested without integrity requirements, the synthetic response
  // loads.
  const char kLoadWithoutIntegrityScript[] = R"(
    new Promise(resolve => {
      const script = document.createElement('script');
      script.src = '/service_worker/integrity_test.js';
      script.onload = () => resolve('loaded');
      script.onerror = () => resolve('error');
      document.body.appendChild(script);
    });
  )";
  EXPECT_EQ("loaded", EvalJs(shell(), kLoadWithoutIntegrityScript));

  // When requested with integrity attributes, invalid synthetic signatures
  // must be rejected.
  const char kLoadWithIntegrityScript[] = R"(
    new Promise(resolve => {
      const script = document.createElement('script');
      script.src = '/service_worker/integrity_test.js?with_sri';
      script.integrity = 'ed25519-JrQLj5P/89iXES9+vFgrIy29clF9CC/oPPsw3c5D0bs=';
      script.onload = () => resolve('loaded');
      script.onerror = () => resolve('error');
      document.body.appendChild(script);
    });
  )";
  EXPECT_EQ("error", EvalJs(shell(), kLoadWithIntegrityScript));

  // When requested with matching integrity attributes, valid synthetic
  // signatures must be accepted, and the script must execute end-to-end.
  const char kLoadWithValidIntegrityScript[] = R"(
    new Promise(resolve => {
      const script = document.createElement('script');
      script.src = '/service_worker/integrity_test.js?with_valid_sri';
      script.integrity = 'ed25519-JrQLj5P/89iXES9+vFgrIy29clF9CC/oPPsw3c5D0bs=';
      script.onload = () => resolve('loaded');
      script.onerror = () => resolve('error');
      document.body.appendChild(script);
    });
  )";
  EXPECT_EQ("loaded", EvalJs(shell(), kLoadWithValidIntegrityScript));
  EXPECT_EQ(true, EvalJs(shell(), "window.__sri_service_worker_executed"));

  base::RunLoop run_loop;
  public_context()->UnregisterServiceWorker(
      embedded_test_server()->GetURL(kPageUrl), key,
      base::BindOnce(&ExpectUnregisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk,
                     run_loop.QuitClosure()));
  run_loop.Run();
}

// Tests that when data saver is enabled and a cross-origin fetch by a webpage
// is intercepted by a serviceworker, and the serviceworker does a fetch, the
// preflight request does not have save-data in Access-Control-Request-Headers.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, CrossOriginFetchWithSaveData) {
  StartServerAndNavigateToSetup();
  const char kPageUrl[] = "/service_worker/fetch_cross_origin.html";
  const char kWorkerUrl[] = "/service_worker/fetch_event_pass_through.js";
  net::EmbeddedTestServer cross_origin_server;
  cross_origin_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  cross_origin_server.RegisterRequestHandler(
      base::BindRepeating(&VerifySaveDataNotInAccessControlRequestHeader));
  ASSERT_TRUE(cross_origin_server.Start());

  MockContentBrowserClient content_browser_client;
  content_browser_client.set_data_saver_enabled(true);
  shell()->web_contents()->OnWebPreferencesChanged();
  WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);
  blink::mojom::ServiceWorkerRegistrationOptions options(
      embedded_test_server()->GetURL(kPageUrl),
      blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kImports);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  public_context()->RegisterServiceWorker(
      embedded_test_server()->GetURL(kWorkerUrl), key, options,
      GlobalRenderFrameHostId(),
      base::BindOnce(&ExpectRegisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
  observer.Wait();

  const std::u16string title = u"PASS";
  TitleWatcher title_watcher(shell()->web_contents(), title);
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL(base::StringPrintf(
                   "%s?%s", kPageUrl,
                   cross_origin_server.GetURL("/cross_origin_request.html")
                       .spec()
                       .c_str()))));
  EXPECT_EQ(title, title_watcher.WaitAndGetTitle());

  shell()->Close();

  base::RunLoop run_loop;
  public_context()->UnregisterServiceWorker(
      embedded_test_server()->GetURL(kPageUrl), key,
      base::BindOnce(&ExpectUnregisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk,
                     run_loop.QuitClosure()));
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       FetchPageWithSaveDataPassThroughOnFetch) {
  const char kPageUrl[] = "/service_worker/pass_through_fetch.html";
  const char kWorkerUrl[] = "/service_worker/fetch_event_pass_through.js";
  MockContentBrowserClient content_browser_client;
  content_browser_client.set_data_saver_enabled(true);
  shell()->web_contents()->OnWebPreferencesChanged();
  WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);

  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(&VerifySaveDataHeaderInRequest));
  StartServerAndNavigateToSetup();

  blink::mojom::ServiceWorkerRegistrationOptions options(
      embedded_test_server()->GetURL(kPageUrl),
      blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kImports);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  public_context()->RegisterServiceWorker(
      embedded_test_server()->GetURL(kWorkerUrl), key, options,
      GlobalRenderFrameHostId(),
      base::BindOnce(&ExpectRegisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
  observer.Wait();

  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL(kPageUrl), 1);

  shell()->Close();

  base::RunLoop run_loop;
  public_context()->UnregisterServiceWorker(
      embedded_test_server()->GetURL(kPageUrl), key,
      base::BindOnce(&ExpectUnregisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk,
                     run_loop.QuitClosure()));
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, Reload) {
  StartServerAndNavigateToSetup();
  const char kPageUrl[] = "/service_worker/reload.html";
  const char kWorkerUrl[] = "/service_worker/fetch_event_reload.js";
  WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);
  blink::mojom::ServiceWorkerRegistrationOptions options(
      embedded_test_server()->GetURL(kPageUrl),
      blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kImports);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  public_context()->RegisterServiceWorker(
      embedded_test_server()->GetURL(kWorkerUrl), key, options,
      GlobalRenderFrameHostId(),
      base::BindOnce(&ExpectRegisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
  observer.Wait();

  const std::u16string title1 = u"reload=false";
  TitleWatcher title_watcher1(shell()->web_contents(), title1);
  EXPECT_TRUE(NavigateToURL(shell(), embedded_test_server()->GetURL(kPageUrl)));
  EXPECT_EQ(title1, title_watcher1.WaitAndGetTitle());

  const std::u16string title2 = u"reload=true";
  TitleWatcher title_watcher2(shell()->web_contents(), title2);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  EXPECT_EQ(title2, title_watcher2.WaitAndGetTitle());

  shell()->Close();

  base::RunLoop run_loop;
  public_context()->UnregisterServiceWorker(
      embedded_test_server()->GetURL(kPageUrl), key,
      base::BindOnce(&ExpectUnregisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk,
                     run_loop.QuitClosure()));
  run_loop.Run();
}

// Test when the renderer requests termination because the service worker is
// idle, and the browser ignores the request because DevTools is attached. The
// renderer should continue processing events on the service worker instead of
// waiting for termination or an event from the browser. Regression test for
// https://crbug.com/878667.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, IdleTimerWithDevTools) {
  StartServerAndNavigateToSetup();

  // Register a service worker.
  WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);
  const GURL scope =
      embedded_test_server()->GetURL("/service_worker/fetch_from_page.html");
  const GURL worker_url = embedded_test_server()->GetURL(
      "/service_worker/fetch_event_respond_with_fetch.js");

  blink::mojom::ServiceWorkerRegistrationOptions options(
      scope, blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kNone);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  public_context()->RegisterServiceWorker(
      worker_url, key, options, GlobalRenderFrameHostId(),
      base::BindOnce(&ExpectRegisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
  observer.Wait();

  // Navigate to a new page and request a sub resource. This should succeed
  // normally.
  EXPECT_TRUE(NavigateToURL(
      shell(),
      embedded_test_server()->GetURL("/service_worker/fetch_from_page.html")));
  EXPECT_EQ("Echo", EvalJs(shell(), "fetch_from_page('/echo');"));

  // Simulate to attach DevTools.
  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer.version_id());
  version->SetDevToolsAttached(true);

  // Set the idle timer delay to zero for making the service worker
  // idle immediately. This may cause infinite loop of IPCs when no
  // event was queued in the renderer because a callback of
  // RequestTermination() is called and it triggers another
  // RequestTermination() immediately. However, this is unusual
  // situation happening only in testing so it's acceptable.
  // In production code, WakeUp() as the result of
  // RequestTermination() doesn't happen when the idle timer delay is
  // set to zero. Instead, activating a new worker will be triggered.
  version->endpoint()->SetIdleDelay(base::Seconds(0));

  // Trigger another sub resource request. The sub resource request will
  // directly go to the worker thread and be queued because the worker is
  // idle. However, the browser process notifies the renderer to let it continue
  // to work because DevTools is attached, and it'll result in running all
  // queued events.
  EXPECT_EQ("Echo", EvalJs(shell(), "fetch_from_page('/echo');"));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       ResponseFromHTTPSServiceWorkerIsMarkedAsSecure) {
  StartServerAndNavigateToSetup();
  const char kPageUrl[] = "/service_worker/in-scope";
  const char kWorkerUrl[] = "/service_worker/worker_script";
  const char kWorkerScript[] = R"(
      self.addEventListener('fetch', e => {
        e.respondWith(new Response('<title>Title</title>', {
          headers: {'Content-Type': 'text/html'}
        }));
      });
      // Version: %d)";

  // Register a handler which serves different script on each request. The
  // service worker returns a page titled by "Title" via Blob.
  base::Lock service_worker_served_count_lock;
  int service_worker_served_count = 0;
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        // Note this callback runs on a background thread.
        if (request.relative_url != kWorkerUrl) {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/javascript");
        base::AutoLock lock(service_worker_served_count_lock);
        response->set_content(
            base::StringPrintf(kWorkerScript, ++service_worker_served_count));
        return response;
      }));
  ASSERT_TRUE(https_server.Start());

  // 1st attempt: install a service worker and open the controlled page.
  {
    // Register a service worker which controls |kPageUrl|.
    WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);
    blink::mojom::ServiceWorkerRegistrationOptions options(
        https_server.GetURL(kPageUrl), blink::mojom::ScriptType::kClassic,
        blink::mojom::ServiceWorkerUpdateViaCache::kImports);
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
    public_context()->RegisterServiceWorker(
        https_server.GetURL(kWorkerUrl), key, options,
        GlobalRenderFrameHostId(),
        base::BindOnce(&ExpectRegisterResultAndRun,
                       blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
    observer.Wait();
    {
      base::AutoLock lock(service_worker_served_count_lock);
      EXPECT_EQ(1, service_worker_served_count);
    }

    // Wait until the page is appropriately served by the service worker.
    const std::u16string title = u"Title";
    TitleWatcher title_watcher(shell()->web_contents(), title);
    EXPECT_TRUE(NavigateToURL(shell(), https_server.GetURL(kPageUrl)));
    EXPECT_EQ(title, title_watcher.WaitAndGetTitle());

    // The page should be marked as secure.
    CheckPageIsMarkedSecure(shell(), https_server.GetCertificate());
  }

  // Navigate away from the page so that the worker has no controllee.
  EXPECT_TRUE(NavigateToURL(shell(), GURL("about:blank")));

  // 2nd attempt: update the service worker and open the controlled page again.
  {
    // Update the service worker.
    WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);
    GURL url = https_server.GetURL(kPageUrl);
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(url));
    wrapper()->UpdateRegistration(url, key);
    observer.Wait();

    // Wait until the page is appropriately served by the service worker.
    const std::u16string title = u"Title";
    TitleWatcher title_watcher(shell()->web_contents(), title);
    EXPECT_TRUE(NavigateToURL(shell(), url));
    EXPECT_EQ(title, title_watcher.WaitAndGetTitle());

    // The page should be marked as secure.
    CheckPageIsMarkedSecure(shell(), https_server.GetCertificate());
  }

  shell()->Close();

  base::RunLoop run_loop;
  GURL url = https_server.GetURL(kPageUrl);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url));
  public_context()->UnregisterServiceWorker(
      url, key,
      base::BindOnce(&ExpectUnregisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk,
                     run_loop.QuitClosure()));
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       CorsResponseHeaderFilteringOnNavigation) {
  StartServerAndNavigateToSetup();
  const char kPageUrl[] = "/service_worker/in-scope";
  const char kExposedPageUrl[] = "/service_worker/in-scope?exposed";
  const char kWorkerUrl[] = "/service_worker/worker_script";

  net::EmbeddedTestServer cross_origin_server;
  cross_origin_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  cross_origin_server.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/api" &&
            request.relative_url != "/api-exposed") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        response->AddCustomHeader("Access-Control-Allow-Origin", "*");
        response->AddCustomHeader("Server-Timing", "metric;desc=description");
        response->AddCustomHeader("Content-Security-Policy-Report-Only",
                                  "img-src 'none'");
        if (request.relative_url == "/api-exposed") {
          response->AddCustomHeader("Access-Control-Expose-Headers",
                                    "Content-Security-Policy-Report-Only");
          response->set_content(
              "<body><title>Controlled Exposed</title></body>");
        } else {
          response->set_content("<body><title>Controlled</title></body>");
        }
        return response;
      }));
  ASSERT_TRUE(cross_origin_server.Start());

  const std::string cross_origin_url =
      cross_origin_server.GetURL("/api").spec();
  const std::string cross_origin_exposed_url =
      cross_origin_server.GetURL("/api-exposed").spec();

  net::EmbeddedTestServer server;
  server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  server.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != kWorkerUrl) {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/javascript");
        response->set_content(base::StringPrintf(
            "self.addEventListener('fetch', e => {\n"
            "  if (e.request.mode === 'navigate') {\n"
            "    const target = e.request.url.endsWith('?exposed') ? '%s' : "
            "'%s';\n"
            "    e.respondWith(fetch(target, {mode: 'cors'}));\n"
            "  }\n"
            "});",
            cross_origin_exposed_url.c_str(), cross_origin_url.c_str()));
        return response;
      }));
  ASSERT_TRUE(server.Start());

  WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);
  blink::mojom::ServiceWorkerRegistrationOptions options(
      server.GetURL(kPageUrl), blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kImports);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  public_context()->RegisterServiceWorker(
      server.GetURL(kWorkerUrl), key, options, GlobalRenderFrameHostId(),
      base::BindOnce(&ExpectRegisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
  observer.Wait();

  {
    const std::u16string title = u"Controlled";
    TitleWatcher title_watcher(shell()->web_contents(), title);
    ASSERT_TRUE(NavigateToURL(shell(), server.GetURL(kPageUrl)));
    EXPECT_EQ(title, title_watcher.WaitAndGetTitle());

    EXPECT_EQ(0, EvalJs(shell(),
                        "performance.getEntriesByType('navigation')[0]"
                        ".serverTiming.length;"));

    // Unexposed Content-Security-Policy-Report-Only header must not be applied
    // to the navigated document.
    auto* rfh = static_cast<RenderFrameHostImpl*>(
        shell()->web_contents()->GetPrimaryMainFrame());
    ASSERT_TRUE(rfh->policy_container_host());
    EXPECT_TRUE(rfh->policy_container_host()
                    ->policies()
                    .content_security_policies.empty());
    EXPECT_EQ("error", EvalJs(shell(), R"(
      new Promise(resolve => {
        document.addEventListener('securitypolicyviolation',
                                  e => resolve('violation:' + e.originalPolicy),
                                  {once: true});
        const img = document.createElement('img');
        img.onload = () => resolve('loaded');
        img.onerror = () => resolve('error');
        img.src = '/nonexistent.png';
        document.body.appendChild(img);
      })
    )"));
  }

  {
    const std::u16string exposed_title = u"Controlled Exposed";
    TitleWatcher title_watcher(shell()->web_contents(), exposed_title);
    ASSERT_TRUE(NavigateToURL(shell(), server.GetURL(kExposedPageUrl)));
    EXPECT_EQ(exposed_title, title_watcher.WaitAndGetTitle());

    // Explicitly exposed Content-Security-Policy-Report-Only header should be
    // applied to the navigated document.
    auto* rfh = static_cast<RenderFrameHostImpl*>(
        shell()->web_contents()->GetPrimaryMainFrame());
    ASSERT_TRUE(rfh->policy_container_host());
    const auto& policies =
        rfh->policy_container_host()->policies().content_security_policies;
    ASSERT_EQ(1u, policies.size());
    EXPECT_EQ(network::mojom::ContentSecurityPolicyType::kReport,
              policies[0]->header->type);
    EXPECT_EQ("img-src 'none'", policies[0]->header->header_value);
    EXPECT_EQ("violation:img-src 'none'", EvalJs(shell(), R"(
      new Promise(resolve => {
        document.addEventListener('securitypolicyviolation',
                                  e => resolve('violation:' + e.originalPolicy),
                                  {once: true});
        const img = document.createElement('img');
        img.onload = () => setTimeout(() => resolve('loaded'), 0);
        img.onerror = () => setTimeout(() => resolve('no-violation'), 0);
        img.src = '/nonexistent.png';
        document.body.appendChild(img);
      })
    )"));
  }
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       ResponseFromHTTPServiceWorkerIsNotMarkedAsSecure) {
  StartServerAndNavigateToSetup();
  const char kPageUrl[] = "/service_worker/fetch_event_blob.html";
  const char kWorkerUrl[] = "/service_worker/fetch_event_blob.js";
  WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);
  blink::mojom::ServiceWorkerRegistrationOptions options(
      embedded_test_server()->GetURL(kPageUrl),
      blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kImports);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  public_context()->RegisterServiceWorker(
      embedded_test_server()->GetURL(kWorkerUrl), key, options,
      GlobalRenderFrameHostId(),
      base::BindOnce(&ExpectRegisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
  observer.Wait();

  const std::u16string title = u"Title";
  TitleWatcher title_watcher(shell()->web_contents(), title);
  EXPECT_TRUE(NavigateToURL(shell(), embedded_test_server()->GetURL(kPageUrl)));
  EXPECT_EQ(title, title_watcher.WaitAndGetTitle());
  NavigationEntry* entry =
      shell()->web_contents()->GetController().GetVisibleEntry();
  EXPECT_TRUE(entry->GetSSL().initialized);
  EXPECT_FALSE(!!(entry->GetSSL().content_status &
                  SSLStatus::DISPLAYED_INSECURE_CONTENT));
  EXPECT_FALSE(entry->GetSSL().certificate);

  shell()->Close();

  base::RunLoop run_loop;
  public_context()->UnregisterServiceWorker(
      embedded_test_server()->GetURL(kPageUrl), key,
      base::BindOnce(&ExpectUnregisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk,
                     run_loop.QuitClosure()));
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, ImportsBustMemcache) {
  StartServerAndNavigateToSetup();
  const char kScopeUrl[] = "/service_worker/imports_bust_memcache_scope/";
  const char kPageUrl[] = "/service_worker/imports_bust_memcache.html";
  const std::u16string kOKTitle(u"OK");
  const std::u16string kFailTitle(u"FAIL");

  TitleWatcher title_watcher(shell()->web_contents(), kOKTitle);
  title_watcher.AlsoWaitForTitle(kFailTitle);
  EXPECT_TRUE(NavigateToURL(shell(), embedded_test_server()->GetURL(kPageUrl)));
  std::u16string title = title_watcher.WaitAndGetTitle();
  EXPECT_EQ(kOKTitle, title);

  // Verify the number of resources in the implicit script cache is correct.
  const int kExpectedNumResources = 2;
  int num_resources = 0;
  CountScriptResources(wrapper(), embedded_test_server()->GetURL(kScopeUrl),
                       &num_resources);
  EXPECT_EQ(kExpectedNumResources, num_resources);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, GetRunningServiceWorkerInfos) {
  StartServerAndNavigateToSetup();
  WorkerRunningStatusObserver observer(public_context());
  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE", EvalJs(shell(), "register('fetch_event.js');"));
  observer.WaitUntilRunning();

  const base::flat_map<int64_t, ServiceWorkerRunningInfo>& infos =
      public_context()->GetRunningServiceWorkerInfos();
  ASSERT_EQ(1u, infos.size());

  const ServiceWorkerRunningInfo& running_info = infos.begin()->second;
  EXPECT_EQ(embedded_test_server()->GetURL("/service_worker/fetch_event.js"),
            running_info.script_url);
  // `infos` is not populated synchronously so the worker may have started
  // before `kActivated`, but it will at least be `kActivating` at this point.
  EXPECT_TRUE(content::ServiceWorkerRunningInfo::ServiceWorkerVersionStatus::
                      kActivating == running_info.version_status ||
              content::ServiceWorkerRunningInfo::ServiceWorkerVersionStatus::
                      kActivated == running_info.version_status);
  EXPECT_EQ(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID(),
      running_info.render_process_id);
}

// A document or dedicated worker hosted by a privileged WebContents that
// disallows service worker control is permanently ineligible to be controlled:
// even a service worker that skipWaiting()s and calls clients.claim() cannot
// claim it, while an ordinary tab and its dedicated worker at the same origin
// are claimed.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       PrivilegedWebContentsCannotBeClaimed) {
  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (base::StartsWith(request.relative_url,
                             "/service_worker/ready_worker.js")) {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_content_type("application/javascript");
          response->set_content("self.postMessage('ready');");
          return response;
        }
        return nullptr;
      }));
  StartServerAndNavigateToSetup();
  const GURL in_scope =
      embedded_test_server()->GetURL("/service_worker/empty.html");
  const GURL ordinary_worker_url = embedded_test_server()->GetURL(
      "/service_worker/ready_worker.js?ordinary");
  const GURL privileged_worker_url = embedded_test_server()->GetURL(
      "/service_worker/ready_worker.js?privileged");

  // Load an ordinary tab and a privileged WebContents at the same in-scope URL,
  // both uncontrolled (no service worker yet).
  EXPECT_TRUE(NavigateToURL(shell(), in_scope));
  RenderFrameHostImpl* ordinary_main = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());

  WebContents::CreateParams params(
      shell()->web_contents()->GetBrowserContext());
  WebContents::PrivilegedParams marker;
  marker.feature_id = 42;
  marker.disallow_service_worker_control = true;
  params.privileged_params = marker;
  std::unique_ptr<WebContents> privileged(WebContents::Create(params));
  EXPECT_TRUE(NavigateToURL(privileged.get(), in_scope));
  RenderFrameHostImpl* privileged_main =
      static_cast<RenderFrameHostImpl*>(privileged->GetPrimaryMainFrame());
  ASSERT_TRUE(privileged_main->GetLastCommittedServiceWorkerClient());
  EXPECT_FALSE(privileged_main->GetLastCommittedServiceWorkerClient()
                   ->IsEligibleForServiceWorkerController());

  // Start a non-blob dedicated worker in both the ordinary tab and the
  // privileged WebContents and wait for both to be execution ready before any
  // service worker is registered.
  static constexpr char kStartReadyWorker[] = R"(
    new Promise((resolve) => {
      window.testWorker = new Worker($1);
      window.testWorker.onmessage = (e) => resolve(e.data);
    })
  )";
  EXPECT_EQ("ready",
            EvalJs(ordinary_main,
                   JsReplace(kStartReadyWorker, "ready_worker.js?ordinary")));
  EXPECT_EQ("ready",
            EvalJs(privileged_main,
                   JsReplace(kStartReadyWorker, "ready_worker.js?privileged")));

  // Register a service worker that immediately activates and claims all
  // clients, from the ordinary tab, and wait for the ordinary tab to be
  // claimed.
  EXPECT_EQ("claimed", EvalJs(ordinary_main, R"(
    (async () => {
      await navigator.serviceWorker.register(
          'skip_waiting_and_clients_claim_worker.js');
      if (navigator.serviceWorker.controller) return 'claimed';
      await new Promise(resolve =>
          navigator.serviceWorker.addEventListener(
              'controllerchange', resolve, {once: true}));
      return 'claimed';
    })()
  )"));

  // The ordinary tab is now controlled; the privileged WebContents was skipped
  // by clients.claim() and remains uncontrolled.
  ASSERT_TRUE(ordinary_main->GetLastCommittedServiceWorkerClient());
  EXPECT_TRUE(
      ordinary_main->GetLastCommittedServiceWorkerClient()->controller());
  ASSERT_TRUE(privileged_main->GetLastCommittedServiceWorkerClient());
  EXPECT_FALSE(
      privileged_main->GetLastCommittedServiceWorkerClient()->controller());

  // Verify the dedicated worker clients: the ordinary dedicated worker is
  // eligible and claimed, while the privileged dedicated worker is ineligible
  // and remains uncontrolled.
  ServiceWorkerClient* ordinary_worker_client = nullptr;
  ServiceWorkerClient* privileged_worker_client = nullptr;
  for (auto it = wrapper()
                     ->context()
                     ->service_worker_client_owner()
                     .GetServiceWorkerClients(
                         ordinary_main->GetStorageKey(),
                         /*include_reserved_clients=*/false,
                         /*include_back_forward_cached_clients=*/false);
       !it.IsAtEnd(); ++it) {
    if (it->GetClientType() !=
        blink::mojom::ServiceWorkerClientType::kDedicatedWorker) {
      continue;
    }
    if (it->creation_url() == ordinary_worker_url) {
      ordinary_worker_client = &*it;
    } else if (it->creation_url() == privileged_worker_url) {
      privileged_worker_client = &*it;
    }
  }
  ASSERT_TRUE(ordinary_worker_client);
  EXPECT_TRUE(ordinary_worker_client->IsEligibleForServiceWorkerController());
  EXPECT_TRUE(ordinary_worker_client->controller());
  ASSERT_TRUE(privileged_worker_client);
  EXPECT_FALSE(
      privileged_worker_client->IsEligibleForServiceWorkerController());
  EXPECT_FALSE(privileged_worker_client->controller());
}

// Window and worker clients hosted by a privileged WebContents that disallows
// service worker control are invisible to a same-origin service worker's
// clients.matchAll({includeUncontrolled: true}); ordinary same-origin window
// and worker clients remain visible.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       PrivilegedWebContentsHiddenFromMatchAll) {
  StartServerAndNavigateToSetup();
  const GURL ordinary_url =
      embedded_test_server()->GetURL("/service_worker/empty.html");
  const GURL privileged_url =
      embedded_test_server()->GetURL("/service_worker/empty.html?privileged");
  const GURL ordinary_worker_url =
      embedded_test_server()->GetURL("/workers/post_ready.js?ordinary_worker");
  const GURL privileged_worker_url = embedded_test_server()->GetURL(
      "/workers/post_ready.js?privileged_worker");

  // An ordinary tab registers a worker that reports clients, and waits for it
  // to become active.
  EXPECT_TRUE(NavigateToURL(shell(), ordinary_url));
  EXPECT_EQ("ok", EvalJs(shell(), R"(
    (async () => {
      await navigator.serviceWorker.register('matchall_windows_worker.js');
      await navigator.serviceWorker.ready;
      return 'ok';
    })()
  )"));

  // A privileged WebContents at a distinct same-origin, in-scope URL.
  WebContents::CreateParams params(
      shell()->web_contents()->GetBrowserContext());
  WebContents::PrivilegedParams marker;
  marker.feature_id = 42;
  marker.disallow_service_worker_control = true;
  params.privileged_params = marker;
  std::unique_ptr<WebContents> privileged(WebContents::Create(params));
  ASSERT_TRUE(NavigateToURL(privileged.get(), privileged_url));

  // Start a non-blob dedicated worker in both the ordinary tab and the
  // privileged WebContents and wait until both workers are execution ready.
  static constexpr char kStartReadyWorker[] = R"(
    new Promise((resolve) => {
      window.testWorker = new Worker($1);
      window.testWorker.onmessage = (e) => resolve(e.data);
    })
  )";
  EXPECT_EQ(
      "ready",
      EvalJs(shell(), JsReplace(kStartReadyWorker,
                                "/workers/post_ready.js?ordinary_worker")));
  EXPECT_EQ("ready",
            EvalJs(privileged.get(),
                   JsReplace(kStartReadyWorker,
                             "/workers/post_ready.js?privileged_worker")));

  static constexpr char kQueryClients[] = R"(
    (async () => {
      const reg = await navigator.serviceWorker.ready;
      const list = await new Promise((resolve) => {
        navigator.serviceWorker.addEventListener(
            'message', (e) => resolve(e.data), {once: true});
        reg.active.postMessage($1);
      });
      return list.join(',');
    })()
  )";

  // Ask the worker to enumerate window clients and report their URLs. The
  // ordinary client is present; the privileged client is not.
  const std::string window_urls =
      EvalJs(shell(), JsReplace(kQueryClients, "list")).ExtractString();
  EXPECT_THAT(window_urls, ::testing::HasSubstr(ordinary_url.spec()));
  EXPECT_THAT(window_urls, ::testing::Not(::testing::HasSubstr("?privileged")));

  // Ask the worker to enumerate worker clients and all clients. The ordinary
  // dedicated worker is present; the privileged dedicated worker is not.
  const std::string worker_urls =
      EvalJs(shell(), JsReplace(kQueryClients, "worker")).ExtractString();
  EXPECT_THAT(worker_urls, ::testing::HasSubstr(ordinary_worker_url.spec()));
  EXPECT_THAT(worker_urls,
              ::testing::Not(::testing::HasSubstr("?privileged_worker")));

  const std::string all_urls =
      EvalJs(shell(), JsReplace(kQueryClients, "all")).ExtractString();
  EXPECT_THAT(all_urls, ::testing::HasSubstr(ordinary_url.spec()));
  EXPECT_THAT(all_urls, ::testing::HasSubstr(ordinary_worker_url.spec()));
  EXPECT_THAT(all_urls, ::testing::Not(::testing::HasSubstr("?privileged")));
}

// A WebContents created with PrivilegedParams
// (`disallow_service_worker_control`) must not be able to register a service
// worker or reach a registration; an ordinary WebContents at the same URL still
// can. register() and the other container-host methods all funnel through
// AllowServiceWorker, which denies them for such a WebContents.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       PrivilegedWebContentsCannotRegisterServiceWorker) {
  StartServerAndNavigateToSetup();
  const GURL page_url = embedded_test_server()->GetURL(
      "/service_worker/create_service_worker.html");

  // A privileged WebContents that disallows service worker control has its
  // register() rejected with a permission-denied error.
  WebContents::CreateParams privileged_params(
      shell()->web_contents()->GetBrowserContext());
  WebContents::PrivilegedParams marker;
  marker.feature_id = 42;
  marker.disallow_service_worker_control = true;
  privileged_params.privileged_params = marker;
  std::unique_ptr<WebContents> privileged(
      WebContents::Create(privileged_params));
  ASSERT_TRUE(NavigateToURL(privileged.get(), page_url));
  EXPECT_THAT(
      EvalJs(privileged.get(), "register('fetch_event.js');").ExtractString(),
      ::testing::HasSubstr("denied permission to use Service Worker"));

  // Control: an ordinary WebContents at the same URL registers successfully.
  ASSERT_TRUE(NavigateToURL(shell(), page_url));
  EXPECT_EQ("DONE", EvalJs(shell(), "register('fetch_event.js');"));

  // TODO(crbug.com/539909218): This CL only blocks registration from a
  // privileged WebContents. Add coverage that a service worker already
  // registered for the origin (e.g. by the ordinary tab above) cannot control
  // a same-origin privileged WebContents, once that control restriction lands.
}

// A privileged WebContents that disallows service worker control skips the
// service worker for its navigations: a document it commits is uncontrolled
// even when an active registration exists for the origin, while an ordinary
// tab at the same URL is controlled.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       PrivilegedWebContentsSkipsServiceWorker) {
  StartServerAndNavigateToSetup();

  // Register a service worker that controls /service_worker/.
  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE",
            EvalJs(shell(), "register('fetch_event_pass_through.js');"));

  const GURL in_scope =
      embedded_test_server()->GetURL("/service_worker/empty.html");

  // An ordinary tab in the scope is controlled (positive control).
  EXPECT_TRUE(NavigateToURL(shell(), in_scope));
  RenderFrameHostImpl* ordinary_main = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(ordinary_main->GetLastCommittedServiceWorkerClient());
  EXPECT_TRUE(
      ordinary_main->GetLastCommittedServiceWorkerClient()->controller());

  // A privileged WebContents that disallows service worker control is not
  // controlled at the same URL.
  WebContents::CreateParams params(
      shell()->web_contents()->GetBrowserContext());
  WebContents::PrivilegedParams marker;
  marker.feature_id = 42;
  marker.disallow_service_worker_control = true;
  params.privileged_params = marker;
  std::unique_ptr<WebContents> privileged(WebContents::Create(params));
  EXPECT_TRUE(NavigateToURL(privileged.get(), in_scope));
  RenderFrameHostImpl* privileged_main =
      static_cast<RenderFrameHostImpl*>(privileged->GetPrimaryMainFrame());
  auto privileged_client =
      privileged_main->GetLastCommittedServiceWorkerClient();
  EXPECT_TRUE(!privileged_client || !privileged_client->controller());
}

// A non-blob dedicated worker (including nested dedicated workers and workers
// created from an about:blank subframe) in a privileged WebContents that
// disallows service worker control skips the service worker for its main script
// and subresource fetches and remains uncontrolled, while a dedicated worker at
// the same URL in an ordinary tab is intercepted and controlled.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       PrivilegedWebContentsDedicatedWorkerSkipsServiceWorker) {
  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url == "/service_worker/worker_intercept_sw.js") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_content_type("application/javascript");
          response->set_content(R"(
            self.addEventListener('fetch', (event) => {
              if (event.request.url.endsWith('/worker_target.js')) {
                event.respondWith(new Response(
                    "self.postMessage('from_service_worker');",
                    {headers: {'Content-Type': 'application/javascript'}}));
              } else if (
                  event.request.url.endsWith('/worker_subresource.txt')) {
                event.respondWith(new Response('subresource_from_sw'));
              }
            });
          )");
          return response;
        }
        if (request.relative_url == "/service_worker/worker_target.js") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_content_type("application/javascript");
          response->set_content(R"(
            fetch('/service_worker/worker_subresource.txt')
              .then(r => r.text())
              .then(t => self.postMessage('from_network:' + t));
          )");
          return response;
        }
        if (request.relative_url == "/service_worker/nested_worker_target.js") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_content_type("application/javascript");
          response->set_content(R"(
            const w = new Worker('/service_worker/worker_target.js');
            w.onmessage = (e) => self.postMessage('nested:' + e.data);
          )");
          return response;
        }
        if (request.relative_url == "/service_worker/worker_subresource.txt") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_content_type("text/plain");
          response->set_content("subresource_from_network");
          return response;
        }
        return nullptr;
      }));
  StartServerAndNavigateToSetup();

  // Register a service worker that intercepts worker_target.js and
  // worker_subresource.txt under /service_worker/.
  ASSERT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE", EvalJs(shell(), "register('worker_intercept_sw.js');"));

  const GURL in_scope =
      embedded_test_server()->GetURL("/service_worker/empty.html");
  ASSERT_TRUE(NavigateToURL(shell(), in_scope));

  static constexpr char kRunWorker[] = R"(
    new Promise((resolve, reject) => {
      const w = new Worker($1);
      w.onmessage = (e) => resolve(e.data);
      w.onerror = (e) => reject('worker error');
    })
  )";

  // Control: in an ordinary tab, the dedicated worker's main script request is
  // intercepted by the service worker.
  EXPECT_EQ("from_service_worker",
            EvalJs(shell(),
                   JsReplace(kRunWorker, "/service_worker/worker_target.js")));

  // In a privileged WebContents that disallows service worker control,
  // top-level dedicated workers, nested dedicated workers, and dedicated
  // workers created from an about:blank subframe all bypass the service worker
  // for both main script and subresource fetches.
  WebContents::CreateParams params(
      shell()->web_contents()->GetBrowserContext());
  params.privileged_params = WebContents::PrivilegedParams{
      .feature_id = 42,
      .disallow_service_worker_control = true,
  };
  std::unique_ptr<WebContents> privileged(WebContents::Create(params));
  ASSERT_TRUE(NavigateToURL(privileged.get(), in_scope));

  EXPECT_EQ("from_network:subresource_from_network",
            EvalJs(privileged.get(),
                   JsReplace(kRunWorker, "/service_worker/worker_target.js")));
  EXPECT_EQ(
      "nested:from_network:subresource_from_network",
      EvalJs(privileged.get(),
             JsReplace(kRunWorker, "/service_worker/nested_worker_target.js")));
  EXPECT_EQ("from_network:subresource_from_network",
            EvalJs(privileged.get(), R"(
    new Promise((resolve, reject) => {
      const iframe = document.createElement('iframe');
      document.body.appendChild(iframe);
      const w = new iframe.contentWindow.Worker(
          '/service_worker/worker_target.js');
      w.onmessage = (e) => resolve(e.data);
      w.onerror = (e) => reject('worker error');
    })
  )"));
}

// A document that commits with an opaque origin because its response carries a
// `Content-Security-Policy: sandbox` header (without `allow-same-origin`) must
// not be given a service worker container in the browser process, even if its
// URL is in the scope of an active registration. The sandbox flags from the
// response are only known once the final policies have been computed, so this
// must be enforced at commit time in addition to the pre-request check based
// on frame-owner sandbox flags.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       NoContainerHostForCSPSandboxedDocument) {
  StartServerAndNavigateToSetup();

  // Register a service worker that controls /service_worker/.
  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE",
            EvalJs(shell(), "register('fetch_event_pass_through.js');"));

  // Navigate the main frame to a controlled page so it can host a subframe.
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/service_worker/empty.html")));
  RenderFrameHostImpl* main_frame = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(main_frame->GetLastCommittedServiceWorkerClient());
  EXPECT_TRUE(main_frame->GetLastCommittedServiceWorkerClient()->controller());

  // Create a same-site iframe with no `sandbox` attribute on the <iframe>
  // element. The response carries `Content-Security-Policy: sandbox`, so the
  // subframe document commits with an opaque origin. While the navigation
  // request itself may still be matched against the registration (the response
  // headers are not yet known), the resulting reserved client must be dropped
  // without creating a container host once the final sandbox flags are known.
  GURL subframe_url =
      embedded_test_server()->GetURL("/service_worker/csp_sandboxed.html");
  blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(subframe_url));

  auto verify_client_destroyed = [&](TestNavigationManager& nav_manager) {
    ASSERT_TRUE(nav_manager.WaitForResponse());

    ServiceWorkerClient* reserved_client = nullptr;
    for (auto it = wrapper()
                       ->context()
                       ->service_worker_client_owner()
                       .GetServiceWorkerClients(
                           key, /*include_reserved_clients=*/true,
                           /*include_back_forward_cached_clients=*/false);
         !it.IsAtEnd(); ++it) {
      if (it->url() == subframe_url) {
        reserved_client = &(*it);
        break;
      }
    }
    ASSERT_TRUE(reserved_client);
    EXPECT_FALSE(reserved_client->is_response_committed());

    bool client_destroyed = false;
    bool was_response_committed = false;
    reserved_client->SetDestructionCallbackForTesting(
        base::BindLambdaForTesting([&]() {
          client_destroyed = true;
          was_response_committed = reserved_client->is_response_committed();
        }));

    nav_manager.ResumeNavigation();
    EXPECT_TRUE(nav_manager.WaitForNavigationFinished());
    EXPECT_TRUE(client_destroyed);
    EXPECT_FALSE(was_response_committed);
  };

  {
    TestNavigationManager nav_manager(shell()->web_contents(), subframe_url);
    EXPECT_TRUE(
        ExecJs(main_frame, JsReplace("let f = document.createElement('iframe');"
                                     "f.src = $1;"
                                     "document.body.appendChild(f);",
                                     subframe_url)));
    verify_client_destroyed(nav_manager);
  }

  ASSERT_EQ(1u, main_frame->child_count());
  RenderFrameHostImpl* child_frame =
      main_frame->child_at(0)->current_frame_host();
  EXPECT_EQ(subframe_url, child_frame->GetLastCommittedURL());
  EXPECT_TRUE(child_frame->GetLastCommittedOrigin().opaque());
  EXPECT_FALSE(child_frame->GetLastCommittedServiceWorkerClient());

  // The same applies when the main frame itself is CSP-sandboxed.
  {
    TestNavigationManager nav_manager(shell()->web_contents(), subframe_url);
    shell()->LoadURL(subframe_url);
    verify_client_destroyed(nav_manager);
  }
  main_frame = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  EXPECT_TRUE(main_frame->GetLastCommittedOrigin().opaque());
  EXPECT_FALSE(main_frame->GetLastCommittedServiceWorkerClient());
}

// A document committed as PDF content (`NavigationRequest::IsPdf()`, which
// runs in a restricted PDF renderer process with `SiteInfo::is_pdf()`) must
// not be given a service worker container host or controller in the browser
// process, even when its URL is in the scope of an active service worker
// registration.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       NoContainerHostForPdfDocument) {
  StartServerAndNavigateToSetup();

  // Register a service worker that controls /service_worker/.
  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE",
            EvalJs(shell(), "register('fetch_event_pass_through.js');"));

  const GURL in_scope =
      embedded_test_server()->GetURL("/service_worker/empty.html");

  // Positive control: an ordinary navigation to `in_scope` receives a service
  // worker client and controller.
  EXPECT_TRUE(NavigateToURL(shell(), in_scope));
  RenderFrameHostImpl* ordinary_frame = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  EXPECT_FALSE(ordinary_frame->GetSiteInstance()->GetSiteInfo().is_pdf());
  ASSERT_TRUE(ordinary_frame->GetLastCommittedServiceWorkerClient());
  EXPECT_TRUE(
      ordinary_frame->GetLastCommittedServiceWorkerClient()->controller());

  // Navigate to the same in-scope URL as PDF content (`params.is_pdf = true`).
  // The frame commits in a PDF process without creating a `ServiceWorkerClient`
  // or sending a `ServiceWorkerContainerHost` / `ControllerServiceWorkerInfo`
  // to the PDF renderer.
  Shell* pdf_shell = CreateBrowser();
  ASSERT_TRUE(NavigateToURLWithPdf(pdf_shell->web_contents(), in_scope));
  RenderFrameHostImpl* pdf_frame = static_cast<RenderFrameHostImpl*>(
      pdf_shell->web_contents()->GetPrimaryMainFrame());
  EXPECT_TRUE(pdf_frame->GetSiteInstance()->GetSiteInfo().is_pdf());
  EXPECT_TRUE(pdf_frame->GetProcess()->IsPdf());
  EXPECT_FALSE(pdf_frame->GetLastCommittedServiceWorkerClient());
  if (base::FeatureList::IsEnabled(features::kPdfOpaqueOrigin)) {
    // With `features::kPdfOpaqueOrigin`, the PDF document has an opaque origin,
    // so it can't access `navigator.serviceWorker` at all.
    EXPECT_EQ("SecurityError", EvalJs(pdf_frame, R"(
      (() => {
        try {
          navigator.serviceWorker;
          return 'no error';
        } catch (e) {
          return e.name;
        }
      })()
    )"));
  } else {
    EXPECT_EQ(true,
              EvalJs(pdf_frame, "navigator.serviceWorker.controller === null"));
    EXPECT_EQ("InvalidStateError", EvalJs(pdf_frame, R"(
      navigator.serviceWorker.register('fetch_event_pass_through.js')
          .then(() => 'resolved', e => e.name)
    )"));
  }
}

// Forces `kOriginKeyedProcessesByDefault` off for tests that require a
// same-site, cross-origin navigation in an initial empty iframe to reuse the
// existing RenderFrameHost rather than swapping to an origin-keyed
// SiteInstance.
class ServiceWorkerNoOriginKeyedProcessesByDefaultBrowserTest
    : public ServiceWorkerBrowserTest {
 public:
  ServiceWorkerNoOriginKeyedProcessesByDefaultBrowserTest() {
    feature_list_.InitAndDisableFeature(
        features::kOriginKeyedProcessesByDefault);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that a blob dedicated worker created in an iframe while a
// cross-origin (same-site) navigation is in `CommitNavigation` (and then
// aborted before the renderer commits) does not inherit the pending target
// document's ServiceWorkerClient controller and cannot bypass CORS to fetch
// resources from the target origin.
IN_PROC_BROWSER_TEST_F(
    ServiceWorkerNoOriginKeyedProcessesByDefaultBrowserTest,
    BlobWorkerCreatedDuringUncommittedNavigationDoesNotInheritController) {
  StartServerAndNavigateToSetup();

  // Register a service worker on `embedded_test_server()` that synthesizes a
  // response for every fetch event. If a cross-origin worker inherited this
  // controller, `fetch(cross_origin_fetch_url)` would be intercepted by the
  // service worker and succeed with `<title>Title</title>` despite lacking
  // CORS headers on the server.
  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE", EvalJs(shell(), "register('fetch_event_blob.js');"));

  const GURL in_scope_url =
      embedded_test_server()->GetURL("/service_worker/empty.html");
  const GURL cross_origin_fetch_url =
      embedded_test_server()->GetURL("/service_worker/empty.html?from_worker");

  // Start a second server on a different port (same-site, cross-origin on
  // 127.0.0.1) so that a fresh iframe's first navigation reuses its initial
  // RenderFrameHostImpl.
  net::EmbeddedTestServer other_origin_server;
  net::test_server::ControllableHttpResponse sync_pause_response(
      &other_origin_server, "/sync_pause");
  other_origin_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(other_origin_server.Start());
  const GURL other_url = other_origin_server.GetURL("/title1.html");
  const url::Origin other_origin = url::Origin::Create(other_url);

  ASSERT_TRUE(NavigateToURL(shell(), other_url));
  RenderFrameHostImpl* main_frame = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(ExecJs(main_frame,
                     "const f = document.createElement('iframe');"
                     "document.body.appendChild(f);"));
  ASSERT_EQ(1u, main_frame->child_count());
  RenderFrameHostImpl* child_frame =
      main_frame->child_at(0)->current_frame_host();
  ASSERT_FALSE(child_frame->has_committed_any_navigation());
  EXPECT_EQ(other_origin, child_frame->GetLastCommittedOrigin());

  // Observe when `NavigationRequest::CommitNavigation()` runs for
  // `in_scope_url` and wait until `CommitNavigation()` finishes on the UI
  // thread (so `AddServiceWorkerClient()` and `SendCommitNavigation()` have
  // both completed).
  base::RunLoop commit_navigation_sent_loop;
  class CommitNavigationSentObserver : public WebContentsObserver {
   public:
    CommitNavigationSentObserver(WebContents* web_contents,
                                 const GURL& target_url,
                                 base::OnceClosure quit_closure)
        : WebContentsObserver(web_contents),
          target_url_(target_url),
          quit_closure_(std::move(quit_closure)) {}

    void ReadyToCommitNavigation(NavigationHandle* handle) override {
      if (handle->GetURL() == target_url_ && quit_closure_) {
        // Post a task so `NavigationRequest::CommitNavigation()` finishes
        // calling `AddServiceWorkerClient()` and `SendCommitNavigation()`
        // before `quit_closure_` runs.
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, std::move(quit_closure_));
      }
    }

   private:
    const GURL target_url_;
    base::OnceClosure quit_closure_;
  } observer(shell()->web_contents(), in_scope_url,
             commit_navigation_sent_loop.QuitClosure());

  DOMMessageQueue message_queue(shell()->web_contents());
  ExecuteScriptAsync(main_frame,
                     JsReplace(R"(
        const f = document.querySelector('iframe');
        f.src = $1;
        // Block the renderer main thread synchronously so the queued
        // CommitNavigation IPC cannot be processed until the worker is created
        // and the navigation is aborted.
        const xhr = new XMLHttpRequest();
        xhr.open('GET', '/sync_pause', false);
        xhr.send();

        const code = `
          fetch($2).then(r => r.text()).then(
              t => postMessage('ok: ' + t),
              e => postMessage('error: ' + e));
        `;
        const blob = new Blob([code], {type: 'text/javascript'});
        const w = new f.contentWindow.Worker(URL.createObjectURL(blob));
        f.contentWindow.stop();
        w.onmessage = e => window.domAutomationController.send(e.data);
      )",
                               in_scope_url, cross_origin_fetch_url));

  sync_pause_response.WaitForRequest();
  commit_navigation_sent_loop.Run();

  // At this point `NavigationRequest::CommitNavigation()` has already added the
  // pending `ServiceWorkerClient` to `child_frame`, while the renderer is still
  // blocked before processing `CommitNavigation`.
  EXPECT_EQ(other_origin, child_frame->GetLastCommittedOrigin());
  EXPECT_EQ(1u, child_frame->service_worker_clients_for_testing().size());
  EXPECT_FALSE(child_frame->GetLastCommittedServiceWorkerClient());

  // Unblock the synchronous XHR so the renderer creates the blob worker, aborts
  // the navigation, and attempts the cross-origin fetch from the worker.
  sync_pause_response.Send(net::HTTP_OK, "text/plain", "ok");
  sync_pause_response.Done();

  std::string fetch_result;
  ASSERT_TRUE(message_queue.WaitForMessage(&fetch_result));
  EXPECT_EQ("\"error: TypeError: Failed to fetch\"", fetch_result);
  EXPECT_EQ(other_origin, child_frame->GetLastCommittedOrigin());
}

// Verifies that `RenderFrameHostImpl::GetLastCommittedServiceWorkerClient()`
// is only updated when a navigation finishes committing in the frame, rather
// than when `CommitNavigation()` sends the commit IPC.
IN_PROC_BROWSER_TEST_F(ServiceWorkerNoOriginKeyedProcessesByDefaultBrowserTest,
                       LastCommittedServiceWorkerClientUpdatedOnlyAfterCommit) {
  StartServerAndNavigateToSetup();

  // Register a service worker that controls /service_worker/.
  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE",
            EvalJs(shell(), "register('fetch_event_pass_through.js');"));

  const GURL in_scope_url =
      embedded_test_server()->GetURL("/service_worker/empty.html");
  const url::Origin in_scope_origin = url::Origin::Create(in_scope_url);

  // Start a second server on a different port (same-site, cross-origin on
  // 127.0.0.1) so that a fresh iframe's first navigation reuses its initial
  // RenderFrameHostImpl.
  net::EmbeddedTestServer other_origin_server;
  other_origin_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  ASSERT_TRUE(other_origin_server.Start());
  const GURL other_url = other_origin_server.GetURL("/title1.html");
  const url::Origin other_origin = url::Origin::Create(other_url);

  ASSERT_TRUE(NavigateToURL(shell(), other_url));
  RenderFrameHostImpl* main_frame = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(ExecJs(main_frame,
                     "const f = document.createElement('iframe');"
                     "document.body.appendChild(f);"));
  ASSERT_EQ(1u, main_frame->child_count());
  RenderFrameHostImpl* child_frame =
      main_frame->child_at(0)->current_frame_host();
  ASSERT_FALSE(child_frame->has_committed_any_navigation());
  EXPECT_EQ(other_origin, child_frame->GetLastCommittedOrigin());
  EXPECT_FALSE(child_frame->GetLastCommittedServiceWorkerClient());

  bool delayer_ran = false;
  CommitMessageDelayer commit_delayer(
      shell()->web_contents(), in_scope_url,
      base::BindLambdaForTesting([&](RenderFrameHost* rfh) {
        delayer_ran = true;
        EXPECT_EQ(child_frame, rfh);
        // `AddServiceWorkerClient()` has already been called during
        // `NavigationRequest::CommitNavigation()`, but the new document has not
        // yet committed in `child_frame`.
        EXPECT_EQ(other_origin, child_frame->GetLastCommittedOrigin());
        EXPECT_EQ(1u, child_frame->service_worker_clients_for_testing().size());
        EXPECT_FALSE(child_frame->GetLastCommittedServiceWorkerClient());
      }));

  ASSERT_TRUE(ExecJs(
      main_frame,
      JsReplace("document.querySelector('iframe').src = $1;", in_scope_url)));
  commit_delayer.Wait();
  EXPECT_TRUE(delayer_ran);
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));

  // Once the navigation has committed, `GetLastCommittedServiceWorkerClient()`
  // returns the new document's client and a blob dedicated worker inherits the
  // controller.
  ASSERT_EQ(child_frame, main_frame->child_at(0)->current_frame_host());
  EXPECT_EQ(in_scope_origin, child_frame->GetLastCommittedOrigin());
  ASSERT_TRUE(child_frame->GetLastCommittedServiceWorkerClient());
  EXPECT_TRUE(child_frame->GetLastCommittedServiceWorkerClient()->controller());

  const GURL worker_fetch_url =
      embedded_test_server()->GetURL("/service_worker/empty.html?from_worker");
  EXPECT_EQ("ok", EvalJs(child_frame, JsReplace(R"(
    new Promise((resolve, reject) => {
      const code = `
        fetch($1).then(() => postMessage('ok'), e => postMessage(String(e)));
      `;
      const blob = new Blob([code], {type: 'text/javascript'});
      const w = new Worker(URL.createObjectURL(blob));
      w.onmessage = e => resolve(e.data);
      w.onerror = e => reject(e.message);
    })
  )",
                                                worker_fetch_url)));
  EXPECT_EQ(true, EvalJs(child_frame, JsReplace(R"(
    new Promise(resolve => {
      navigator.serviceWorker.addEventListener('message', e => {
        resolve(e.data.includes($1));
      }, {once: true});
      navigator.serviceWorker.controller.postMessage('get_saw_requests');
    })
  )",
                                                worker_fetch_url.spec())));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, SubresourceTimingAllowPassed) {
  StartServerAndNavigateToSetup();

  net::EmbeddedTestServer cross_origin_server;
  cross_origin_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  cross_origin_server.RegisterRequestHandler(
      base::BindRepeating(&HandleServerTimingRequest));
  ASSERT_TRUE(cross_origin_server.Start());

  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE",
            EvalJs(shell(), "register('fetch_event_respond_with_fetch.js');"));

  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/service_worker/empty.html")));

  const std::string script = base::StringPrintf(
      "new Promise(resolve => {\n"
      "  const target = '%s';\n"
      "  const check = () => {\n"
      "    const entries = performance.getEntriesByName(target);\n"
      "    if (entries.length > 0) {\n"
      "      resolve(entries[0].serverTiming.length === 0 && "
      "entries[0].encodedBodySize === 0 && "
      "entries[0].decodedBodySize === 0);\n"
      "    }\n"
      "  };\n"
      "  new PerformanceObserver(() => check()).observe({type: 'resource', "
      "buffered: true});\n"
      "  fetch(target, {mode: 'no-cors'}).then(() => check());\n"
      "});",
      cross_origin_server.GetURL("/server_timing_test").spec().c_str());

  EXPECT_EQ(true, EvalJs(shell(), script));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       MainResourceTimingAllowPassed) {
  StartServerAndNavigateToSetup();

  net::EmbeddedTestServer cross_origin_server;
  cross_origin_server.ServeFilesFromSourceDirectory(GetTestDataFilePath());
  cross_origin_server.RegisterRequestHandler(
      base::BindRepeating(&HandleServerTimingRequest));
  ASSERT_TRUE(cross_origin_server.Start());

  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE",
            EvalJs(shell(), "register('fetch_event_respond_with_fetch.js');"));

  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/service_worker/empty.html")));

  // 1. Same-origin iframe request forwarded by the Service Worker to a
  // cross-origin response without TAO: timing allow check must fail,
  // serverTiming must be empty.
  const std::string iframe_target_no_tao =
      embedded_test_server()
          ->GetURL("/service_worker/empty.html?url=" +
                   cross_origin_server.GetURL("/server_timing_test").spec())
          .spec();
  const std::string script_no_tao = base::StringPrintf(
      "new Promise(resolve => {\n"
      "  const iframe = document.createElement('iframe');\n"
      "  iframe.src = '%s';\n"
      "  iframe.onload = () => {\n"
      "    const entries = performance.getEntriesByName('%s');\n"
      "    resolve(entries.length > 0 && entries[0].serverTiming.length === "
      "0);\n"
      "  };\n"
      "  document.body.appendChild(iframe);\n"
      "});",
      iframe_target_no_tao.c_str(), iframe_target_no_tao.c_str());
  EXPECT_EQ(true, EvalJs(shell(), script_no_tao));

  // 2. Same-origin iframe request forwarded by the Service Worker to a
  // cross-origin response with TAO: timing allow check passes, serverTiming
  // is exposed.
  const std::string iframe_target_tao =
      embedded_test_server()
          ->GetURL("/service_worker/empty.html?url=" +
                   cross_origin_server.GetURL("/server_timing_test_tao").spec())
          .spec();
  const std::string script_tao = base::StringPrintf(
      "new Promise(resolve => {\n"
      "  const iframe = document.createElement('iframe');\n"
      "  iframe.src = '%s';\n"
      "  iframe.onload = () => {\n"
      "    const entries = performance.getEntriesByName('%s');\n"
      "    resolve(entries.length > 0 && entries[0].serverTiming.length === 1 "
      "&& "
      "            entries[0].serverTiming[0].name === 'db');\n"
      "  };\n"
      "  document.body.appendChild(iframe);\n"
      "});",
      iframe_target_tao.c_str(), iframe_target_tao.c_str());
  EXPECT_EQ(true, EvalJs(shell(), script_tao));
}

// A navigation that the fetch handler passes through with
// `respondWith(fetch(event.request))` and that is redirected to an external
// scheme must still reach the external protocol handler. The browser computes
// the redirect target from the Location header of the opaque-redirect
// response, so that header must reach the browser unchanged.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       PassThroughNavigationRedirectToExternalScheme) {
  const GURL kExternalUrl("myapp://callback?code=123");

  class ExternalProtocolRecordingClient
      : public ContentBrowserTestContentBrowserClient {
   public:
    const std::optional<GURL>& external_url() const { return external_url_; }

    bool HandleExternalProtocol(
        const GURL& url,
        WebContents::Getter web_contents_getter,
        FrameTreeNodeId frame_tree_node_id,
        NavigationUIData* navigation_data,
        bool is_primary_main_frame,
        bool is_in_fenced_frame_tree,
        network::mojom::WebSandboxFlags sandbox_flags,
        ui::PageTransition page_transition,
        bool has_user_gesture,
        const std::optional<url::Origin>& initiating_origin,
        RenderFrameHost* initiator_document,
        const net::IsolationInfo& isolation_info,
        mojo::PendingRemote<network::mojom::URLLoaderFactory>* out_factory)
        override {
      external_url_ = url;
      return true;
    }

   private:
    std::optional<GURL> external_url_;
  };

  embedded_test_server()->RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/service_worker/redirect_to_external") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_FOUND);
        response->AddCustomHeader("Location", kExternalUrl.spec());
        return response;
      }));
  StartServerAndNavigateToSetup();

  // Register a service worker that controls /service_worker/ and passes
  // requests through with `respondWith(fetch(event.request))`.
  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE",
            EvalJs(shell(), "register('fetch_event_respond_with_fetch.js');"));

  ExternalProtocolRecordingClient browser_client;
  base::HistogramTester histogram_tester;
  TestNavigationObserver observer(shell()->web_contents());
  shell()->LoadURL(
      embedded_test_server()->GetURL("/service_worker/redirect_to_external"));
  observer.Wait();

  // The fetch handler handled the navigation request.
  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.FetchEvent.MainResource.Status",
      blink::ServiceWorkerStatusCode::kOk, 1);
  // The redirect to the external scheme reached the external protocol handler.
  EXPECT_EQ(browser_client.external_url(), kExternalUrl);
}

// A document that commits with a non-opaque origin because its response carries
// a `Content-Security-Policy: sandbox allow-same-origin` header must keep its
// service worker container in the browser process and remain controlled by the
// service worker.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       ContainerHostForCSPSandboxedAllowSameOriginDocument) {
  StartServerAndNavigateToSetup();

  // Register a service worker that controls /service_worker/.
  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE",
            EvalJs(shell(), "register('fetch_event_pass_through.js');"));

  // Navigate the main frame to a controlled page so it can host a subframe.
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/service_worker/empty.html")));
  RenderFrameHostImpl* main_frame = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(main_frame->GetLastCommittedServiceWorkerClient());
  EXPECT_TRUE(main_frame->GetLastCommittedServiceWorkerClient()->controller());

  // Create a same-site iframe with no `sandbox` attribute on the <iframe>
  // element. The response carries `Content-Security-Policy: sandbox
  // allow-same-origin`, so the subframe document commits with a non-opaque
  // origin and remains controlled by the service worker.
  GURL subframe_url = embedded_test_server()->GetURL(
      "/service_worker/csp_sandboxed_allow_same_origin.html");
  {
    EXPECT_TRUE(
        ExecJs(main_frame, JsReplace("let f = document.createElement('iframe');"
                                     "f.src = $1;"
                                     "document.body.appendChild(f);",
                                     subframe_url)));
    EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  }

  ASSERT_EQ(1u, main_frame->child_count());
  RenderFrameHostImpl* child_frame =
      main_frame->child_at(0)->current_frame_host();
  EXPECT_EQ(subframe_url, child_frame->GetLastCommittedURL());
  EXPECT_FALSE(child_frame->GetLastCommittedOrigin().opaque());
  ASSERT_TRUE(child_frame->GetLastCommittedServiceWorkerClient());
  EXPECT_TRUE(child_frame->GetLastCommittedServiceWorkerClient()->controller());

  // The same applies when the main frame itself is sandboxed with
  // allow-same-origin.
  shell()->LoadURL(subframe_url);
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  main_frame = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  EXPECT_FALSE(main_frame->GetLastCommittedOrigin().opaque());
  ASSERT_TRUE(main_frame->GetLastCommittedServiceWorkerClient());
  EXPECT_TRUE(main_frame->GetLastCommittedServiceWorkerClient()->controller());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, StartWorkerWhileInstalling) {
  StartServerAndNavigateToSetup();
  const char kWorkerUrl[] = "/service_worker/while_true_in_install_worker.js";
  WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::INSTALLING);
  blink::mojom::ServiceWorkerRegistrationOptions options(
      embedded_test_server()->GetURL(kWorkerUrl),
      blink::mojom::ScriptType::kClassic,
      blink::mojom::ServiceWorkerUpdateViaCache::kImports);
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
  public_context()->RegisterServiceWorker(
      embedded_test_server()->GetURL(kWorkerUrl), key, options,
      GlobalRenderFrameHostId(),
      base::BindOnce(&ExpectRegisterResultAndRun,
                     blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
  observer.Wait();

  base::RunLoop run_loop;
  GURL full_url = embedded_test_server()->GetURL(kWorkerUrl);
  wrapper()->StartActiveServiceWorker(
      full_url,
      blink::StorageKey::CreateFirstParty(url::Origin::Create(full_url)),
      base::BindLambdaForTesting([&](blink::ServiceWorkerStatusCode status) {
        EXPECT_EQ(status, blink::ServiceWorkerStatusCode::kErrorNotFound);
        run_loop.Quit();
      }));
  run_loop.Run();
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
// http://crbug.com/1347684
#define MAYBE_DispatchFetchEventToStoppedWorkerSynchronously \
  DISABLED_DispatchFetchEventToStoppedWorkerSynchronously
#else
#define MAYBE_DispatchFetchEventToStoppedWorkerSynchronously \
  DispatchFetchEventToStoppedWorkerSynchronously
#endif
// Make sure that a fetch event is dispatched to a stopped worker in the task
// which calls ServiceWorkerFetchDispatcher::Run().
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       MAYBE_DispatchFetchEventToStoppedWorkerSynchronously) {
  // Setup the server so that the test doesn't crash when tearing down.
  StartServerAndNavigateToSetup();

  WorkerRunningStatusObserver observer(public_context());
  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE", EvalJs(shell(), "register('fetch_event.js');"));
  observer.WaitUntilRunning();

  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer.version_id());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  {
    base::RunLoop loop;
    version->StopWorker(loop.QuitClosure());
    loop.Run();
    EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());
  }

  bool is_prepare_callback_called = false;
  base::RunLoop fetch_loop;
  blink::ServiceWorkerStatusCode fetch_status;
  ServiceWorkerFetchDispatcher::FetchEventResult fetch_result;
  blink::mojom::FetchAPIResponsePtr fetch_response;

  auto request = blink::mojom::FetchAPIRequest::New();
  request->url = embedded_test_server()->GetURL("/service_worker/in-scope");
  request->method = "GET";
  request->is_main_resource_load = true;
  auto dispatcher = std::make_unique<ServiceWorkerFetchDispatcher>(
      std::move(request), network::mojom::RequestDestination::kDocument,
      /*client_id=*/base::Uuid::GenerateRandomV4().AsLowercaseString(),
      /*resulting_client_id=*/
      base::Uuid::GenerateRandomV4().AsLowercaseString(), version,
      base::BindLambdaForTesting([&]() { is_prepare_callback_called = true; }),
      base::BindLambdaForTesting(
          [&](blink::ServiceWorkerStatusCode status,
              ServiceWorkerFetchDispatcher::FetchEventResult result,
              blink::mojom::FetchAPIResponsePtr response,
              blink::mojom::ServiceWorkerStreamHandlePtr,
              blink::mojom::ServiceWorkerFetchEventTimingPtr,
              blink::mojom::ServiceWorkerFetchHandlerErrorsPtr,
              scoped_refptr<ServiceWorkerVersion>) {
            fetch_status = status;
            fetch_result = result;
            fetch_response = std::move(response);
            fetch_loop.Quit();
          }));

  // DispatchFetchEvent is called synchronously with dispatcher->Run() even if
  // the worker is stopped.
  dispatcher->Run();
  EXPECT_TRUE(is_prepare_callback_called);
  EXPECT_FALSE(fetch_response);

  // Check if the fetch event is handled by fetch_event.js correctly.
  fetch_loop.Run();
  ASSERT_TRUE(fetch_response);
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, fetch_status);
  EXPECT_EQ(ServiceWorkerFetchDispatcher::FetchEventResult::kGotResponse,
            fetch_result);
  EXPECT_EQ(301, fetch_response->status_code);
}

// Check if a fetch event can be failed without crashing if starting a service
// worker fails. This is a regression test for https://crbug.com/1106977.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       DispatchFetchEventToBrokenWorker) {
  // Setup the server so that the test doesn't crash when tearing down.
  StartServerAndNavigateToSetup();

  WorkerRunningStatusObserver observer(public_context());
  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_EQ("DONE", EvalJs(shell(), "register('fetch_event.js');"));
  observer.WaitUntilRunning();

  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer.version_id());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  {
    base::RunLoop loop;
    version->StopWorker(loop.QuitClosure());
    loop.Run();
    EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());
  }

  // Set a non-existent resource to the version.
  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> resources;
  resources.push_back(storage::mojom::ServiceWorkerResourceRecord::New(
      123456789, version->script_url(), base::ByteSize(100),
      /*sha256_checksum=*/""));
  version->script_cache_map()->resource_map_.clear();
  version->script_cache_map()->SetResources(resources);

  bool is_prepare_callback_called = false;
  base::RunLoop fetch_loop;
  blink::ServiceWorkerStatusCode fetch_status;
  ServiceWorkerFetchDispatcher::FetchEventResult fetch_result;

  auto request = blink::mojom::FetchAPIRequest::New();
  request->url = embedded_test_server()->GetURL("/service_worker/in-scope");
  request->method = "GET";
  request->is_main_resource_load = true;
  auto dispatcher = std::make_unique<ServiceWorkerFetchDispatcher>(
      std::move(request), network::mojom::RequestDestination::kDocument,
      /*client_id=*/base::Uuid::GenerateRandomV4().AsLowercaseString(),
      /*resulting_client_id==*/
      base::Uuid::GenerateRandomV4().AsLowercaseString(), version,
      base::BindLambdaForTesting([&]() { is_prepare_callback_called = true; }),
      base::BindLambdaForTesting(
          [&](blink::ServiceWorkerStatusCode status,
              ServiceWorkerFetchDispatcher::FetchEventResult result,
              blink::mojom::FetchAPIResponsePtr response,
              blink::mojom::ServiceWorkerStreamHandlePtr,
              blink::mojom::ServiceWorkerFetchEventTimingPtr,
              blink::mojom::ServiceWorkerFetchHandlerErrorsPtr,
              scoped_refptr<ServiceWorkerVersion>) {
            fetch_status = status;
            fetch_result = result;
            fetch_loop.Quit();
          }));

  // DispatchFetchEvent is called synchronously with dispatcher->Run() even if
  // the worker is stopped.
  dispatcher->Run();
  EXPECT_TRUE(is_prepare_callback_called);

  // Check if the fetch event fails due to error of reading the resource.
  fetch_loop.Run();
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kErrorDiskCache, fetch_status);
  EXPECT_EQ(ServiceWorkerFetchDispatcher::FetchEventResult::kShouldFallback,
            fetch_result);

  // Make sure that no crash happens in the remaining tasks.
  base::RunLoop().RunUntilIdle();
}

class UserAgentServiceWorkerBrowserTest : public ServiceWorkerBrowserTest {
 public:
  std::string GetExpectedUserAgent() const {
    return ShellContentBrowserClient::Get()->GetUserAgent();
  }

  void CheckUserAgentString(const std::string& user_agent_value) {
    // A regular expression that matches Chrome/{major_version}.{minor_version}
    // in the User-Agent string, where the {minor_version} is captured.
    static constexpr char kChromeVersionRegex[] =
        "Chrome/[0-9]+\\.([0-9]+\\.[0-9]+\\.[0-9]+)";
    // The minor version in the reduced UA string is always "0.0.0".
    static constexpr char kReducedMinorVersion[] = "0.0.0";

    std::string minor_version;
    EXPECT_TRUE(re2::RE2::PartialMatch(user_agent_value, kChromeVersionRegex,
                                       &minor_version));

    EXPECT_EQ(minor_version, kReducedMinorVersion);
  }
};

IN_PROC_BROWSER_TEST_F(UserAgentServiceWorkerBrowserTest, NavigatorUserAgent) {
  embedded_test_server()->StartAcceptingConnections();

  // The URL that was used to test user-agent.
  static constexpr char kOriginUrl[] = "https://127.0.0.1:44444";

  const GURL main_page_url(
      base::StrCat({kOriginUrl, "/create_service_worker.html"}));
  const GURL service_worker_url(base::StrCat({kOriginUrl, "/user_agent.js"}));

  std::map<GURL, int /* number_of_invocations */> expected_request_urls = {
      {main_page_url, 2}, {service_worker_url, 1}};

  base::RunLoop run_loop;
  URLLoaderInterceptor service_worker_loader(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        auto it = expected_request_urls.find(params->url_request.url);
        if (it == expected_request_urls.end()) {
          return false;
        }

        std::string path = "content/test/data/service_worker";
        path.append(std::string(params->url_request.url.path()));

        std::string headers = "HTTP/1.1 200 OK\n";
        base::StrAppend(&headers,
                        {"Content-Type: text/",
                         base::EndsWith(params->url_request.url.path(), ".js")
                             ? "javascript"
                             : "html",
                         "\n"});

        URLLoaderInterceptor::WriteResponse(
            path, params->client.get(), &headers, std::optional<net::SSLInfo>(),
            params->url_request.url);

        if (--it->second == 0) {
          expected_request_urls.erase(it);
        }
        if (expected_request_urls.empty()) {
          run_loop.Quit();
        }
        return true;
      }));

  // Navigate to the page that has the scripts for registering service workers.
  NavigateToURLBlockUntilNavigationsComplete(shell(), main_page_url, 1);
  // Register a service worker that responds to requests with
  // navigator.userAgent.
  EXPECT_EQ(
      "DONE",
      EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
             base::StrCat({"register('", service_worker_url.spec(), "');"})));
  // Reload the page so that the service worker handles the request.
  ReloadBlockUntilNavigationsComplete(shell(), 1);

  // Fetch the response containing the result of navigator.userAgent from the
  // service worker.
  const std::string navigator_user_agent =
      EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
             "fetch('./user_agent_sw').then(response => response.text())")
          .ExtractString();

  EXPECT_EQ(GetExpectedUserAgent(), navigator_user_agent);
  CheckUserAgentString(navigator_user_agent);

  run_loop.Run();
}

// Regression test for https://crbug.com/1077916.
// Update the service worker by registering a worker with different script url.
// This test makes sure the worker can handle the fetch event using CacheStorage
// API.
// TODO(crbug.com/40695132): flaky on all platforms.
IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       DISABLED_UpdateOnScriptUrlChange) {
  StartServerAndNavigateToSetup();
  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));

  // Register a service worker.
  EXPECT_EQ(
      "DONE",
      EvalJs(
          shell(),
          "registerWithoutAwaitingReady('fetch_event.js', './empty.html');"));
  {
    const base::flat_map<int64_t, ServiceWorkerRunningInfo>& infos =
        public_context()->GetRunningServiceWorkerInfos();
    ASSERT_FALSE(infos.empty());
    const ServiceWorkerRunningInfo& running_info = infos.rbegin()->second;
    EXPECT_EQ(embedded_test_server()->GetURL("/service_worker/fetch_event.js"),
              running_info.script_url);
  }

  // Update the service worker by changing the script url.
  WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);
  EXPECT_EQ("DONE", EvalJs(shell(),
                           "registerWithoutAwaitingReady('fetch_event_response_"
                           "via_cache.js', './empty.html');"));

  {
    const base::flat_map<int64_t, ServiceWorkerRunningInfo>& infos =
        public_context()->GetRunningServiceWorkerInfos();
    ASSERT_FALSE(infos.empty());
    const ServiceWorkerRunningInfo& running_info = infos.rbegin()->second;
    EXPECT_EQ(embedded_test_server()->GetURL(
                  "/service_worker/fetch_event_response_via_cache.js"),
              running_info.script_url);
  }
  observer.Wait();

  // Navigation should succeed.
  const std::u16string title = u"ServiceWorker test - empty page";
  TitleWatcher title_watcher(shell()->web_contents(), title);
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/service_worker/empty.html")));
  EXPECT_EQ(title, title_watcher.WaitAndGetTitle());
}

// TODO(crbug.com/40514526): ServiceWorkerNavigationPreloadTest should be
// converted to WPT.
class ServiceWorkerNavigationPreloadTest : public ServiceWorkerBrowserTest {
 public:
  using self = ServiceWorkerNavigationPreloadTest;

  ~ServiceWorkerNavigationPreloadTest() override = default;

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ServiceWorkerBrowserTest::SetUpOnMainThread();
  }

 protected:
  static const std::string kNavigationPreloadHeaderName;
  static const std::string kEnableNavigationPreloadScript;
  static const std::string kPreloadResponseTestScript;

  static bool HasNavigationPreloadHeader(
      const net::test_server::HttpRequest& request) {
    return request.headers.find(kNavigationPreloadHeaderName) !=
           request.headers.end();
  }

  static std::string GetNavigationPreloadHeader(
      const net::test_server::HttpRequest& request) {
    DCHECK(HasNavigationPreloadHeader(request));
    return request.headers.find(kNavigationPreloadHeaderName)->second;
  }

  void SetupForNavigationPreloadTest(const GURL& scope,
                                     const GURL& worker_url) {
    WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);

    blink::mojom::ServiceWorkerRegistrationOptions options(
        scope, blink::mojom::ScriptType::kClassic,
        blink::mojom::ServiceWorkerUpdateViaCache::kImports);
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
    public_context()->RegisterServiceWorker(
        worker_url, key, options, GlobalRenderFrameHostId(),
        base::BindOnce(&ExpectRegisterResultAndRun,
                       blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
    observer.Wait();
  }

  std::string LoadNavigationPreloadTestPage(const GURL& page_url,
                                            const GURL& worker_url,
                                            const char* expected_result) {
    RegisterMonitorRequestHandler();
    StartServerAndNavigateToSetup();
    SetupForNavigationPreloadTest(page_url, worker_url);

    const std::u16string title = u"PASS";
    TitleWatcher title_watcher(shell()->web_contents(), title);
    title_watcher.AlsoWaitForTitle(u"ERROR");
    title_watcher.AlsoWaitForTitle(u"REJECTED");
    title_watcher.AlsoWaitForTitle(u"RESOLVED");
    EXPECT_TRUE(NavigateToURL(shell(), page_url));
    EXPECT_EQ(base::ASCIIToUTF16(expected_result),
              title_watcher.WaitAndGetTitle());
    return GetTextContent();
  }

  void RegisterMonitorRequestHandler() {
    embedded_test_server()->RegisterRequestMonitor(base::BindRepeating(
        &ServiceWorkerNavigationPreloadTest::MonitorRequestHandler,
        base::Unretained(this)));
  }

  void RegisterStaticFile(const std::string& relative_url,
                          const std::string& content,
                          const std::string& content_type) {
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &ServiceWorkerNavigationPreloadTest::StaticRequestHandler,
        base::Unretained(this), relative_url, content, content_type));
  }

  // Registers a request handler that serves the given `content` gzipped.
  // Used for testing compressed resource handling.
  void RegisterCompressedStaticFile(const std::string& relative_url,
                                    const std::string& content,
                                    const std::string& content_type) {
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &ServiceWorkerNavigationPreloadTest::CompressedStaticRequestHandler,
        base::Unretained(this), relative_url, content, content_type));
  }

  void RegisterCustomResponse(const std::string& relative_url,
                              const net::HttpStatusCode code,
                              const std::optional<std::string>& reason,
                              const base::StringPairs& headers,
                              const std::string& content) {
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&self::CustomRequestHandler, base::Unretained(this),
                            relative_url, code, reason, headers, content));
  }

  void RegisterKeepSearchRedirect(const std::string& relative_url,
                                  const std::string& redirect_location) {
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &ServiceWorkerNavigationPreloadTest::KeepSearchRedirectHandler,
        base::Unretained(this), relative_url, redirect_location));
  }

  int GetRequestCount(const std::string& relative_url) const {
    const auto& it = request_log_.find(relative_url);
    if (it == request_log_.end()) {
      return 0;
    }
    return it->second.size();
  }

  std::string GetTextContent() {
    base::RunLoop run_loop;
    std::string text_content;
    shell()->web_contents()->GetPrimaryMainFrame()->ExecuteJavaScriptForTests(
        u"document.body.textContent;",
        base::BindOnce(&StoreString, &text_content, run_loop.QuitClosure()),
        ISOLATED_WORLD_ID_GLOBAL);
    run_loop.Run();
    return text_content;
  }

  std::map<std::string, std::vector<net::test_server::HttpRequest>>
      request_log_;

 private:
  class CustomResponse : public net::test_server::HttpResponse {
   public:
    explicit CustomResponse(const net::HttpStatusCode code,
                            const std::optional<std::string>& reason,
                            const base::StringPairs& headers,
                            const std::string& content)
        : code_(code), reason_(reason), headers_(headers), content_(content) {}

    CustomResponse(const CustomResponse&) = delete;
    CustomResponse& operator=(const CustomResponse&) = delete;

    ~CustomResponse() override {}

    void SendResponse(base::WeakPtr<net::test_server::HttpResponseDelegate>
                          delegate) override {
      delegate->SendHeadersContentAndFinish(
          code_, reason_.value_or(std::string(net::GetHttpReasonPhrase(code_))),
          headers_, content_);
    }

   private:
    net::HttpStatusCode code_;
    std::optional<std::string> reason_;
    base::StringPairs headers_;
    std::string content_;
  };

  std::unique_ptr<net::test_server::HttpResponse> StaticRequestHandler(
      const std::string& relative_url,
      const std::string& content,
      const std::string& content_type,
      const net::test_server::HttpRequest& request) const {
    const size_t query_position = request.relative_url.find('?');
    if (request.relative_url.substr(0, query_position) != relative_url) {
      return nullptr;
    }
    std::unique_ptr<net::test_server::BasicHttpResponse> http_response(
        std::make_unique<net::test_server::BasicHttpResponse>());
    http_response->set_code(net::HTTP_OK);
    http_response->set_content(content);
    http_response->set_content_type(content_type);
    return std::move(http_response);
  }

  // Request handler implementation for RegisterCompressedStaticFile.
  // Compresses the provided `content` using gzip and sets the appropriate
  // Content-Encoding header.
  std::unique_ptr<net::test_server::HttpResponse>
  CompressedStaticRequestHandler(
      const std::string& relative_url,
      const std::string& content,
      const std::string& content_type,
      const net::test_server::HttpRequest& request) const {
    const size_t query_position = request.relative_url.find('?');
    if (request.relative_url.substr(0, query_position) != relative_url) {
      return nullptr;
    }
    std::unique_ptr<net::test_server::BasicHttpResponse> http_response(
        std::make_unique<net::test_server::BasicHttpResponse>());
    http_response->set_code(net::HTTP_OK);
    http_response->set_content(
        base::as_string_view(net::CompressGzip(content)));
    http_response->set_content_type(content_type);
    http_response->AddCustomHeader("Content-Encoding", "gzip");
    return std::move(http_response);
  }

  std::unique_ptr<net::test_server::HttpResponse> CustomRequestHandler(
      const std::string& relative_url,
      const net::HttpStatusCode code,
      const std::optional<std::string>& reason,
      const base::StringPairs& headers,
      const std::string& content,
      const net::test_server::HttpRequest& request) const {
    const size_t query_position = request.relative_url.find('?');
    if (request.relative_url.substr(0, query_position) != relative_url) {
      return nullptr;
    }
    return std::make_unique<CustomResponse>(code, reason, headers, content);
  }

  std::unique_ptr<net::test_server::HttpResponse> KeepSearchRedirectHandler(
      const std::string& relative_url,
      const std::string& redirect_location,
      const net::test_server::HttpRequest& request) const {
    const size_t query_position = request.relative_url.find('?');
    if (request.relative_url.substr(0, query_position) != relative_url) {
      return nullptr;
    }
    std::unique_ptr<net::test_server::BasicHttpResponse> response(
        new net::test_server::BasicHttpResponse());
    response->set_code(net::HTTP_PERMANENT_REDIRECT);
    response->AddCustomHeader(
        "Location",
        query_position == std::string::npos
            ? redirect_location
            : redirect_location + request.relative_url.substr(query_position));
    return std::move(response);
  }

  void MonitorRequestHandler(const net::test_server::HttpRequest& request) {
    request_log_[request.relative_url].push_back(request);
  }
};

const std::string
    ServiceWorkerNavigationPreloadTest::kNavigationPreloadHeaderName(
        "Service-Worker-Navigation-Preload");

const std::string
    ServiceWorkerNavigationPreloadTest::kEnableNavigationPreloadScript(
        "self.addEventListener('activate', event => {\n"
        "    event.waitUntil(self.registration.navigationPreload.enable());\n"
        "  });\n");

const std::string
    ServiceWorkerNavigationPreloadTest::kPreloadResponseTestScript =
        "var preload_resolve;\n"
        "var preload_promise = new Promise(r => { preload_resolve = r; });\n"
        "self.addEventListener('fetch', event => {\n"
        "    event.waitUntil(event.preloadResponse.then(\n"
        "        r => {\n"
        "          if (!r) {\n"
        "            preload_resolve(\n"
        "                {result: 'RESOLVED', \n"
        "                 info: 'Resolved with ' + r + '.'});\n"
        "            return;\n"
        "          }\n"
        "          var info = {};\n"
        "          info.type = r.type;\n"
        "          info.url = r.url;\n"
        "          info.status = r.status;\n"
        "          info.ok = r.ok;\n"
        "          info.statusText = r.statusText;\n"
        "          info.headers = [];\n"
        "          r.headers.forEach(\n"
        "              (v, n) => { info.headers.push([n,v]); });\n"
        "          preload_resolve({result: 'RESOLVED',\n"
        "                           info: JSON.stringify(info)}); },\n"
        "        e => { preload_resolve({result: 'REJECTED',\n"
        "                                info: e.toString()}); }));\n"
        "    event.respondWith(\n"
        "        new Response(\n"
        "            '<title>WAITING</title><script>\\n' +\n"
        "            'navigator.serviceWorker.onmessage = e => {\\n' +\n"
        "            '    var div = document.createElement(\\'div\\');\\n' +\n"
        "            '    div.appendChild(' +\n"
        "            '        document.createTextNode(e.data.info));\\n' +\n"
        "            '    document.body.appendChild(div);\\n' +\n"
        "            '    document.title = e.data.result;\\n' +\n"
        "            '  };\\n' +\n"
        "            'navigator.serviceWorker.controller.postMessage(\\n' +\n"
        "            '    null);\\n' +\n"
        "            '</script>',"
        "            {headers: [['content-type', 'text/html']]}));\n"
        "  });\n"
        "self.addEventListener('message', event => {\n"
        "    event.waitUntil(\n"
        "        preload_promise.then(\n"
        "            result => event.source.postMessage(result)));\n"
        "  });";

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest, NetworkFallback) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  const char kPage[] = "<title>PASS</title>Hello world.";
  const std::string kScript = kEnableNavigationPreloadScript +
                              "self.addEventListener('fetch', event => {\n"
                              "    // Do nothing.\n"
                              "  });";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterStaticFile(kPageUrl, kPage, "text/html");
  RegisterStaticFile(kWorkerUrl, kScript, "text/javascript");

  EXPECT_EQ("Hello world.",
            LoadNavigationPreloadTestPage(page_url, worker_url, "PASS"));

  // The page request can be sent one, two, or three times.
  // - A navigation preload request may be sent. But it is possible that the
  //   navigation preload request is canceled before reaching the server.
  // - A fallback request must be sent since respondWith wasn't used.
  // - A second fallback request can be sent because the HttpCache may get
  //   confused when there are two concurrent requests (navigation preload and
  //   fallback) and one of them is cancelled (navigation preload). It restarts
  //   the ongoing request, possibly triggering another network request (see
  //   https://crbug.com/876911).
  const int request_count = GetRequestCount(kPageUrl);
  EXPECT_TRUE(request_count == 1 || request_count == 2 || request_count == 3)
      << request_count;

  // There should be at least one fallback request.
  int fallback_count = 0;
  const auto& requests = request_log_[kPageUrl];
  for (int i = 0; i < request_count; i++) {
    if (!HasNavigationPreloadHeader(requests[i])) {
      fallback_count++;
    }
  }
  EXPECT_GT(fallback_count, 0);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest, SetHeaderValue) {
  const std::string kPageUrl = "/service_worker/navigation_preload.html";
  const std::string kWorkerUrl = "/service_worker/navigation_preload.js";
  const std::string kPage = "<title>FROM_SERVER</title>";
  const std::string kScript =
      "function createResponse(title, body) {\n"
      "  return new Response('<title>' + title + '</title>' + body,\n"
      "                      {headers: [['content-type', 'text/html']]})\n"
      "}\n"
      "self.addEventListener('fetch', event => {\n"
      "    if (event.request.url.indexOf('?enable') != -1) {\n"
      "      event.respondWith(\n"
      "          self.registration.navigationPreload.enable()\n"
      "            .then(_ => event.preloadResponse)\n"
      "            .then(res => createResponse('ENABLED', res)));\n"
      "    } else if (event.request.url.indexOf('?change') != -1) {\n"
      "      event.respondWith(\n"
      "          self.registration.navigationPreload.setHeaderValue('Hello')\n"
      "            .then(_ => event.preloadResponse)\n"
      "            .then(res => createResponse('CHANGED', res)));\n"
      "    } else if (event.request.url.indexOf('?disable') != -1) {\n"
      "      event.respondWith(\n"
      "          self.registration.navigationPreload.disable()\n"
      "            .then(_ => event.preloadResponse)\n"
      "            .then(res => createResponse('DISABLED', res)));\n"
      "    } else if (event.request.url.indexOf('?test') != -1) {\n"
      "      event.respondWith(event.preloadResponse.then(res =>\n"
      "          createResponse('TEST', res)));\n"
      "    }\n"
      "  });";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterStaticFile(kPageUrl, kPage, "text/html");
  RegisterStaticFile(kWorkerUrl, kScript, "text/javascript");

  RegisterMonitorRequestHandler();
  StartServerAndNavigateToSetup();
  SetupForNavigationPreloadTest(page_url, worker_url);

  const std::string kPageUrl1 = kPageUrl + "?enable";
  const std::u16string title1 = u"ENABLED";
  TitleWatcher title_watcher1(shell()->web_contents(), title1);
  title_watcher1.AlsoWaitForTitle(u"FROM_SERVER");
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(kPageUrl1)));
  EXPECT_EQ(title1, title_watcher1.WaitAndGetTitle());
  // When the navigation started, the navigation preload was not enabled yet.
  EXPECT_EQ("undefined", GetTextContent());
  ASSERT_EQ(0, GetRequestCount(kPageUrl1));

  const std::string kPageUrl2 = kPageUrl + "?change";
  const std::u16string title2 = u"CHANGED";
  TitleWatcher title_watcher2(shell()->web_contents(), title2);
  title_watcher2.AlsoWaitForTitle(u"FROM_SERVER");
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(kPageUrl2)));
  EXPECT_EQ(title2, title_watcher2.WaitAndGetTitle());
  // When the navigation started, the navigation preload was enabled, but the
  // header was not changed yet.
  EXPECT_EQ("[object Response]", GetTextContent());
  ASSERT_EQ(1, GetRequestCount(kPageUrl2));
  ASSERT_TRUE(HasNavigationPreloadHeader(request_log_[kPageUrl2][0]));
  EXPECT_EQ("true", GetNavigationPreloadHeader(request_log_[kPageUrl2][0]));

  const std::string kPageUrl3 = kPageUrl + "?disable";
  const std::u16string title3 = u"DISABLED";
  TitleWatcher title_watcher3(shell()->web_contents(), title3);
  title_watcher3.AlsoWaitForTitle(u"FROM_SERVER");
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(kPageUrl3)));
  EXPECT_EQ(title3, title_watcher3.WaitAndGetTitle());
  // When the navigation started, the navigation preload was not disabled yet.
  EXPECT_EQ("[object Response]", GetTextContent());
  ASSERT_EQ(1, GetRequestCount(kPageUrl3));
  ASSERT_TRUE(HasNavigationPreloadHeader(request_log_[kPageUrl3][0]));
  EXPECT_EQ("Hello", GetNavigationPreloadHeader(request_log_[kPageUrl3][0]));

  const std::string kPageUrl4 = kPageUrl + "?test";
  const std::u16string title4 = u"TEST";
  TitleWatcher title_watcher4(shell()->web_contents(), title4);
  title_watcher4.AlsoWaitForTitle(u"FROM_SERVER");
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(kPageUrl4)));
  EXPECT_EQ(title4, title_watcher4.WaitAndGetTitle());
  // When the navigation started, the navigation preload must be disabled.
  EXPECT_EQ("undefined", GetTextContent());
  ASSERT_EQ(0, GetRequestCount(kPageUrl4));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest,
                       RespondWithNavigationPreload) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  const char kPage[] = "<title>PASS</title>Hello world.";
  const std::string kScript =
      kEnableNavigationPreloadScript +
      "self.addEventListener('fetch', event => {\n"
      "    if (!event.preloadResponse) {\n"
      "      event.respondWith(\n"
      "          new Response('<title>ERROR</title>',"
      "                       {headers: [['content-type', 'text/html']]}));\n"
      "      return;\n"
      "    }\n"
      "    event.respondWith(event.preloadResponse);\n"
      "  });";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterStaticFile(kPageUrl, kPage, "text/html");
  RegisterStaticFile(kWorkerUrl, kScript, "text/javascript");

  EXPECT_EQ("Hello world.",
            LoadNavigationPreloadTestPage(page_url, worker_url, "PASS"));

  // The page request must be sent only once, since the worker responded with
  // the navigation preload response
  ASSERT_EQ(1, GetRequestCount(kPageUrl));
  EXPECT_EQ("true",
            request_log_[kPageUrl][0].headers[kNavigationPreloadHeaderName]);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest, GetResponseText) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  const char kPage[] = "<title>PASS</title>Hello world.";
  const std::string kScript =
      kEnableNavigationPreloadScript +
      "self.addEventListener('fetch', event => {\n"
      "    event.respondWith(\n"
      "        event.preloadResponse\n"
      "          .then(response => response.text())\n"
      "          .then(text =>\n"
      "                  new Response(\n"
      "                      text,\n"
      "                      {headers: [['content-type', 'text/html']]})));\n"
      "  });";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterStaticFile(kPageUrl, kPage, "text/html");
  RegisterStaticFile(kWorkerUrl, kScript, "text/javascript");

  EXPECT_EQ("Hello world.",
            LoadNavigationPreloadTestPage(page_url, worker_url, "PASS"));

  // The page request must be sent only once, since the worker responded with
  // "Hello world".
  EXPECT_EQ(1, GetRequestCount(kPageUrl));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest,
                       GetLargeResponseText) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  std::string title = "<title>PASS</title>";
  // A large body that exceeds the default size of a mojo::DataPipe.
  constexpr size_t kBodySize = 128 * 1024;
  // Randomly generate the body data
  int index = 0;
  std::string body;
  for (size_t i = 0; i < kBodySize; ++i) {
    body += static_cast<char>(index + 'a');
    index = (37 * index + 11) % 26;
  }
  const std::string kScript =
      kEnableNavigationPreloadScript +
      "self.addEventListener('fetch', event => {\n"
      "    event.respondWith(\n"
      "        event.preloadResponse\n"
      "          .then(response => response.text())\n"
      "          .then(text =>\n"
      "                  new Response(\n"
      "                      text,\n"
      "                      {headers: [['content-type', 'text/html']]})));\n"
      "  });";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterStaticFile(kPageUrl, title + body, "text/html");
  RegisterStaticFile(kWorkerUrl, kScript, "text/javascript");

  EXPECT_EQ(body, LoadNavigationPreloadTestPage(page_url, worker_url, "PASS"));

  // The page request must be sent only once, since the worker responded with
  // a synthetic Response.
  EXPECT_EQ(1, GetRequestCount(kPageUrl));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest,
                       GetLargeResponseCloneText) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  std::string title = "<title>PASS</title>";
  // A large body that exceeds the default size of a mojo::DataPipe.
  constexpr size_t kBodySize = 128 * 1024;
  // Randomly generate the body data
  int index = 0;
  std::string body;
  for (size_t i = 0; i < kBodySize; ++i) {
    body += static_cast<char>(index + 'a');
    index = (37 * index + 11) % 26;
  }
  const std::string kScript =
      kEnableNavigationPreloadScript +
      "self.addEventListener('fetch', event => {\n"
      "    event.respondWith(\n"
      "        event.preloadResponse\n"
      "          .then(response => response.clone())\n"
      "          .then(response => response.text())\n"
      "          .then(text =>\n"
      "                  new Response(\n"
      "                      text,\n"
      "                      {headers: [['content-type', 'text/html']]})));\n"
      "  });";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterStaticFile(kPageUrl, title + body, "text/html");
  RegisterStaticFile(kWorkerUrl, kScript, "text/javascript");

  EXPECT_EQ(body, LoadNavigationPreloadTestPage(page_url, worker_url, "PASS"));

  // The page request must be sent only once, since the worker responded with
  // a synthetic Response.
  EXPECT_EQ(1, GetRequestCount(kPageUrl));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest,
                       GetLargeResponseReadableStream) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  std::string title = "<title>PASS</title>";
  // A large body that exceeds the default size of a mojo::DataPipe.
  constexpr size_t kBodySize = 128 * 1024;
  // Randomly generate the body data
  int index = 0;
  std::string body;
  for (size_t i = 0; i < kBodySize; ++i) {
    body += static_cast<char>(index + 'a');
    index = (37 * index + 11) % 26;
  }
  const std::string kScript =
      kEnableNavigationPreloadScript +
      "function drain(reader) {\n"
      "  var data = [];\n"
      "  var decoder = new TextDecoder();\n"
      "  function nextChunk(chunk) {\n"
      "    if (chunk.done)\n"
      "      return data.join('');\n"
      "    data.push(decoder.decode(chunk.value));\n"
      "    return reader.read().then(nextChunk);\n"
      "  }\n"
      "  return reader.read().then(nextChunk);\n"
      "}\n"
      "self.addEventListener('fetch', event => {\n"
      "    event.respondWith(\n"
      "        event.preloadResponse\n"
      "          .then(response => response.body.getReader())\n"
      "          .then(reader => drain(reader))\n"
      "          .then(text =>\n"
      "                  new Response(\n"
      "                      text,\n"
      "                      {headers: [['content-type', 'text/html']]})));\n"
      "  });";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterStaticFile(kPageUrl, title + body, "text/html");
  RegisterStaticFile(kWorkerUrl, kScript, "text/javascript");

  EXPECT_EQ(body, LoadNavigationPreloadTestPage(page_url, worker_url, "PASS"));

  // The page request must be sent only once, since the worker responded with
  // a synthetic Response.
  EXPECT_EQ(1, GetRequestCount(kPageUrl));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest, NetworkError) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterStaticFile(
      kWorkerUrl, kEnableNavigationPreloadScript + kPreloadResponseTestScript,
      "text/javascript");

  RegisterMonitorRequestHandler();
  StartServerAndNavigateToSetup();
  SetupForNavigationPreloadTest(page_url, worker_url);

  EXPECT_TRUE(embedded_test_server()->ShutdownAndWaitUntilComplete());

  const std::u16string title = u"REJECTED";
  TitleWatcher title_watcher(shell()->web_contents(), title);
  title_watcher.AlsoWaitForTitle(u"RESOLVED");
  EXPECT_TRUE(NavigateToURL(shell(), page_url));
  EXPECT_EQ(title, title_watcher.WaitAndGetTitle());
  EXPECT_EQ(kNavigationPreloadNetworkError, GetTextContent());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest,
                       PreloadHeadersSimple) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  const char kPage[] = "<title>ERROR</title>Hello world.";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterStaticFile(kPageUrl, kPage, "text/html");
  RegisterStaticFile(
      kWorkerUrl, kEnableNavigationPreloadScript + kPreloadResponseTestScript,
      "text/javascript");

  std::optional<base::Value> result = base::JSONReader::Read(
      LoadNavigationPreloadTestPage(page_url, worker_url, "RESOLVED"),
      base::JSON_PARSE_CHROMIUM_EXTENSIONS);

  // The page request must be sent only once, since the worker responded with
  // a generated Response.
  EXPECT_EQ(1, GetRequestCount(kPageUrl));
  base::DictValue* dict = result->GetIfDict();
  ASSERT_TRUE(dict);
  EXPECT_EQ("basic", GetString(*dict, "type"));
  EXPECT_EQ(page_url, GURL(GetString(*dict, "url")));
  EXPECT_EQ(200, GetInt(*dict, "status"));
  EXPECT_TRUE(GetBoolean(*dict, "ok"));
  EXPECT_EQ("OK", GetString(*dict, "statusText"));
  EXPECT_TRUE(CheckHeader(*dict, "content-type", "text/html"));
  EXPECT_TRUE(CheckHeader(*dict, "content-length",
                          base::NumberToString(sizeof(kPage) - 1)));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest, NotEnabled) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  const char kPage[] = "<title>ERROR</title>Hello world.";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterStaticFile(kPageUrl, kPage, "text/html");
  RegisterStaticFile(kWorkerUrl, kPreloadResponseTestScript, "text/javascript");

  EXPECT_EQ("Resolved with undefined.",
            LoadNavigationPreloadTestPage(page_url, worker_url, "RESOLVED"));

  // The page request must not be sent, since the worker responded with a
  // generated Response and the navigation preload isn't enabled.
  EXPECT_EQ(0, GetRequestCount(kPageUrl));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest,
                       PreloadHeadersCustom) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  const base::StringPairs kPageResponseHeaders = {
      {"Connection", "close"},        {"Content-Length", "32"},
      {"Content-Type", "text/html"},  {"Custom-Header", "pen pineapple"},
      {"Custom-Header", "apple pen"}, {"Set-Cookie", "COOKIE1"},
      {"Set-Cookie2", "COOKIE2"},
  };
  const char kPageResonseContent[] = "<title>ERROR</title>Hello world.";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterCustomResponse(kPageUrl, net::HTTP_CREATED, "HELLOWORLD",
                         kPageResponseHeaders, kPageResonseContent);
  RegisterStaticFile(
      kWorkerUrl, kEnableNavigationPreloadScript + kPreloadResponseTestScript,
      "text/javascript");

  std::optional<base::Value> result = base::JSONReader::Read(
      LoadNavigationPreloadTestPage(page_url, worker_url, "RESOLVED"),
      base::JSON_PARSE_CHROMIUM_EXTENSIONS);

  // The page request must be sent only once, since the worker responded with
  // a generated Response.
  EXPECT_EQ(1, GetRequestCount(kPageUrl));
  base::DictValue* dict = result->GetIfDict();
  ASSERT_TRUE(dict);
  EXPECT_EQ("basic", GetString(*dict, "type"));
  EXPECT_EQ(page_url, GURL(GetString(*dict, "url")));
  EXPECT_EQ(201, GetInt(*dict, "status"));
  EXPECT_TRUE(GetBoolean(*dict, "ok"));
  EXPECT_EQ("HELLOWORLD", GetString(*dict, "statusText"));
  EXPECT_TRUE(CheckHeader(*dict, "content-type", "text/html"));
  EXPECT_TRUE(CheckHeader(*dict, "content-length", "32"));
  EXPECT_TRUE(CheckHeader(*dict, "custom-header", "pen pineapple, apple pen"));
  // The forbidden response headers (Set-Cookie, Set-Cookie2) must be removed.
  EXPECT_FALSE(HasHeader(*dict, "set-cookie"));
  EXPECT_FALSE(HasHeader(*dict, "set-cookie2"));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest,
                       InvalidRedirect_MultiLocation) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  const char kRedirectedPageUrl1[] =
      "/service_worker/navigation_preload_redirected1.html";
  const char kRedirectedPageUrl2[] =
      "/service_worker/navigation_preload_redirected2.html";
  const base::StringPairs kPageResponseHeaders = {
      // "HTTP/1.1 302 Found\r\n"
      {"Connection", "close"},
      {"Location", "/service_worker/navigation_preload_redirected1.html"},
      {"Location", "/service_worker/navigation_preload_redirected2.html"},
  };
  const char kRedirectedPage[] = "<title>ERROR</title>Redirected page.";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterCustomResponse(kPageUrl, net::HTTP_FOUND, "FOUND",
                         kPageResponseHeaders, "");
  RegisterStaticFile(
      kWorkerUrl, kEnableNavigationPreloadScript + kPreloadResponseTestScript,
      "text/javascript");
  RegisterStaticFile(kRedirectedPageUrl1, kRedirectedPage, "text/html");

  // According to the spec, multiple Location headers is not an error. So the
  // preloadResponse must be resolved with an opaque redirect response.
  // But Chrome treats multiple Location headers as an error (crbug.com/98895).
  EXPECT_EQ(kNavigationPreloadNetworkError,
            LoadNavigationPreloadTestPage(page_url, worker_url, "REJECTED"));

  // The page request must be sent only once, since the worker responded with
  // a generated Response.
  EXPECT_EQ(1, GetRequestCount(kPageUrl));
  // The redirected request must not be sent.
  EXPECT_EQ(0, GetRequestCount(kRedirectedPageUrl1));
  EXPECT_EQ(0, GetRequestCount(kRedirectedPageUrl2));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest,
                       InvalidRedirect_InvalidLocation) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  const base::StringPairs kPageResponseHeaders = {
      // "HTTP/1.1 302 Found\r\n"
      {"Connection", "close"},
      {"Location", "http://"},
  };
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterCustomResponse(kPageUrl, net::HTTP_FOUND, "FOUND",
                         kPageResponseHeaders, "");
  RegisterStaticFile(
      kWorkerUrl, kEnableNavigationPreloadScript + kPreloadResponseTestScript,
      "text/javascript");

  // TODO(horo): According to the spec, even if the location URL is invalid, the
  // preloadResponse must be resolve with an opaque redirect response. But
  // currently Chrome handles the invalid location URL in the browser process as
  // an error. crbug.com/707185
  EXPECT_EQ(kNavigationPreloadNetworkError,
            LoadNavigationPreloadTestPage(page_url, worker_url, "REJECTED"));

  // The page request must be sent only once, since the worker responded with
  // a generated Response.
  EXPECT_EQ(1, GetRequestCount(kPageUrl));
}

// Tests responding with the navigation preload response when the navigation
// occurred after a redirect.
IN_PROC_BROWSER_TEST_F(ServiceWorkerNavigationPreloadTest,
                       RedirectAndRespondWithNavigationPreload) {
  const std::string kPageUrl = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  const char kPage[] =
      "<title></title>\n"
      "<script>document.title = document.location.search;</script>";
  const std::string kScript =
      kEnableNavigationPreloadScript +
      "self.addEventListener('fetch', event => {\n"
      "    if (event.request.url.indexOf('navigation_preload.html') == -1)\n"
      "      return; // For in scope redirection.\n"
      "    event.respondWith(event.preloadResponse);\n"
      "  });";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  RegisterStaticFile(kPageUrl, kPage, "text/html");
  RegisterStaticFile(kWorkerUrl, kScript, "text/javascript");

  // Register redirects to the target URL. The service worker responds to the
  // target URL with the navigation preload response.
  const char kRedirectPageUrl[] = "/redirect";
  const char kInScopeRedirectPageUrl[] = "/service_worker/redirect";
  RegisterKeepSearchRedirect(kRedirectPageUrl, page_url.spec());
  RegisterKeepSearchRedirect(kInScopeRedirectPageUrl, page_url.spec());

  RegisterMonitorRequestHandler();
  StartServerAndNavigateToSetup();
  SetupForNavigationPreloadTest(
      embedded_test_server()->GetURL("/service_worker/"), worker_url);

  const GURL redirect_page_url =
      embedded_test_server()->GetURL(kRedirectPageUrl).Resolve("?1");
  const GURL in_scope_redirect_page_url =
      embedded_test_server()->GetURL(kInScopeRedirectPageUrl).Resolve("?2");
  const GURL cross_origin_redirect_page_url =
      embedded_test_server()->GetURL("a.com", kRedirectPageUrl).Resolve("?3");

  // Navigate to a same-origin, out of scope URL that redirects to the target
  // URL. The navigation preload request should be the single request to the
  // target URL.
  const std::u16string title1 = u"?1";
  TitleWatcher title_watcher1(shell()->web_contents(), title1);
  GURL expected_commit_url1(embedded_test_server()->GetURL(kPageUrl + "?1"));
  EXPECT_TRUE(NavigateToURL(shell(), redirect_page_url, expected_commit_url1));
  EXPECT_EQ(title1, title_watcher1.WaitAndGetTitle());
  EXPECT_EQ(1, GetRequestCount(kPageUrl + "?1"));

  // Navigate to a same-origin, in-scope URL that redirects to the target URL.
  // The navigation preload request should be the single request to the target
  // URL.
  const std::u16string title2 = u"?2";
  TitleWatcher title_watcher2(shell()->web_contents(), title2);
  GURL expected_commit_url2(embedded_test_server()->GetURL(kPageUrl + "?2"));
  EXPECT_TRUE(
      NavigateToURL(shell(), in_scope_redirect_page_url, expected_commit_url2));
  EXPECT_EQ(title2, title_watcher2.WaitAndGetTitle());
  EXPECT_EQ(1, GetRequestCount(kPageUrl + "?2"));

  // Navigate to a cross-origin URL that redirects to the target URL. The
  // navigation preload request should be the single request to the target URL.
  const std::u16string title3 = u"?3";
  TitleWatcher title_watcher3(shell()->web_contents(), title3);
  GURL expected_commit_url3(embedded_test_server()->GetURL(kPageUrl + "?3"));
  EXPECT_TRUE(NavigateToURL(shell(), cross_origin_redirect_page_url,
                            expected_commit_url3));
  EXPECT_EQ(title3, title_watcher3.WaitAndGetTitle());
  EXPECT_EQ(1, GetRequestCount(kPageUrl + "?3"));
}

// Test fixture for testing Service Worker interactions, parameterized by
// whether the RendererSideContentDecoding feature is enabled or disabled.
class ServiceWorkerRendererSideContentDecodingBrowserTest
    : public ServiceWorkerNavigationPreloadTest,
      public ::testing::WithParamInterface<bool> {
 public:
  ServiceWorkerRendererSideContentDecodingBrowserTest() {
    // If the test parameter is true, enable the feature. Otherwise, run with
    // the feature disabled.
    if (GetParam()) {
      features_.InitWithFeatures(
          {network::features::kRendererSideContentDecoding}, {});
    } else {
      features_.InitWithFeatures(
          {}, {network::features::kRendererSideContentDecoding});
    }
  }
  ~ServiceWorkerRendererSideContentDecodingBrowserTest() override = default;

  static std::string DescribeParams(
      const testing::TestParamInfo<ParamType>& info) {
    return info.param ? "FeatureEnabled" : "FeatureDisabled";
  }

 private:
  base::test::ScopedFeatureList features_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    ServiceWorkerRendererSideContentDecodingBrowserTest,
    ::testing::Bool(),
    &ServiceWorkerRendererSideContentDecodingBrowserTest::DescribeParams);

// Tests navigation preload where the preloaded resource is compressed.
// This test verifies that the navigation preload successfully completes and the
// service worker receives the decoded response, regardless of whether
// RendererSideContentDecoding is enabled or disabled. Successful decoding
// should occur either way (just potentially in different processes).
IN_PROC_BROWSER_TEST_P(ServiceWorkerRendererSideContentDecodingBrowserTest,
                       Compressed) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  const char kPage[] = "<title>ERROR</title>Hello world.";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  // Register the page content to be served compressed.
  RegisterCompressedStaticFile(kPageUrl, kPage, "text/html");
  // Register the service worker script (enables navigation preload and tests
  // response).
  RegisterStaticFile(
      kWorkerUrl, kEnableNavigationPreloadScript + kPreloadResponseTestScript,
      "text/javascript");

  // Load the test page, which registers the worker and waits for the preload
  // response. Expect the promise in the worker to be resolved successfully.
  std::optional<base::Value> result = base::JSONReader::Read(
      LoadNavigationPreloadTestPage(page_url, worker_url, "RESOLVED"),
      base::JSON_PARSE_CHROMIUM_EXTENSIONS);

  // Verify the page request was made only once (worker responded, preventing
  // fallback to network).
  EXPECT_EQ(1, GetRequestCount(kPageUrl));
  // Verify the properties of the Response object received by the service worker
  // via navigation preload.
  base::DictValue* dict = result->GetIfDict();
  ASSERT_TRUE(dict);
  EXPECT_EQ("basic", GetString(*dict, "type"));
  EXPECT_EQ(page_url, GURL(GetString(*dict, "url")));
  EXPECT_EQ(200, GetInt(*dict, "status"));
  EXPECT_TRUE(GetBoolean(*dict, "ok"));
  EXPECT_EQ("OK", GetString(*dict, "statusText"));
  EXPECT_TRUE(CheckHeader(*dict, "content-type", "text/html"));
}

// Test fixture specifically for testing Service Worker interactions when
// RendererSideContentDecoding is enabled AND Mojo data pipe creation is forced
// to fail, focusing on error handling scenarios.
class ServiceWorkerRendererSideContentDecodingFailureBrowserTest
    : public ServiceWorkerNavigationPreloadTest {
 public:
  ServiceWorkerRendererSideContentDecodingFailureBrowserTest() {
    // Enable the main feature AND the test-only parameter to force failure.
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{network::features::kRendererSideContentDecoding,
          {{"RendererSideContentDecodingForceMojoFailureForTesting", "true"}}}},
        {});
  }
  ~ServiceWorkerRendererSideContentDecodingFailureBrowserTest() override =
      default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests navigation preload with a compressed HTML response when
// RendererSideContentDecoding is enabled but Mojo data pipe creation is
// forced to fail. Expects the navigation preload request to result in a
// network error within the service worker.
IN_PROC_BROWSER_TEST_F(
    ServiceWorkerRendererSideContentDecodingFailureBrowserTest,
    Compressed) {
  const char kPageUrl[] = "/service_worker/navigation_preload.html";
  const char kWorkerUrl[] = "/service_worker/navigation_preload.js";
  const char kPage[] = "<title>ERROR</title>Hello world.";
  const GURL page_url = embedded_test_server()->GetURL(kPageUrl);
  const GURL worker_url = embedded_test_server()->GetURL(kWorkerUrl);
  // Register the page content to be served compressed.
  RegisterCompressedStaticFile(kPageUrl, kPage, "text/html");
  // Register the service worker script.
  RegisterStaticFile(
      kWorkerUrl, kEnableNavigationPreloadScript + kPreloadResponseTestScript,
      "text/javascript");

  // Load the test page. Expect the navigation preload promise in the service
  // worker to be rejected due to the simulated pipe creation failure, which
  // should propagate as a network error.
  EXPECT_EQ(kNavigationPreloadNetworkError,
            LoadNavigationPreloadTestPage(page_url, worker_url, "REJECTED"));
}

static int CountRenderProcessHosts() {
  return RenderProcessHost::GetCurrentRenderProcessCountForTesting();
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, Registration) {
  StartServerAndNavigateToSetup();
  // Close the only window to be sure we're not re-using its RenderProcessHost.
  shell()->Close();
  EXPECT_EQ(0, CountRenderProcessHosts());

  const char kWorkerUrl[] = "/service_worker/fetch_event.js";
  const char kScope[] = "/service_worker/";

  // Unregistering nothing should return false.
  {
    base::RunLoop run_loop;
    GURL url = embedded_test_server()->GetURL("/");
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(url));
    public_context()->UnregisterServiceWorker(
        embedded_test_server()->GetURL("/"), key,
        base::BindOnce(&ExpectUnregisterResultAndRun,
                       blink::ServiceWorkerStatusCode::kErrorNotFound,
                       run_loop.QuitClosure()));
    run_loop.Run();
  }

  // If we use a worker URL that doesn't exist, registration fails.
  {
    base::RunLoop run_loop;
    blink::mojom::ServiceWorkerRegistrationOptions options(
        embedded_test_server()->GetURL(kScope),
        blink::mojom::ScriptType::kClassic,
        blink::mojom::ServiceWorkerUpdateViaCache::kImports);
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
    public_context()->RegisterServiceWorker(
        embedded_test_server()->GetURL("/does/not/exist"), key, options,
        GlobalRenderFrameHostId(),
        base::BindOnce(&ExpectRegisterResultAndRun,
                       blink::ServiceWorkerStatusCode::kErrorNetwork,
                       run_loop.QuitClosure()));
    run_loop.Run();
  }
  EXPECT_EQ(0, CountRenderProcessHosts());

  // Register returns when the promise would be resolved.
  {
    base::RunLoop run_loop;
    blink::mojom::ServiceWorkerRegistrationOptions options(
        embedded_test_server()->GetURL(kScope),
        blink::mojom::ScriptType::kClassic,
        blink::mojom::ServiceWorkerUpdateViaCache::kImports);
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
    public_context()->RegisterServiceWorker(
        embedded_test_server()->GetURL(kWorkerUrl), key, options,
        GlobalRenderFrameHostId(),
        base::BindOnce(&ExpectRegisterResultAndRun,
                       blink::ServiceWorkerStatusCode::kOk,
                       run_loop.QuitClosure()));
    run_loop.Run();
  }
  EXPECT_EQ(1, CountRenderProcessHosts());

  // Registering again should succeed, although the algo still
  // might not be complete.
  {
    base::RunLoop run_loop;
    blink::mojom::ServiceWorkerRegistrationOptions options(
        embedded_test_server()->GetURL(kScope),
        blink::mojom::ScriptType::kClassic,
        blink::mojom::ServiceWorkerUpdateViaCache::kImports);
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
    public_context()->RegisterServiceWorker(
        embedded_test_server()->GetURL(kWorkerUrl), key, options,
        GlobalRenderFrameHostId(),
        base::BindOnce(&ExpectRegisterResultAndRun,
                       blink::ServiceWorkerStatusCode::kOk,
                       run_loop.QuitClosure()));
    run_loop.Run();
  }

  // The registration algo might not be far enough along to have
  // stored the registration data, so it may not be findable
  // at this point.

  // Unregistering something should return true.
  {
    base::RunLoop run_loop;
    GURL url = embedded_test_server()->GetURL(kScope);
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(url));
    public_context()->UnregisterServiceWorker(
        url, key,
        base::BindOnce(&ExpectUnregisterResultAndRun,
                       blink::ServiceWorkerStatusCode::kOk,
                       run_loop.QuitClosure()));
    run_loop.Run();
  }
  EXPECT_GE(1, CountRenderProcessHosts()) << "Unregistering doesn't stop the "
                                             "workers eagerly, so their RPHs "
                                             "can still be running.";

  // Should not be able to find it.
  EXPECT_EQ(FindRegistration(
                embedded_test_server()->GetURL("/service_worker/empty.html")),
            blink::ServiceWorkerStatusCode::kErrorNotFound);
}

enum class ServiceWorkerScriptImportType { kImportScripts, kStaticImport };

struct ServiceWorkerScriptChecksumInfo {
  GURL script_url;
  std::string sha256_checksum;
  std::string updated_sha256_checksum;
};

class ServiceWorkerSha256ScriptChecksumBrowserTest
    : public ServiceWorkerBrowserTest,
      public testing::WithParamInterface<
          std::tuple<ServiceWorkerScriptImportType, bool, bool, bool>> {
 public:
  ServiceWorkerSha256ScriptChecksumBrowserTest() {
    if (IsCompressed()) {
      scoped_feature_list_.InitWithFeatures(
          {network::features::kRendererSideContentDecoding}, {});
    }
  }
  void SetUpOnMainThread() override {
    ServiceWorkerBrowserTest::SetUpOnMainThread();
    // Set a custom request handler for Sha256ScriptChecksum test.
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&ServiceWorkerSha256ScriptChecksumBrowserTest::
                                HandleRequestForSha256ScriptChecksumTest,
                            base::Unretained(this)));
  }

  ServiceWorkerScriptChecksumInfo GetMainScript() {
    switch (ScriptImportType()) {
      case ServiceWorkerScriptImportType::kImportScripts:
        return ServiceWorkerScriptChecksumInfo{
            /*script_url=*/embedded_test_server()->GetURL(
                "/service_worker/import-scripts.js"),
            /*sha256_checksum=*/
            "959CEA1003BF6A06F745F232016C305D1916F90F3266D2BBA708904BB2008A4E",
            /*updated_sha256_checksum=*/
            "2AF06211016CC22679C87ADAEDB463CC5FCEA22FC045D30529A9246C52CB1647"};
      case ServiceWorkerScriptImportType::kStaticImport:
        return ServiceWorkerScriptChecksumInfo{
            /*script_url=*/embedded_test_server()->GetURL(
                "/service_worker/static-import.js"),
            /*sha256_checksum=*/
            "8CB1783CB9FB030FA8DB2F3C6B59728146F8AEF6CBF1754DB5CA1B48B482ACF6",
            /*updated_sha256_checksum=*/
            "FDEB1854E767FFCDC5F07BCBCAAEB4A6C36F136A9EAB9DC71E087FECA76AE267"};
    }
  }

  ServiceWorkerScriptChecksumInfo GetImportedScript() {
    switch (ScriptImportType()) {
      case ServiceWorkerScriptImportType::kImportScripts:
        return ServiceWorkerScriptChecksumInfo{
            /*script_url=*/embedded_test_server()->GetURL(
                "/service_worker/imported-by-import-scripts.js"),
            /*sha256_checksum=*/
            "4DE6400BEABB272D7FB0180E59F997808056978FEF5CD5B1A74D6ED83B43136C",
            /*updated_sha256_checksum=*/
            "F1630A5236D9DF2243943398C209CE00A0FB75360AEF463E798742B7F73FA17B"};
      case ServiceWorkerScriptImportType::kStaticImport:
        return ServiceWorkerScriptChecksumInfo{
            /*script_url=*/embedded_test_server()->GetURL(
                "/service_worker/imported-by-static-import.js"),
            /*sha256_checksum=*/
            "CD6B3DE93DD4BB48243940705156EB3938A737BE494C59F1904EF19D06A06AC3",
            /*updated_sha256_checksum=*/
            "87488A632AA5065D1AB196EDE8681090BB4F9F8727075E6FE464F7ED63E2561B"};
    }
  }

  std::string GetExpectedAggregatedSha256ScriptChecksum(
      bool before_script_update) {
    switch (ScriptImportType()) {
      case ServiceWorkerScriptImportType::kImportScripts:
        if (before_script_update) {
          return "B80961F1D38367CA45F57571740EA2ED4C0972BFEF1CF3A01A2B3BD93CED6"
                 "C98";
        }
        if (IsMainScriptChanged() && IsImportedScriptChanged()) {
          return "8555E49C806BD38482D2A7FDC85735D6AE5C371BBE5A7260193F85499A393"
                 "064";
        } else if (IsMainScriptChanged() && !IsImportedScriptChanged()) {
          return "0B406A99B993938713E07AAE4AF9C2C3BB8837819C4D972097C6291C19355"
                 "B44";
        } else if (!IsMainScriptChanged() && IsImportedScriptChanged()) {
          return "03DCAF85CA3E2B73158B9C43FAC7086BAA6AE9B83B503E389F4323660F58D"
                 "D09";
        }
        NOTREACHED();
      case ServiceWorkerScriptImportType::kStaticImport:
        if (before_script_update) {
          return "0ACE52F5894454C80C36A4C6D49F0B33DC177A69AE79F785C008FE63BDECB"
                 "385";
        }
        if (IsMainScriptChanged() && IsImportedScriptChanged()) {
          return "A929D91AD2BEBCE571ECDE1E5C2289A06F4C603A9BB8CD04720A8120012BE"
                 "331";
        } else if (IsMainScriptChanged() && !IsImportedScriptChanged()) {
          return "D58555C45E466DD977C8D9F24D633D629DBE35BE79A0B5BBF3BA5D3D50D48"
                 "BD3";
        } else if (!IsMainScriptChanged() && IsImportedScriptChanged()) {
          return "3E6C3E5F3C40F87B69D1913FD7201760BD3C8824026837D4BFB4828811F60"
                 "3D7";
        }
        NOTREACHED();
    }
  }

  ServiceWorkerScriptImportType ScriptImportType() {
    return std::get<0>(GetParam());
  }
  bool IsMainScriptChanged() { return std::get<1>(GetParam()); }
  bool IsImportedScriptChanged() { return std::get<2>(GetParam()); }
  bool IsCompressed() { return std::get<3>(GetParam()); }

 private:
  std::unique_ptr<net::test_server::HttpResponse>
  HandleRequestForSha256ScriptChecksumTest(
      const net::test_server::HttpRequest& request) {
    const GURL absolute_url =
        embedded_test_server()->GetURL(request.relative_url);

    std::string updated_content;

    if (absolute_url == GetMainScript().script_url) {
      switch (ScriptImportType()) {
        case ServiceWorkerScriptImportType::kImportScripts:
          updated_content = "importScripts('imported-by-import-scripts.js');";
          break;
        case ServiceWorkerScriptImportType::kStaticImport:
          updated_content =
              "import * as module from './imported-by-static-import.js';";
          break;
      }
      // Add a counter to the response content that is different every request
      // to the script so that a service worker will detect it as a script
      // update, and for the check if the sha256 checksum is updated or not.
      // Increment the counter only when we should update the script.
      updated_content +=
          " var counter = " +
          base::NumberToString(request_counter_for_main_script_) + ";";
      if (IsMainScriptChanged()) {
        request_counter_for_main_script_++;
      }
    }
    if (absolute_url == GetImportedScript().script_url) {
      switch (ScriptImportType()) {
        case ServiceWorkerScriptImportType::kImportScripts:
          updated_content = "var imported_by_import_scripts;";
          break;
        case ServiceWorkerScriptImportType::kStaticImport:
          updated_content = "var imported_by_static_import;";
          break;
      }
      updated_content +=
          "var counter = " +
          base::NumberToString(request_counter_for_imported_script_) + ";";
      if (IsImportedScriptChanged()) {
        request_counter_for_imported_script_++;
      }
    }

    if (updated_content.empty()) {
      return nullptr;
    }

    auto http_response =
        std::make_unique<net::test_server::BasicHttpResponse>();
    http_response->set_code(net::HTTP_OK);
    if (IsCompressed()) {
      auto compressed = net::CompressGzip(updated_content);
      http_response->set_content(base::as_string_view(compressed));
      http_response->AddCustomHeader("Content-Encoding", "gzip");
    } else {
      http_response->set_content(updated_content);
    }
    http_response->set_content_type("text/javascript");
    http_response->AddCustomHeader("Service-Worker-Allowed", "/");

    return http_response;
  }

  int64_t request_counter_for_main_script_ = 0;
  int64_t request_counter_for_imported_script_ = 0;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(ServiceWorkerSha256ScriptChecksumBrowserTest,
                       Sha256ScriptChecksum) {
  StartServerAndNavigateToSetup();

  const ServiceWorkerScriptChecksumInfo main_script = GetMainScript();
  const ServiceWorkerScriptChecksumInfo imported_script = GetImportedScript();

  // Start the ServiceWorker.
  WorkerRunningStatusObserver observer1(public_context());
  const GURL create_service_worker_url(embedded_test_server()->GetURL(
      "/service_worker/create_service_worker.html"));
  EXPECT_TRUE(NavigateToURL(shell(), create_service_worker_url));

  std::string js_script;
  switch (ScriptImportType()) {
    case ServiceWorkerScriptImportType::kImportScripts:
      js_script = "register('" + main_script.script_url.spec() + "')";
      break;
    case ServiceWorkerScriptImportType::kStaticImport:
      js_script =
          "register('" + main_script.script_url.spec() + "', null, 'module')";
      break;
  }
  EXPECT_EQ("DONE",
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(), js_script));

  observer1.WaitUntilRunning();
  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer1.version_id());
  EXPECT_EQ(version->script_url(), main_script.script_url);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  // Validate checksums for each script, and ServiceWorkerVersion's one.
  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr> resources =
      version->script_cache_map()->GetResources();
  std::set<std::string> expected_checksums{main_script.sha256_checksum,
                                           imported_script.sha256_checksum};
  EXPECT_EQ(expected_checksums.size(), resources.size());
  for (auto& resource : resources) {
    EXPECT_TRUE(expected_checksums.find(resource->sha256_checksum.value()) !=
                expected_checksums.end());
  }
  EXPECT_EQ(
      GetExpectedAggregatedSha256ScriptChecksum(/*before_script_update=*/true),
      version->sha256_script_checksum());

  // Update the ServiceWorker. This test is only needed for the when either main
  // or imported script has changes.
  if (!IsMainScriptChanged() && !IsImportedScriptChanged()) {
    return;
  }

  ReloadBlockUntilNavigationsComplete(shell(), 1);
  EXPECT_EQ("DONE",
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(), js_script));
  WorkerRunningStatusObserver observer2(public_context());
  const GURL scope(embedded_test_server()->GetURL("/service_worker"));
  wrapper()->SkipWaitingWorker(
      scope, blink::StorageKey::CreateFirstParty(url::Origin::Create(scope)));
  observer2.WaitUntilRunning();

  scoped_refptr<ServiceWorkerVersion> updated_version =
      wrapper()->GetLiveVersion(observer2.version_id());
  EXPECT_EQ(updated_version->script_url(), main_script.script_url);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning,
            updated_version->running_status());

  // Validate updated checksums for each script, and ServiceWorkerVersion's one.
  std::vector<storage::mojom::ServiceWorkerResourceRecordPtr>
      updated_resources = updated_version->script_cache_map()->GetResources();

  std::set<std::string> updated_expected_checksums{
      IsMainScriptChanged() ? main_script.updated_sha256_checksum
                            : main_script.sha256_checksum,
      IsImportedScriptChanged() ? imported_script.updated_sha256_checksum
                                : imported_script.sha256_checksum};
  EXPECT_EQ(updated_expected_checksums.size(), updated_resources.size());
  for (auto& resource : updated_resources) {
    EXPECT_TRUE(
        updated_expected_checksums.find(resource->sha256_checksum.value()) !=
        updated_expected_checksums.end());
  }
  EXPECT_EQ(
      GetExpectedAggregatedSha256ScriptChecksum(/*before_script_update=*/false),
      updated_version->sha256_script_checksum());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerSha256ScriptChecksumBrowserTest,
    testing::Combine(
        testing::Values(ServiceWorkerScriptImportType::kImportScripts,
                        ServiceWorkerScriptImportType::kStaticImport),
        testing::Bool(),
        testing::Bool(),
        testing::Bool()));

namespace {

// Runs CacheStorage::Match for `url` and returns the size of the cache metadata
// for the response, in bytes. Returns 0 if there's no cached metadata in
// response.
size_t GetCacheStorageCachedMetadataSize(
    storage::mojom::CacheStorageControl* cache_storage_control,
    const GURL& origin,
    const std::string& cache_name,
    const GURL& url) {
  mojo::Remote<blink::mojom::CacheStorage> cache_storage;
  network::CrossOriginEmbedderPolicy cross_origin_embedder_policy;
  network::DocumentIsolationPolicy document_isolation_policy;
  cache_storage_control->AddReceiver(
      cross_origin_embedder_policy, mojo::NullRemote(),
      document_isolation_policy, mojo::NullRemote(),
      storage::BucketLocator::ForDefaultBucket(
          blink::StorageKey::CreateFirstParty(url::Origin::Create(origin))),
      storage::mojom::CacheStorageOwner::kCacheAPI,
      cache_storage.BindNewPipeAndPassReceiver());

  base::test::TestFuture<blink::mojom::CacheStorage::OpenResult> open_future;
  cache_storage->Open(base::UTF8ToUTF16(cache_name), /*trace_id=*/0,
                      open_future.GetCallback());
  blink::mojom::CacheStorage::OpenResult open_result = open_future.Take();
  CHECK(open_result.has_value());

  blink::mojom::FetchAPIRequestPtr scoped_request =
      blink::mojom::FetchAPIRequest::New();
  scoped_request->url = url;

  mojo::AssociatedRemote<blink::mojom::CacheStorageCache> cache_storage_cache(
      std::move(open_result.value()));
  base::test::TestFuture<blink::mojom::CacheStorage::MatchResult> match_future;
  cache_storage_cache->Match(std::move(scoped_request),
                             blink::mojom::CacheQueryOptions::New(),
                             /*in_related_fetch_event=*/false,
                             /*in_range_fetch_event=*/false, /*trace_id=*/0,
                             match_future.GetCallback());
  blink::mojom::CacheStorage::MatchResult match_result = match_future.Take();
  if (!match_result.has_value()) {
    EXPECT_EQ(match_result.error(), CacheStorageError::kErrorNotFound);
    return 0;
  }
  CHECK(match_result.value()->is_response());

  const blink::mojom::FetchAPIResponsePtr& response =
      match_result.value()->get_response();
  if (!response->cached_metadata) {
    return 0;
  }
  mojo::Remote<blink::mojom::Blob> metadata_blob(
      std::move(response->cached_metadata->blob));
  return storage::BlobToString(metadata_blob.get()).size();
}

}  // namespace

class ServiceWorkerV8CodeCacheForCacheStorageTest
    : public ServiceWorkerBrowserTest {
 public:
  ServiceWorkerV8CodeCacheForCacheStorageTest() {
    feature_list_.InitAndEnableFeature(
        blink::features::kServiceWorkerCodeCache);
  }

  ServiceWorkerV8CodeCacheForCacheStorageTest(
      const ServiceWorkerV8CodeCacheForCacheStorageTest&) = delete;
  ServiceWorkerV8CodeCacheForCacheStorageTest& operator=(
      const ServiceWorkerV8CodeCacheForCacheStorageTest&) = delete;

  ~ServiceWorkerV8CodeCacheForCacheStorageTest() override = default;

  void SetUpOnMainThread() override {
    ServiceWorkerBrowserTest::SetUpOnMainThread();
    StartServerAndNavigateToSetup();
  }

 protected:
  virtual std::string GetWorkerURL() { return kWorkerUrl; }

  void RegisterAndActivateServiceWorker(
      const std::string& scope_path = kPageUrl) {
    WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);
    blink::mojom::ServiceWorkerRegistrationOptions options(
        embedded_test_server()->GetURL(scope_path),
        blink::mojom::ScriptType::kClassic,
        blink::mojom::ServiceWorkerUpdateViaCache::kImports);
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
    public_context()->RegisterServiceWorker(
        embedded_test_server()->GetURL(GetWorkerURL()), key, options,
        GlobalRenderFrameHostId(),
        base::BindOnce(&ExpectRegisterResultAndRun,
                       blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
    observer.Wait();
  }

  void NavigateToTestPageWithoutWaiting() {
    EXPECT_TRUE(
        NavigateToURL(shell(), embedded_test_server()->GetURL(kPageUrl)));
  }

  void NavigateToTestPage() {
    const std::u16string title = u"Title was changed by the script.";
    TitleWatcher title_watcher(shell()->web_contents(), title);
    NavigateToTestPageWithoutWaiting();
    EXPECT_EQ(title, title_watcher.WaitAndGetTitle());
  }

  void WaitUntilCachedMetadataSizeIs(size_t expected_size) {
    while (true) {
      if (GetCachedMetadataSize() == expected_size) {
        return;
      }
    }
  }

  void WaitUntilCachedMetadataSizeIsBiggerThan(size_t minimum_size) {
    while (true) {
      if (GetCachedMetadataSize() > minimum_size) {
        return;
      }
    }
  }

  size_t GetCachedMetadataSize() {
    StoragePartition* partition = shell()
                                      ->web_contents()
                                      ->GetBrowserContext()
                                      ->GetDefaultStoragePartition();
    return GetCacheStorageCachedMetadataSize(
        partition->GetCacheStorageControl(), embedded_test_server()->base_url(),
        std::string("cache_name"), embedded_test_server()->GetURL(kScriptUrl));
  }

 private:
  static const char kPageUrl[];
  static const char kWorkerUrl[];
  static const char kScriptUrl[];

  base::test::ScopedFeatureList feature_list_;
};

const char ServiceWorkerV8CodeCacheForCacheStorageTest::kPageUrl[] =
    "/service_worker/v8_cache_test.html";
const char ServiceWorkerV8CodeCacheForCacheStorageTest::kWorkerUrl[] =
    "/service_worker/fetch_event_response_via_cache.js";
const char ServiceWorkerV8CodeCacheForCacheStorageTest::kScriptUrl[] =
    "/service_worker/v8_cache_test.js";

IN_PROC_BROWSER_TEST_F(ServiceWorkerV8CodeCacheForCacheStorageTest,
                       V8CacheOnCacheStorage) {
  RegisterAndActivateServiceWorker();

  // First load: fetch_event_response_via_cache.js returns |cloned_response|.
  // The V8 code cache should not be stored in CacheStorage.
  NavigateToTestPage();
  WaitUntilCachedMetadataSizeIs(0);

  // Second load: The V8 code cache should be stored in CacheStorage.
  NavigateToTestPage();
#if BUILDFLAG(IS_FUCHSIA) && defined(__OPTIMIZE_SIZE__)
  // V8 code caching for CacheStorage is explicitly disabled on Fuchsia
  // size-optimized builds to save storage space.
  WaitUntilCachedMetadataSizeIs(0);
#else
  // It must have size greater than 16 bytes.
  WaitUntilCachedMetadataSizeIsBiggerThan(kV8CacheTimeStampDataSize);
#endif

  // Third load: The V8 code cache stored in CacheStorage should be consumed.
  NavigateToTestPage();
}

class ServiceWorkerV8CodeCacheForCacheStorageClonedResponseTest
    : public ServiceWorkerV8CodeCacheForCacheStorageTest {
 public:
  std::string GetWorkerURL() override {
    return "/service_worker/fetch_event_response_via_cache.js?clone";
  }
};

IN_PROC_BROWSER_TEST_F(
    ServiceWorkerV8CodeCacheForCacheStorageClonedResponseTest,
    V8CacheOnCacheStorage) {
  RegisterAndActivateServiceWorker();

  // First load: fetch_event_response_via_cache.js puts the response into
  // CacheStorage and returns |cloned_response| from network fetch.
  // The V8 code cache should not be stored in CacheStorage yet.
  NavigateToTestPage();
  WaitUntilCachedMetadataSizeIs(0);

  // Second load: fetch_event_response_via_cache.js?clone returns
  // |response.clone()| from CacheStorage. The V8 code cache should be stored in
  // CacheStorage even when the cached Response is cloned before respondWith().
  NavigateToTestPage();
#if BUILDFLAG(IS_FUCHSIA) && defined(__OPTIMIZE_SIZE__)
  // V8 code caching for CacheStorage is explicitly disabled on Fuchsia
  // size-optimized builds to save storage space.
  WaitUntilCachedMetadataSizeIs(0);
#else
  // It must have size greater than 16 bytes.
  WaitUntilCachedMetadataSizeIsBiggerThan(kV8CacheTimeStampDataSize);
#endif

  // Third load: The V8 code cache stored in CacheStorage should be consumed.
  NavigateToTestPage();
}

class ServiceWorkerV8CodeCacheForCacheStorageNoneTest
    : public ServiceWorkerV8CodeCacheForCacheStorageTest {
 public:
  ServiceWorkerV8CodeCacheForCacheStorageNoneTest() = default;

  ServiceWorkerV8CodeCacheForCacheStorageNoneTest(
      const ServiceWorkerV8CodeCacheForCacheStorageNoneTest&) = delete;
  ServiceWorkerV8CodeCacheForCacheStorageNoneTest& operator=(
      const ServiceWorkerV8CodeCacheForCacheStorageNoneTest&) = delete;

  ~ServiceWorkerV8CodeCacheForCacheStorageNoneTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(switches::kV8CacheOptions, "none");
  }
};

IN_PROC_BROWSER_TEST_F(ServiceWorkerV8CodeCacheForCacheStorageNoneTest,
                       V8CacheOnCacheStorage) {
  RegisterAndActivateServiceWorker();

  // First load.
  NavigateToTestPage();
  WaitUntilCachedMetadataSizeIs(0);

  // Second load: The V8 code cache must not be stored even after the second
  // load when --v8-cache-options=none is set.
  NavigateToTestPage();
  WaitUntilCachedMetadataSizeIs(0);
}

namespace {

class CacheStorageControlForBadOrigin
    : public storage::mojom::CacheStorageControl {
 public:
  void AddReceiver(
      const network::CrossOriginEmbedderPolicy& cross_origin_embedder_policy,
      mojo::PendingRemote<network::mojom::CrossOriginEmbedderPolicyReporter>
          coep_reporter_remote,
      const network::DocumentIsolationPolicy& document_isolation_policy,
      mojo::PendingRemote<network::mojom::DocumentIsolationPolicyReporter>
          dip_reporter_remote,
      const storage::BucketLocator& bucket,
      storage::mojom::CacheStorageOwner owner,
      mojo::PendingReceiver<blink::mojom::CacheStorage> receiver) override {
    // The CodeCacheHostImpl should not try to add a receiver if the StorageKey
    // is bad.
    NOTREACHED();
  }
  void AddObserver(mojo::PendingRemote<storage::mojom::CacheStorageObserver>
                       observer) override {
    NOTREACHED();
  }
  void ApplyPolicyUpdates(std::vector<storage::mojom::StoragePolicyUpdatePtr>
                              policy_updates) override {
    NOTREACHED();
  }
};

}  // namespace

class ServiceWorkerCacheStorageFullCodeCacheFromInstallEventTest
    : public ServiceWorkerV8CodeCacheForCacheStorageTest {
 public:
  std::string GetWorkerURL() override {
    return "/service_worker/install_event_caches_script.js";
  }
};

IN_PROC_BROWSER_TEST_F(
    ServiceWorkerCacheStorageFullCodeCacheFromInstallEventTest,
    FullCodeCacheGenerated) {
  RegisterAndActivateServiceWorker();
  // The full code cache should have been generated when the script was
  // stored in the install event.
  WaitUntilCachedMetadataSizeIsBiggerThan(kV8CacheTimeStampDataSize);
}

IN_PROC_BROWSER_TEST_F(
    ServiceWorkerCacheStorageFullCodeCacheFromInstallEventTest,
    FullCodeCacheConsumed) {
  RegisterAndActivateServiceWorker();
  // The full code cache should have been generated when the script was
  // stored in the install event.
  WaitUntilCachedMetadataSizeIsBiggerThan(kV8CacheTimeStampDataSize);
  const size_t initial_side_data_size = GetCachedMetadataSize();

  // Navigating to the page consumes the code cache from CacheStorage with hash
  // verification. Verify that the code cache metadata is recorded as hit
  // (`GetMetadataType::kCodeCache = 5`) and that the side data in CacheStorage
  // is neither evicted nor overwritten with a timestamp.
  base::HistogramTester histogram_tester;
  NavigateToTestPage();
  FetchHistogramsFromChildProcesses();
  EXPECT_GE(histogram_tester.GetBucketCount(
                "WebCore.Scripts.V8CodeCacheMetadata.Get", /*kCodeCache=*/5),
            1);
  histogram_tester.ExpectBucketCount("WebCore.Scripts.V8CodeCacheMetadata.Get",
                                     /*kNone=*/0, 0);
  EXPECT_EQ(initial_side_data_size, GetCachedMetadataSize());
}

class ServiceWorkerCacheStorageFullCodeCacheFromInstallEventDisabledByHintTest
    : public ServiceWorkerV8CodeCacheForCacheStorageTest {
 public:
  ServiceWorkerCacheStorageFullCodeCacheFromInstallEventDisabledByHintTest() {}

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(switches::kEnableBlinkFeatures,
                                    "CacheStorageCodeCacheHint");
  }

  std::string GetWorkerURL() override {
    return "/service_worker/install_event_caches_script_with_hint.js";
  }
};

IN_PROC_BROWSER_TEST_F(
    ServiceWorkerCacheStorageFullCodeCacheFromInstallEventDisabledByHintTest,
    FullCodeCacheNotGenerated) {
  RegisterAndActivateServiceWorker();
  // The full code cache should not be generated when the script was
  // stored in the install event and the header hint disables code cache.
  WaitUntilCachedMetadataSizeIs(0);
}

class ServiceWorkerCacheStorageFullCodeCacheFromInstallEventOpaqueResponseTest
    : public ServiceWorkerV8CodeCacheForCacheStorageTest {
 public:
  ServiceWorkerCacheStorageFullCodeCacheFromInstallEventOpaqueResponseTest() {}

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ServiceWorkerV8CodeCacheForCacheStorageTest::SetUpOnMainThread();
  }

  std::string GetWorkerURL() override {
    GURL cross_origin_script = embedded_test_server()->GetURL(
        "bar.com", "/service_worker/v8_cache_test.js");
    return "/service_worker/"
           "install_event_caches_no_cors_script.js?script_url=" +
           cross_origin_script.spec();
  }
};

IN_PROC_BROWSER_TEST_F(
    ServiceWorkerCacheStorageFullCodeCacheFromInstallEventOpaqueResponseTest,
    FullCodeCacheGenerated) {
  RegisterAndActivateServiceWorker();
  // The full code cache should not be generated when the script is an opaque
  // response.
  WaitUntilCachedMetadataSizeIs(0);
}

namespace {

class TestDedicatedWorkerFactoryClient
    : public blink::mojom::DedicatedWorkerHostFactoryClient {
 public:
  TestDedicatedWorkerFactoryClient() = default;
  ~TestDedicatedWorkerFactoryClient() override = default;

  mojo::PendingRemote<blink::mojom::DedicatedWorkerHostFactoryClient>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void WaitUntilFinished() { run_loop_.Run(); }

  bool load_started() const { return load_started_; }
  bool load_failed() const { return load_failed_; }
  bool has_side_data_writer() const { return has_side_data_writer_; }
  bool has_service_worker_container() const {
    return has_service_worker_container_;
  }
  bool has_controller() const { return has_controller_; }

  // blink::mojom::DedicatedWorkerHostFactoryClient:
  void OnWorkerHostCreated(
      mojo::PendingRemote<blink::mojom::BrowserInterfaceBroker>
          browser_interface_broker,
      mojo::PendingRemote<blink::mojom::DedicatedWorkerHost> host,
      const url::Origin& origin,
      const blink::DevToolsWorkerToken& devtools_worker_token) override {
    browser_interface_broker_ = std::move(browser_interface_broker);
    host_ = std::move(host);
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
    load_started_ = true;
    has_service_worker_container_ = !service_worker_container_info.is_null();
    has_controller_ =
        controller_info && controller_info->remote_controller.is_valid();
    if (main_script_load_params && main_script_load_params->response_head) {
      has_side_data_writer_ = main_script_load_params->response_head
                                  ->cache_storage_side_data_writer.is_valid();
    }
    run_loop_.Quit();
  }

  void OnScriptLoadStartFailed() override {
    load_failed_ = true;
    run_loop_.Quit();
  }

 private:
  base::RunLoop run_loop_;
  bool load_started_ = false;
  bool load_failed_ = false;
  bool has_side_data_writer_ = false;
  bool has_service_worker_container_ = false;
  bool has_controller_ = false;
  mojo::PendingRemote<blink::mojom::BrowserInterfaceBroker>
      browser_interface_broker_;
  mojo::PendingRemote<blink::mojom::DedicatedWorkerHost> host_;
  mojo::Receiver<blink::mojom::DedicatedWorkerHostFactoryClient> receiver_{
      this};
};

}  // namespace

// Regression test for crbug.com/578670204: Verify that a sandboxed iframe
// (locked to an opaque origin without access to the parent's origin data)
// cannot obtain a `CacheStorageSideDataWriter` capability for a same-site
// ServiceWorker's CacheStorage entry by requesting a dedicated worker script
// load via `DedicatedWorkerHostFactory`.
IN_PROC_BROWSER_TEST_F(
    ServiceWorkerV8CodeCacheForCacheStorageTest,
    SandboxedFrameWorkerScriptNotInterceptedByServiceWorker) {
  RegisterAndActivateServiceWorker("/service_worker/");

  // Populate CacheStorage by navigating to the test page once.
  NavigateToTestPage();

  const GURL script_url =
      embedded_test_server()->GetURL("/service_worker/v8_cache_test.js");
  auto* main_rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());

  auto start_worker_load =
      [&](RenderFrameHostImpl* rfh, TestDedicatedWorkerFactoryClient& client,
          mojo::Remote<blink::mojom::DedicatedWorkerHostFactory>& factory) {
        rfh->CreateDedicatedWorkerHostFactory(
            factory.BindNewPipeAndPassReceiver());
        auto settings = blink::mojom::FetchClientSettingsObject::New();
        settings->policy_container_policies =
            blink::mojom::PolicyContainerPolicies::New();
        settings->outgoing_referrer = rfh->GetLastCommittedURL();
        factory->CreateWorkerHostAndStartScriptLoad(
            blink::DedicatedWorkerToken(), script_url,
            network::mojom::CredentialsMode::kSameOrigin, std::move(settings),
            mojo::NullRemote(), client.BindNewPipeAndPassRemote(),
            /*allow_parameter=*/{});
        client.WaitUntilFinished();
      };

  // 1. Verify that a normal (unsandboxed) same-origin frame receives a valid
  // `cache_storage_side_data_writer` when loading the cached script as a
  // dedicated worker.
  {
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    TestDedicatedWorkerFactoryClient client;
    start_worker_load(main_rfh, client, factory);
    EXPECT_TRUE(client.load_started());
    EXPECT_FALSE(client.load_failed());
    EXPECT_TRUE(client.has_service_worker_container());
    EXPECT_TRUE(client.has_side_data_writer());
  }

  // 2. Create a sandboxed iframe (`sandbox="allow-scripts"`, without
  // `allow-same-origin`).
  ASSERT_TRUE(ExecJs(main_rfh, R"(
    new Promise(resolve => {
      const f = document.createElement('iframe');
      f.sandbox = 'allow-scripts';
      f.src = '/service_worker/blank.html';
      f.onload = resolve;
      document.body.appendChild(f);
    });
  )"));
  ASSERT_EQ(1u, main_rfh->child_count());
  RenderFrameHostImpl* sandboxed_rfh =
      main_rfh->child_at(0)->current_frame_host();
  ASSERT_TRUE(sandboxed_rfh);
  EXPECT_TRUE(sandboxed_rfh->GetLastCommittedOrigin().opaque());

  // Simulate a compromised sandboxed renderer requesting a dedicated worker
  // script load for `script_url` (which is cached in the parent origin's
  // CacheStorage and intercepted by the ServiceWorker if allowed).
  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> sandboxed_factory;
  TestDedicatedWorkerFactoryClient sandboxed_client;
  start_worker_load(sandboxed_rfh, sandboxed_client, sandboxed_factory);

  // Without ServiceWorker interception the same-origin-mode fetch from the
  // opaque origin fails in the network service, so the sandboxed frame never
  // receives a ServiceWorker container or a `CacheStorageSideDataWriter`.
  EXPECT_FALSE(sandboxed_client.load_started());
  EXPECT_TRUE(sandboxed_client.load_failed());
}

class ServiceWorkerV8CodeCacheCrossOriginWorkerTest
    : public ServiceWorkerV8CodeCacheForCacheStorageTest {
 public:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ServiceWorkerV8CodeCacheForCacheStorageTest::SetUpOnMainThread();
  }
};

// Verify that a frame on a same-site sibling origin (`b.a.test`) cannot
// intercept or receive ServiceWorker capabilities or cached responses from an
// origin-isolated sibling origin (`a.a.test`) via direct dedicated worker
// script loads or HTTP / ServiceWorker 302 redirects, while same-origin
// redirects and `data:` workers continue to succeed.
IN_PROC_BROWSER_TEST_F(ServiceWorkerV8CodeCacheCrossOriginWorkerTest,
                       CrossOriginWorkerScriptNotInterceptedByServiceWorker) {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
  https_server.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        const auto host_it = request.headers.find("Host");
        const std::string host =
            host_it != request.headers.end() ? host_it->second : std::string();
        const bool is_isolated_origin = base::StartsWith(host, "a.a.test");

        auto add_isolation_headers =
            [&](net::test_server::BasicHttpResponse& response) {
              if (is_isolated_origin) {
                response.AddCustomHeader("Cross-Origin-Opener-Policy",
                                         "same-origin");
                response.AddCustomHeader("Cross-Origin-Embedder-Policy",
                                         "require-corp");
                response.AddCustomHeader("Origin-Agent-Cluster", "?1");
                response.AddCustomHeader("Cross-Origin-Resource-Policy",
                                         "same-origin");
              }
            };

        if (request.relative_url == "/isolated/page.html" ||
            request.relative_url == "/sibling/page.html") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/html");
          response->set_content("<!doctype html><title>ready</title>");
          add_isolation_headers(*response);
          return response;
        }
        if (request.relative_url == "/isolated/sw.js") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/javascript");
          response->set_content(R"(
            const CACHE = 'app-v1';
            let interceptedCount = 0;
            self.addEventListener('install', e => {
              e.waitUntil(
                  caches.open(CACHE)
                      .then(c => c.addAll(['/isolated/cached_worker.js']))
                      .then(() => self.skipWaiting()));
            });
            self.addEventListener('activate', e => {
              e.waitUntil(self.clients.claim());
            });
            self.addEventListener('fetch', e => {
              if (new URL(e.request.url).pathname === '/isolated/count') {
                e.respondWith(new Response(String(interceptedCount)));
                return;
              }
              interceptedCount++;
              e.respondWith(
                  caches.match(e.request).then(r => r || fetch(e.request)));
            });
          )");
          add_isolation_headers(*response);
          return response;
        }
        if (request.relative_url == "/isolated/cached_worker.js") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/javascript");
          response->set_content("self.postMessage('ok');");
          add_isolation_headers(*response);
          return response;
        }
        if (request.relative_url == "/sibling/local_worker.js") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/javascript");
          response->set_content(R"(
            if ('postMessage' in self) {
              self.postMessage('same_origin_ok');
            }
            self.onconnect = e => e.ports[0].postMessage('same_origin_ok');
          )");
          return response;
        }
        if (base::StartsWith(request.relative_url, "/sibling/sw.js")) {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/javascript");
          response->set_content(R"(
            const target = new URL(location.href).searchParams.get('target');
            self.addEventListener('install', () => self.skipWaiting());
            self.addEventListener('activate', e => {
              e.waitUntil(self.clients.claim());
            });
            self.addEventListener('fetch', e => {
              const reqPath = new URL(e.request.url).pathname;
              if (reqPath === '/sibling/sw_cross_redirect.js') {
                e.respondWith(Response.redirect(target, 302));
              } else if (reqPath === '/sibling/sw_same_redirect.js') {
                e.respondWith(
                    Response.redirect('/sibling/local_worker.js', 302));
              }
            });
          )");
          return response;
        }
        if (base::StartsWith(request.relative_url, "/redirect?target=")) {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_FOUND);
          response->AddCustomHeader(
              "Location",
              request.relative_url.substr(strlen("/redirect?target=")));
          add_isolation_headers(*response);
          return response;
        }
        return nullptr;
      }));
  ASSERT_TRUE(https_server.Start());

  const GURL isolated_page_url =
      https_server.GetURL("a.a.test", "/isolated/page.html");
  const GURL isolated_script_url =
      https_server.GetURL("a.a.test", "/isolated/cached_worker.js");
  const GURL sibling_page_url =
      https_server.GetURL("b.a.test", "/sibling/page.html");

  // 1. Navigate to `a.a.test` and activate its cache-first Service Worker.
  ASSERT_TRUE(NavigateToURL(shell(), isolated_page_url));
  auto* isolated_rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_EQ(true, EvalJs(isolated_rfh, "self.crossOriginIsolated"));
  ASSERT_EQ("activated", EvalJs(isolated_rfh, R"(
    (async () => {
      const reg = await navigator.serviceWorker.register('/isolated/sw.js');
      const sw = reg.installing || reg.waiting || reg.active;
      if (sw.state !== 'activated') {
        await new Promise(resolve => {
          sw.addEventListener('statechange', () => {
            if (sw.state === 'activated') resolve();
          });
        });
      }
      return sw.state;
    })()
  )"));

  // Open `b.a.test` in a second shell and verify the two same-site origins run
  // in distinct renderer processes.
  Shell* sibling_shell = CreateBrowser();
  ASSERT_TRUE(NavigateToURL(sibling_shell, sibling_page_url));
  auto* sibling_rfh = static_cast<RenderFrameHostImpl*>(
      sibling_shell->web_contents()->GetPrimaryMainFrame());
  ASSERT_NE(isolated_rfh->GetProcess(), sibling_rfh->GetProcess());
  ASSERT_FALSE(isolated_rfh->GetLastCommittedOrigin().IsSameOriginWith(
      sibling_rfh->GetLastCommittedOrigin()));
  ASSERT_EQ(net::SchemefulSite(isolated_rfh->GetLastCommittedOrigin()),
            net::SchemefulSite(sibling_rfh->GetLastCommittedOrigin()));

  auto start_worker_load =
      [](RenderFrameHostImpl* rfh, const GURL& target_url,
         TestDedicatedWorkerFactoryClient& client,
         mojo::Remote<blink::mojom::DedicatedWorkerHostFactory>& factory) {
        rfh->CreateDedicatedWorkerHostFactory(
            factory.BindNewPipeAndPassReceiver());
        auto settings = blink::mojom::FetchClientSettingsObject::New();
        settings->policy_container_policies =
            blink::mojom::PolicyContainerPolicies::New();
        settings->outgoing_referrer = rfh->GetLastCommittedURL();
        factory->CreateWorkerHostAndStartScriptLoad(
            blink::DedicatedWorkerToken(), target_url,
            network::mojom::CredentialsMode::kSameOrigin, std::move(settings),
            mojo::NullRemote(), client.BindNewPipeAndPassRemote(),
            /*allow_parameter=*/{});
        client.WaitUntilFinished();
      };

  // 2. Positive check: `a.a.test` loading its own cached worker script, a
  // same-origin redirect, and a `data:` worker all succeed.
  {
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    TestDedicatedWorkerFactoryClient client;
    start_worker_load(isolated_rfh, isolated_script_url, client, factory);
    EXPECT_TRUE(client.load_started());
    EXPECT_FALSE(client.load_failed());
    EXPECT_TRUE(client.has_service_worker_container());
    EXPECT_TRUE(client.has_controller());
    EXPECT_TRUE(client.has_side_data_writer());
  }
  {
    const GURL same_origin_redirect_url = https_server.GetURL(
        "a.a.test", "/redirect?target=" + isolated_script_url.spec());
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    TestDedicatedWorkerFactoryClient client;
    start_worker_load(isolated_rfh, same_origin_redirect_url, client, factory);
    EXPECT_TRUE(client.load_started());
    EXPECT_FALSE(client.load_failed());
    EXPECT_TRUE(client.has_controller());
  }
  {
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    TestDedicatedWorkerFactoryClient client;
    start_worker_load(isolated_rfh,
                      GURL("data:text/javascript,self.postMessage('ok');"),
                      client, factory);
    EXPECT_TRUE(client.load_started());
    EXPECT_FALSE(client.load_failed());
  }
  ASSERT_EQ("2", EvalJs(isolated_rfh,
                        "fetch('/isolated/count').then(r => r.text())"));

  // 3. Negative check (direct cross-origin URL): `b.a.test` requesting
  // `a.a.test`'s cached worker script must fail without receiving a
  // ServiceWorker container, controller, or side-data writer.
  {
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    TestDedicatedWorkerFactoryClient client;
    start_worker_load(sibling_rfh, isolated_script_url, client, factory);
    EXPECT_FALSE(client.load_started());
    EXPECT_TRUE(client.load_failed());
    EXPECT_FALSE(client.has_service_worker_container());
    EXPECT_FALSE(client.has_controller());
    EXPECT_FALSE(client.has_side_data_writer());
  }

  // 4. Negative check (HTTP 302 cross-origin redirect): `b.a.test` requesting
  // a same-origin URL that HTTP 302-redirects to `a.a.test`'s cached worker
  // script must fail for both DedicatedWorker and SharedWorker.
  const GURL cross_origin_redirect_url = https_server.GetURL(
      "b.a.test", "/redirect?target=" + isolated_script_url.spec());
  {
    mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
    TestDedicatedWorkerFactoryClient client;
    start_worker_load(sibling_rfh, cross_origin_redirect_url, client, factory);
    EXPECT_FALSE(client.load_started());
    EXPECT_TRUE(client.load_failed());
    EXPECT_FALSE(client.has_service_worker_container());
    EXPECT_FALSE(client.has_controller());
    EXPECT_FALSE(client.has_side_data_writer());
  }
  if (EvalJs(sibling_rfh, "'SharedWorker' in window").ExtractBool()) {
    EXPECT_EQ("error",
              EvalJs(sibling_rfh, JsReplace(R"(
      new Promise(resolve => {
        const w = new SharedWorker($1);
        w.onerror = () => resolve('error');
        w.port.onmessage = e => resolve('message:' + e.data);
      })
    )",
                                            cross_origin_redirect_url)));
  }

  // 5. Negative & positive check (ServiceWorker 302 redirects): a ServiceWorker
  // on `b.a.test` can redirect worker loads same-origin, but cross-origin
  // redirects to `a.a.test` fail for both DedicatedWorker and SharedWorker.
  ASSERT_EQ("activated", EvalJs(sibling_rfh, JsReplace(R"(
    (async () => {
      const reg = await navigator.serviceWorker.register(
          '/sibling/sw.js?target=' + encodeURIComponent($1));
      const sw = reg.installing || reg.waiting || reg.active;
      if (sw.state !== 'activated') {
        await new Promise(resolve => {
          sw.addEventListener('statechange', () => {
            if (sw.state === 'activated') resolve();
          });
        });
      }
      if (!navigator.serviceWorker.controller) {
        await new Promise(resolve => {
          navigator.serviceWorker.addEventListener(
              'controllerchange', resolve, {once: true});
        });
      }
      return sw.state;
    })()
  )",
                                                       isolated_script_url)));

  EXPECT_EQ("same_origin_ok", EvalJs(sibling_rfh, R"(
    new Promise(resolve => {
      const w = new Worker('/sibling/sw_same_redirect.js');
      w.onmessage = e => resolve(e.data);
      w.onerror = () => resolve('error');
    })
  )"));
  EXPECT_EQ("error", EvalJs(sibling_rfh, R"(
    new Promise(resolve => {
      const w = new Worker('/sibling/sw_cross_redirect.js');
      w.onmessage = e => resolve(e.data);
      w.onerror = () => resolve('error');
    })
  )"));
  if (EvalJs(sibling_rfh, "'SharedWorker' in window").ExtractBool()) {
    EXPECT_EQ("same_origin_ok", EvalJs(sibling_rfh, R"(
      new Promise(resolve => {
        const w = new SharedWorker('/sibling/sw_same_redirect.js');
        w.port.onmessage = e => resolve(e.data);
        w.onerror = () => resolve('error');
      })
    )"));
    EXPECT_EQ("error", EvalJs(sibling_rfh, R"(
      new Promise(resolve => {
        const w = new SharedWorker('/sibling/sw_cross_redirect.js');
        w.port.onmessage = e => resolve(e.data);
        w.onerror = () => resolve('error');
      })
    )"));
  }

  // Confirm `a.a.test`'s ServiceWorker never received any fetch events from
  // `b.a.test`'s direct or redirected worker requests.
  EXPECT_EQ("2", EvalJs(isolated_rfh,
                        "fetch('/isolated/count').then(r => r.text())"));
}

// ServiceWorkerDisableWebSecurityTests check the behavior when the web security
// is disabled. If '--disable-web-security' flag is set, we don't check the
// origin equality in Blink. So the Service Worker related APIs should succeed
// even if it is thouching other origin Service Workers.
class ServiceWorkerDisableWebSecurityTest : public ServiceWorkerBrowserTest {
 public:
  ServiceWorkerDisableWebSecurityTest() = default;

  ServiceWorkerDisableWebSecurityTest(
      const ServiceWorkerDisableWebSecurityTest&) = delete;
  ServiceWorkerDisableWebSecurityTest& operator=(
      const ServiceWorkerDisableWebSecurityTest&) = delete;

  ~ServiceWorkerDisableWebSecurityTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(switches::kDisableWebSecurity);
  }

  void SetUpOnMainThread() override {
    cross_origin_server_.ServeFilesFromSourceDirectory(GetTestDataFilePath());
    ASSERT_TRUE(cross_origin_server_.Start());
    ServiceWorkerBrowserTest::SetUpOnMainThread();
  }

  void RegisterServiceWorkerOnCrossOriginServer(const std::string& scope,
                                                const std::string& script) {
    WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);
    blink::mojom::ServiceWorkerRegistrationOptions options(
        cross_origin_server_.GetURL(scope), blink::mojom::ScriptType::kClassic,
        blink::mojom::ServiceWorkerUpdateViaCache::kImports);
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
    public_context()->RegisterServiceWorker(
        cross_origin_server_.GetURL(script), key, options,
        GlobalRenderFrameHostId(),
        base::BindOnce(&ExpectRegisterResultAndRun,
                       blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
    observer.Wait();
  }

  void RunTestWithCrossOriginURL(const std::string& test_page,
                                 const std::string& cross_origin_url) {
    const std::u16string title = u"PASS";
    TitleWatcher title_watcher(shell()->web_contents(), title);
    EXPECT_TRUE(NavigateToURL(
        shell(), embedded_test_server()->GetURL(
                     test_page + "?" +
                     cross_origin_server_.GetURL(cross_origin_url).spec())));
    EXPECT_EQ(title, title_watcher.WaitAndGetTitle());
  }

  // Similar to `RunTestWithCrossOriginURL`, but it does not assume that the
  // child and parent frame are same-process. It is assumed that any
  // communication between child/parent will be done via postMessage.
  // `test_script` carries the service worker operations to test. This function
  // assumes that `test_script` postMessages "PASS" to the parent if the
  // test succeeds.
  void RunTestWithCrossOriginURL_MaybeCrossProcess(
      const std::string& test_page,
      const std::string& cross_origin_url,
      const std::string& test_script) {
    //  Run test with cross-origin URL.
    {
      const std::u16string title = u"LOADED";
      TitleWatcher title_watcher(shell()->web_contents(), title);
      EXPECT_TRUE(NavigateToURL(
          shell(), embedded_test_server()->GetURL(
                       test_page + "?" +
                       cross_origin_server_.GetURL(cross_origin_url).spec())));
      EXPECT_EQ(title, title_watcher.WaitAndGetTitle());
    }

    // Verify the parent and child frames are cross-origin.
    auto* parent_frame = static_cast<RenderFrameHostImpl*>(
        shell()->web_contents()->GetPrimaryMainFrame());
    ASSERT_EQ(1u, parent_frame->child_count());
    RenderFrameHostImpl* child_frame =
        parent_frame->child_at(0)->current_frame_host();
    // This comparison needs to be done here, as the parent doesn't have access
    // to the cross-origin child's location` object.
    EXPECT_NE(EvalJs(parent_frame, "location.origin").ExtractString(),
              EvalJs(child_frame, "location.origin").ExtractString());

    // Verify `test_script` on service worker.
    {
      const std::u16string title = u"PASS";
      TitleWatcher title_watcher(shell()->web_contents(), title);
      EXPECT_TRUE(ExecJs(parent_frame,
                         "onmessage = msg => { document.title = msg.data; };"));
      EXPECT_TRUE(ExecJs(child_frame, test_script));
      EXPECT_EQ(title, title_watcher.WaitAndGetTitle());
    }
  }

 private:
  net::EmbeddedTestServer cross_origin_server_;
};

IN_PROC_BROWSER_TEST_F(ServiceWorkerDisableWebSecurityTest,
                       GetRegistrationNoCrash) {
  StartServerAndNavigateToSetup();
  const char kPageUrl[] =
      "/service_worker/disable_web_security_get_registration.html";
  const char kScopeUrl[] = "/service_worker/";
  RunTestWithCrossOriginURL(kPageUrl, kScopeUrl);
}

#if BUILDFLAG(IS_ANDROID)
// Flaky on Android, http://crbug.com/1141870.
#define MAYBE_RegisterNoCrash DISABLED_RegisterNoCrash
#else
#define MAYBE_RegisterNoCrash RegisterNoCrash
#endif
IN_PROC_BROWSER_TEST_F(ServiceWorkerDisableWebSecurityTest,
                       MAYBE_RegisterNoCrash) {
  StartServerAndNavigateToSetup();
  const char kPageUrl[] = "/service_worker/disable_web_security_register.html";
  const char kScopeUrl[] = "/service_worker/";
  RunTestWithCrossOriginURL(kPageUrl, kScopeUrl);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerDisableWebSecurityTest, UnregisterNoCrash) {
  StartServerAndNavigateToSetup();
  const char kPageUrl[] =
      "/service_worker/disable_web_security_cross_origin.html";
  const char kScopeUrl[] = "/service_worker/scope/";
  const char kWorkerUrl[] = "/service_worker/fetch_event_blob.js";
  RegisterServiceWorkerOnCrossOriginServer(kScopeUrl, kWorkerUrl);

  std::string test_script =
      R"( navigator.serviceWorker.ready
            .then(reg => reg.unregister())
            .then(_ => { parent.postMessage("PASS", "*"); }); )";
  RunTestWithCrossOriginURL_MaybeCrossProcess(kPageUrl, kScopeUrl, test_script);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerDisableWebSecurityTest, UpdateNoCrash) {
  StartServerAndNavigateToSetup();
  const char kPageUrl[] =
      "/service_worker/disable_web_security_cross_origin.html";
  const char kScopeUrl[] = "/service_worker/scope/";
  const char kWorkerUrl[] = "/service_worker/fetch_event_blob.js";
  RegisterServiceWorkerOnCrossOriginServer(kScopeUrl, kWorkerUrl);

  std::string test_script =
      R"( navigator.serviceWorker.ready
            .then(reg => reg.update())
            .then(_ => { parent.postMessage("PASS", "*"); }); )";
  RunTestWithCrossOriginURL_MaybeCrossProcess(kPageUrl, kScopeUrl, test_script);
}

class HeaderInjectingThrottle : public blink::URLLoaderThrottle {
 public:
  HeaderInjectingThrottle() = default;

  HeaderInjectingThrottle(const HeaderInjectingThrottle&) = delete;
  HeaderInjectingThrottle& operator=(const HeaderInjectingThrottle&) = delete;

  ~HeaderInjectingThrottle() override = default;

  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    GURL url = request->url;
    if (url.GetQuery().find("PlzRedirect") != std::string::npos) {
      GURL::Replacements replacements;
      replacements.SetQueryStr("DidRedirect");
      request->url = url.ReplaceComponents(replacements);
      return;
    }

    request->headers.SetHeader("x-injected", "injected value");
  }
};

class ThrottlingContentBrowserClient
    : public ContentBrowserTestContentBrowserClient {
 public:
  ThrottlingContentBrowserClient() = default;

  ThrottlingContentBrowserClient(const ThrottlingContentBrowserClient&) =
      delete;
  ThrottlingContentBrowserClient& operator=(
      const ThrottlingContentBrowserClient&) = delete;

  ~ThrottlingContentBrowserClient() override = default;

  // ContentBrowserClient overrides:
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      BrowserContext* browser_context,
      const base::RepeatingCallback<WebContents*()>& wc_getter,
      NavigationUIData* navigation_ui_data,
      FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles;
    auto throttle = std::make_unique<HeaderInjectingThrottle>();
    throttles.push_back(std::move(throttle));
    return throttles;
  }
};

class ServiceWorkerURLLoaderThrottleTest : public ServiceWorkerBrowserTest {
 public:
  ~ServiceWorkerURLLoaderThrottleTest() override = default;

  void SetUpOnMainThread() override {
    ServiceWorkerBrowserTest::SetUpOnMainThread();
    net::test_server::RegisterDefaultHandlers(embedded_test_server());
    embedded_test_server()->StartAcceptingConnections();
  }

  void TearDownOnMainThread() override {
    ServiceWorkerBrowserTest::TearDownOnMainThread();
  }

  void RegisterServiceWorker(const std::string& worker_url) {
    EXPECT_TRUE(NavigateToURL(
        shell(), embedded_test_server()->GetURL(
                     "/service_worker/create_service_worker.html")));
    EXPECT_EQ("DONE", EvalJs(shell(), "register('" + worker_url + "');"));
  }

  void RegisterServiceWorkerWithScope(const std::string& worker_url,
                                      const std::string& scope) {
    EXPECT_TRUE(NavigateToURL(
        shell(), embedded_test_server()->GetURL(
                     "/service_worker/create_service_worker.html")));
    EXPECT_EQ("DONE", EvalJs(shell(), "register('" + worker_url + "', '" +
                                          scope + "');"));
  }
};

// Test that the throttles can inject headers during navigation that are
// observable inside the service worker's fetch event.
IN_PROC_BROWSER_TEST_F(ServiceWorkerURLLoaderThrottleTest,
                       FetchEventForNavigationHasThrottledRequest) {
  // Add a throttle which injects a header.
  ThrottlingContentBrowserClient content_browser_client;

  // Register the service worker.
  RegisterServiceWorker("/service_worker/echo_request_headers.js");

  // Perform a navigation. Add "?dump_headers" to tell the service worker to
  // respond with the request headers.
  GURL url =
      embedded_test_server()->GetURL("/service_worker/empty.html?dump_headers");
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Extract the headers.
  EvalJsResult result = EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                               "document.body.textContent");
  ASSERT_TRUE(result.is_ok());
  std::optional<base::Value> parsed_result = base::JSONReader::Read(
      result.ExtractString(), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(parsed_result);
  base::DictValue* dict = parsed_result->GetIfDict();
  ASSERT_TRUE(dict);

  // Default headers are present.
  EXPECT_TRUE(CheckHeader(*dict, "accept",
                          FrameAcceptHeaderValue(
                              /*allow_sxg_responses=*/true,
                              shell()->web_contents()->GetBrowserContext())));

  // Injected headers are present.
  EXPECT_TRUE(CheckHeader(*dict, "x-injected", "injected value"));
}

// Test that redirects by throttles occur before service worker interception.
IN_PROC_BROWSER_TEST_F(ServiceWorkerURLLoaderThrottleTest,
                       RedirectOccursBeforeFetchEvent) {
  // Add a throttle which performs a redirect.
  ThrottlingContentBrowserClient content_browser_client;

  // Register the service worker.
  RegisterServiceWorker("/service_worker/fetch_event_pass_through.js");

  // Perform a navigation. Add "?PlzRedirect" to tell the throttle to
  // redirect to another URL.
  GURL url =
      embedded_test_server()->GetURL("/service_worker/empty.html?PlzRedirect");
  GURL redirect_url =
      embedded_test_server()->GetURL("/service_worker/empty.html?DidRedirect");
  NavigateToURLBlockUntilNavigationsComplete(shell(), url, 1);
  EXPECT_EQ(redirect_url, shell()->web_contents()->GetLastCommittedURL());

  // This script asks the service worker what fetch events it saw.
  const std::string script = R"(
      (async () => {
        const saw_message = new Promise(resolve => {
          navigator.serviceWorker.onmessage = event => {
            resolve(event.data);
          };
        });
        const registration = await navigator.serviceWorker.ready;
        registration.active.postMessage('');
        return await saw_message;
      })();
  )";

  // Ensure the service worker did not see a fetch event for the PlzRedirect
  // URL, since throttles should have redirected before interception.
  base::ListValue list;
  list.Append(redirect_url.spec());
  EXPECT_EQ(base::Value(std::move(list)),
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(), script));
}

// Test that the headers injected by throttles during navigation are
// present in the network request in the case of network fallback.
IN_PROC_BROWSER_TEST_F(
    ServiceWorkerURLLoaderThrottleTest,
    NavigationHasThrottledRequestHeadersAfterNetworkFallback) {
  // Add a throttle which injects a header.
  ThrottlingContentBrowserClient content_browser_client;

  // Register the service worker. Use "/" scope so the "/echoheader" default
  // handler of EmbeddedTestServer is in-scope.
  RegisterServiceWorkerWithScope("/service_worker/fetch_event_pass_through.js",
                                 "/");

  // Perform a navigation. Use "/echoheader" which echoes the given header.
  GURL url = embedded_test_server()->GetURL("/echoheader?x-injected");
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Check that there is a controller to check that the test is really testing
  // service worker network fallback.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));

  // The injected header should be present.
  EXPECT_EQ("injected value",
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "document.body.textContent"));
}

// Test that the headers injected by throttles during navigation are
// present in the navigation preload request.
IN_PROC_BROWSER_TEST_F(ServiceWorkerURLLoaderThrottleTest,
                       NavigationPreloadHasThrottledRequestHeaders) {
  // Add a throttle which injects a header.
  ThrottlingContentBrowserClient content_browser_client;

  // Register the service worker. Use "/" scope so the "/echoheader" default
  // handler of EmbeddedTestServer is in-scope.
  RegisterServiceWorkerWithScope("/service_worker/navigation_preload_worker.js",
                                 "/");

  // Perform a navigation. Use "/echoheader" which echoes the given header. The
  // server responds to the navigation preload request with this echoed
  // response, and the service worker responds with the navigation preload
  // response.
  //
  // Also test that "Service-Worker-Navigation-Preload" is present to verify
  // we are testing the navigation preload request.
  GURL url = embedded_test_server()->GetURL(
      "/echoheader?Service-Worker-Navigation-Preload&x-injected");
  EXPECT_TRUE(NavigateToURL(shell(), url));
  EXPECT_EQ("true\ninjected value",
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "document.body.textContent"));
}

namespace {

// Cancels the request synchronously inside ThrottlingURLLoader::Start().
class CancelAtStartThrottle final : public blink::URLLoaderThrottle {
 public:
  void WillStartRequest(network::ResourceRequest*, bool*) override {
    delegate_->CancelWithError(net::ERR_BLOCKED_BY_CLIENT);
  }
};

class CancelServiceWorkerScriptBrowserClient final
    : public ContentBrowserTestContentBrowserClient {
 public:
  void set_blocked_url(const GURL& url) { blocked_url_ = url; }

  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      BrowserContext* browser_context,
      const base::RepeatingCallback<WebContents*()>& wc_getter,
      NavigationUIData* navigation_ui_data,
      FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles;
    if (request.destination ==
            network::mojom::RequestDestination::kServiceWorker &&
        request.url == blocked_url_) {
      throttles.push_back(std::make_unique<CancelAtStartThrottle>());
    }
    return throttles;
  }

 private:
  GURL blocked_url_;
};

}  // namespace

// Regression test: a throttle that synchronously cancels the main script fetch
// inside Start() must not fail the constructor's LoaderState::kNotStarted
// CHECK.
IN_PROC_BROWSER_TEST_F(ServiceWorkerURLLoaderThrottleTest,
                       CanceledServiceWorkerScriptAtStart) {
  CancelServiceWorkerScriptBrowserClient browser_client;
  browser_client.set_blocked_url(
      embedded_test_server()->GetURL("/service_worker/empty.js"));

  EXPECT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  EXPECT_THAT(EvalJs(shell(), "register('empty.js');").ExtractString(),
              ::testing::HasSubstr(
                  ServiceWorkerConsts::kServiceWorkerFetchScriptError));

  browser_client.set_blocked_url(GURL());
  RegisterServiceWorker("empty.js");
}

// Verifies the same synchronous-cancel path for byte-for-byte update checks.
IN_PROC_BROWSER_TEST_F(ServiceWorkerURLLoaderThrottleTest,
                       CanceledServiceWorkerUpdateCheckAtStart) {
  CancelServiceWorkerScriptBrowserClient browser_client;
  RegisterServiceWorker("empty.js");

  browser_client.set_blocked_url(
      embedded_test_server()->GetURL("/service_worker/empty.js"));
  EXPECT_THAT(EvalJs(shell(), "update();").ExtractString(),
              ::testing::HasSubstr(
                  ServiceWorkerConsts::kServiceWorkerFetchScriptError));

  browser_client.set_blocked_url(GURL());
  EXPECT_EQ("DONE", EvalJs(shell(), "update();"));
}

// Test fixture to support validating throttling from within an installing
// service worker.
class ServiceWorkerThrottlingTest : public ServiceWorkerBrowserTest {
 protected:
  ServiceWorkerThrottlingTest() {
    // Configure the field trial param to trigger throttling after
    // there are only 2 outstanding requests from an installiner
    // service worker.
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        blink::features::kThrottleInstallingServiceWorker, {{"limit", "2"}});
  }

  void RegisterServiceWorkerAndWaitForState(
      const std::string& script_url,
      const std::string& scope,
      ServiceWorkerVersion::Status state) {
    WorkerStateObserver observer(wrapper(), state);
    blink::mojom::ServiceWorkerRegistrationOptions options(
        embedded_test_server()->GetURL(scope),
        blink::mojom::ScriptType::kClassic,
        blink::mojom::ServiceWorkerUpdateViaCache::kImports);
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(options.scope));
    public_context()->RegisterServiceWorker(
        embedded_test_server()->GetURL(script_url), key, options,
        GlobalRenderFrameHostId(),
        base::BindOnce(&ExpectRegisterResultAndRun,
                       blink::ServiceWorkerStatusCode::kOk, base::DoNothing()));
    observer.Wait();
  }

  int GetBlockingResponseCount() { return blocking_response_list_.size(); }

  void StopBlocking() {
    std::vector<scoped_refptr<BlockingResponse>> list;
    {
      base::AutoLock auto_lock(lock_);
      should_block_ = false;
      list = std::move(blocking_response_list_);
    }
    for (const auto& response : list) {
      response->StopBlocking();
    }
  }

  void SetUpOnMainThread() override {
    ServiceWorkerBrowserTest::SetUpOnMainThread();
    // Configure the EmbeddedTestServer to use our custom request handler
    // to return blocking responses where appropriate.
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &ServiceWorkerThrottlingTest::HandleRequest, base::Unretained(this)));
    StartServerAndNavigateToSetup();
  }

 private:
  // An object representing an http response that blocks returning its status
  // code until the test tells it to proceed.
  class BlockingResponse : public base::RefCountedThreadSafe<BlockingResponse> {
   public:
    // We must return ownership of a net::test_server::HttpResponse from
    // HandleRequest(), but we also want to track the Response in our test
    // so that we can unblock the response.  In addition, the EmbeddedTestServer
    // deletes its HttpResponse after calling SendResponse().  Therefore, we
    // use an inner class to return to EmbeddedTestServer and hold the
    // outer BlockingResponse alive in the test itself.  The inner class simply
    // forwards the SendResponse() method to the outer class.
    class Inner : public net::test_server::HttpResponse {
     public:
      explicit Inner(base::WeakPtr<BlockingResponse> owner)
          : owner_(std::move(owner)) {}

      ~Inner() override = default;
      void SendResponse(base::WeakPtr<net::test_server::HttpResponseDelegate>
                            delegate) override {
        if (owner_) {
          owner_->SendResponse(delegate);
        }
      }

     private:
      base::WeakPtr<BlockingResponse> owner_;
    };

    BlockingResponse()
        : task_runner_(base::SequencedTaskRunner::GetCurrentDefault()) {}

    // Mint an HttpResponse suitable for returning to the EmbeddedTestServer
    // that will forward to this BlockingResponse.
    std::unique_ptr<net::test_server::HttpResponse> GetResponse() {
      DCHECK(task_runner_->RunsTasksInCurrentSequence());
      return std::make_unique<Inner>(weak_factory_.GetWeakPtr());
    }

    // Called by the EmbeddedTestServer via our inner class.  The callbacks
    // are stored and invoked later when we've been told to unblock.
    void SendResponse(
        base::WeakPtr<net::test_server::HttpResponseDelegate> delegate) {
      DCHECK(task_runner_->RunsTasksInCurrentSequence());
      delegate_ = delegate;
      if (should_block_) {
        blocking_ = true;
        return;
      }
      CompleteResponseOnTaskRunner();
    }

    // Called by the test when we want to unblock this response.
    void StopBlocking() {
      // Called on the main thread by the test.
      task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(&BlockingResponse::StopBlockingOnTaskRunner, this));
    }

   private:
    friend class base::RefCountedThreadSafe<BlockingResponse>;
    ~BlockingResponse() = default;

    void StopBlockingOnTaskRunner() {
      DCHECK(task_runner_->RunsTasksInCurrentSequence());
      should_block_ = false;
      if (!blocking_) {
        return;
      }
      blocking_ = false;
      CompleteResponseOnTaskRunner();
    }

    void CompleteResponseOnTaskRunner() {
      DCHECK(task_runner_->RunsTasksInCurrentSequence());
      const base::StringPairs kPageHeaders = {
          // "HTTP/1.1 200 HELLOWORLD\r\n"
          {"Connection", "close"},
          {"Content-Length", "32"},
          {"Content-Type", "text/html"},
          {"Cache-Control", "no-store"},
      };
      const char kPageContents[] = "<title>ERROR</title>Hello world.";
      if (delegate_) {
        delegate_->SendHeadersContentAndFinish(net::HTTP_OK, "HELLOWORLD",
                                               kPageHeaders, kPageContents);
      }
    }

    // Accessed on any thread.
    scoped_refptr<base::SequencedTaskRunner> task_runner_;
    // All other members only accessed on |task_runner_| sequence.
    base::WeakPtr<net::test_server::HttpResponseDelegate> delegate_ = nullptr;
    bool should_block_ = true;
    bool blocking_ = false;
    base::WeakPtrFactory<BlockingResponse> weak_factory_{this};
  };

  // Return a blocking response to the EmbeddedTestServer for any
  // request where there is a search param named "block".
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    base::AutoLock auto_lock(lock_);
    if (!should_block_ ||
        request.GetURL().GetQuery().find("block") == std::string::npos) {
      return nullptr;
    }
    auto response = base::MakeRefCounted<BlockingResponse>();
    blocking_response_list_.push_back(std::move(response));
    return blocking_response_list_.back()->GetResponse();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  base::Lock lock_;
  // Accessed from multiple threads, but protected by |lock_|.
  std::vector<scoped_refptr<BlockingResponse>> blocking_response_list_;
  // Accessed from multiple threads, but protected by |lock_|.
  bool should_block_ = true;
  base::WeakPtrFactory<ServiceWorkerThrottlingTest> weak_factory_{this};
};

IN_PROC_BROWSER_TEST_F(ServiceWorkerThrottlingTest, ThrottleInstalling) {
  // Register a service worker that loads 3 resources in its install
  // handler.  The test server will cause these loads to block which
  // should trigger throttling on the third request.
  RegisterServiceWorkerAndWaitForState(
      "/service_worker/throttling_blocking_sw.js",
      "/service_worker/throttling_blocking", ServiceWorkerVersion::INSTALLING);

  // Register a second service worker that also loads 3 resources in
  // its install handler.  The test server will not block these loads
  // and the worker should progress to the activated state.
  //
  // This second service worker is used to wait for the first worker
  // to potentially request its resources.  By the time the second worker
  // activates the first worker should have requested its resources and
  // triggered throttling.  This avoids the need for an arbitrary timeout.
  RegisterServiceWorkerAndWaitForState(
      "/service_worker/throttling_non_blocking_sw.js",
      "/service_worker/throttling_non_blocking",
      ServiceWorkerVersion::ACTIVATED);

  // If throttling worked correctly then there should only be 2 outstanding
  // requests blocked by the test server.
  EXPECT_EQ(2, GetBlockingResponseCount());

  WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);

  // Stop blocking the resources loaded by the first service worker.
  StopBlocking();

  // Verify that throttling correctly notes when resources can load and
  // the first service worker fully activates.
  observer.Wait();
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerThrottlingTest,
                       ThrottleInstallingWithCacheAddAll) {
  // Register a service worker that loads 3 resources in its install
  // handler via cache.addAll().  The test server will cause these loads
  // to block which should trigger throttling on the third request.
  RegisterServiceWorkerAndWaitForState(
      "/service_worker/throttling_blocking_cache_addall_sw.js",
      "/service_worker/throttling_blocking_cache_addall",
      ServiceWorkerVersion::INSTALLING);

  // Register a second service worker that also loads 3 resources in
  // its install handler using cache.addAll().  The test server will not
  // block these loads and the worker should progress to the activated state.
  //
  // This second service worker is used to wait for the first worker
  // to potentially request its resources.  By the time the second worker
  // activates the first worker should have requested its resources and
  // triggered throttling.  This avoids the need for an arbitrary timeout.
  RegisterServiceWorkerAndWaitForState(
      "/service_worker/throttling_non_blocking_cache_addall_sw.js",
      "/service_worker/throttling_non_blocking_cache_addall",
      ServiceWorkerVersion::ACTIVATED);

  // If throttling worked correctly then there should only be 2 outstanding
  // requests blocked by the test server.
  EXPECT_EQ(2, GetBlockingResponseCount());

  WorkerStateObserver observer(wrapper(), ServiceWorkerVersion::ACTIVATED);

  // Stop blocking the resources loaded by the first service worker.
  StopBlocking();

  // Verify that throttling correctly notes when resources can load and
  // the first service worker fully activates.
  observer.Wait();
}

// The following tests verify that different values of cross-origin isolation
// enforce the expected process assignments. The page starting the ServiceWorker
// can have COOP+COEP, making it cross-origin isolated, and the ServiceWorker
// itself can have COEP on its main script making it cross-origin isolated. If
// cross-origin isolation status of the page and the script are different, the
// ServiceWorker should be put out of process. It should be put in process
// otherwise.
class ServiceWorkerCrossOriginIsolatedBrowserTest
    : public ServiceWorkerBrowserTest,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  static bool IsPageCrossOriginIsolated() { return std::get<0>(GetParam()); }
  static bool IsServiceWorkerCrossOriginIsolated() {
    return std::get<1>(GetParam());
  }
};

IN_PROC_BROWSER_TEST_P(ServiceWorkerCrossOriginIsolatedBrowserTest,
                       FreshInstall) {
  StartServerAndNavigateToSetup();

  std::string page_path =
      IsPageCrossOriginIsolated()
          ? "/service_worker/create_service_worker_from_isolated.html"
          : "/service_worker/create_service_worker.html";
  std::string worker_path =
      IsServiceWorkerCrossOriginIsolated() ? "empty_isolated.js" : "empty.js";

  WorkerRunningStatusObserver observer(public_context());
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(page_path)));
  EXPECT_EQ("DONE", EvalJs(shell(), "register('" + worker_path + "');"));
  observer.WaitUntilRunning();

  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer.version_id());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  const base::flat_map<int64_t, ServiceWorkerRunningInfo>& infos =
      public_context()->GetRunningServiceWorkerInfos();
  ASSERT_EQ(1u, infos.size());

  const ServiceWorkerRunningInfo& running_info = infos.begin()->second;
  EXPECT_EQ(embedded_test_server()->GetURL("/service_worker/" + worker_path),
            running_info.script_url);

  bool is_in_process =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID() ==
      running_info.render_process_id;
  if (!IsPageCrossOriginIsolated() && !IsServiceWorkerCrossOriginIsolated()) {
    EXPECT_TRUE(is_in_process);
  }
  if (!IsPageCrossOriginIsolated() && IsServiceWorkerCrossOriginIsolated()) {
    EXPECT_FALSE(is_in_process);
  }

  if (IsPageCrossOriginIsolated() && !IsServiceWorkerCrossOriginIsolated()) {
    EXPECT_FALSE(is_in_process);
  }
  if (IsPageCrossOriginIsolated() && IsServiceWorkerCrossOriginIsolated()) {
    EXPECT_TRUE(is_in_process);
  }

  ProcessLock process_lock =
      ChildProcessSecurityPolicyImpl::GetInstance()->GetProcessLock(
          running_info.render_process_id);
  EXPECT_EQ(IsServiceWorkerCrossOriginIsolated(),
            process_lock.GetWebExposedIsolationInfo().is_isolated());
}

#if BUILDFLAG(IS_ANDROID)
// Flaky on Android, http://crbug.com/1335344.
#define MAYBE_PostInstallRun DISABLED_PostInstallRun
#else
#define MAYBE_PostInstallRun PostInstallRun
#endif
IN_PROC_BROWSER_TEST_P(ServiceWorkerCrossOriginIsolatedBrowserTest,
                       MAYBE_PostInstallRun) {
  StartServerAndNavigateToSetup();

  std::string page_path =
      IsPageCrossOriginIsolated()
          ? "/service_worker/create_service_worker_from_isolated.html"
          : "/service_worker/create_service_worker.html";
  std::string worker_path =
      IsServiceWorkerCrossOriginIsolated() ? "empty_isolated.js" : "empty.js";

  WorkerRunningStatusObserver observer(public_context());
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(page_path)));
  EXPECT_EQ("DONE", EvalJs(shell(), "register('" + worker_path + "');"));
  observer.WaitUntilRunning();

  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer.version_id());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  // Restart the service worker. The goal is to simulate the launch of an
  // already installed ServiceWorker.
  StopServiceWorker(version.get());
  EXPECT_EQ(StartServiceWorker(version.get()),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  // Wait until the running status is updated.
  base::RunLoop().RunUntilIdle();

  const base::flat_map<int64_t, ServiceWorkerRunningInfo>& infos =
      public_context()->GetRunningServiceWorkerInfos();
  ASSERT_EQ(1u, infos.size());

  const ServiceWorkerRunningInfo& running_info = infos.begin()->second;
  EXPECT_EQ(embedded_test_server()->GetURL("/service_worker/" + worker_path),
            running_info.script_url);

  bool is_in_process =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID() ==
      running_info.render_process_id;
  bool should_be_in_process =
      IsPageCrossOriginIsolated() == IsServiceWorkerCrossOriginIsolated();
  EXPECT_EQ(is_in_process, should_be_in_process);

  ProcessLock process_lock =
      ChildProcessSecurityPolicyImpl::GetInstance()->GetProcessLock(
          running_info.render_process_id);
  EXPECT_EQ(IsServiceWorkerCrossOriginIsolated(),
            process_lock.GetWebExposedIsolationInfo().is_isolated());
}

// The following tests verify that the page starting the Serviceworker is always
// in the same process as the worker, even when it sets COOP.
class ServiceWorkerCoopBrowserTest : public ServiceWorkerBrowserTest,
                                     public testing::WithParamInterface<bool> {
 public:
  static bool IsCoopEnabledOnMainPage() { return GetParam(); }
};

IN_PROC_BROWSER_TEST_P(ServiceWorkerCoopBrowserTest, FreshInstall) {
  StartServerAndNavigateToSetup();

  std::string page_path =
      IsCoopEnabledOnMainPage()
          ? "/service_worker/create_service_worker_from_coop.html"
          : "/service_worker/create_service_worker.html";

  WorkerRunningStatusObserver observer(public_context());
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(page_path)));
  EXPECT_EQ("DONE", EvalJs(shell(), "register('empty.js');"));
  observer.WaitUntilRunning();

  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer.version_id());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  const base::flat_map<int64_t, ServiceWorkerRunningInfo>& infos =
      public_context()->GetRunningServiceWorkerInfos();
  ASSERT_EQ(1u, infos.size());

  const ServiceWorkerRunningInfo& running_info = infos.begin()->second;
  EXPECT_EQ(embedded_test_server()->GetURL("/service_worker/empty.js"),
            running_info.script_url);

  bool is_in_process =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID() ==
      running_info.render_process_id;
  EXPECT_TRUE(is_in_process);
}

// Sometimes disabled via the macros above
// ServiceWorkerCrossOriginIsolatedBrowserTest.PostInstallRun, as the tests
// flake for the same root cause.
IN_PROC_BROWSER_TEST_P(ServiceWorkerCoopBrowserTest, MAYBE_PostInstallRun) {
  StartServerAndNavigateToSetup();

  std::string page_path =
      IsCoopEnabledOnMainPage()
          ? "/service_worker/create_service_worker_from_coop.html"
          : "/service_worker/create_service_worker.html";

  WorkerRunningStatusObserver observer(public_context());
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(page_path)));
  EXPECT_EQ("DONE", EvalJs(shell(), "register('empty.js');"));
  observer.WaitUntilRunning();

  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer.version_id());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  // Restart the service worker. The goal is to simulate the launch of an
  // already installed ServiceWorker.
  StopServiceWorker(version.get());
  EXPECT_EQ(StartServiceWorker(version.get()),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  // Wait until the running status is updated.
  base::RunLoop().RunUntilIdle();

  const base::flat_map<int64_t, ServiceWorkerRunningInfo>& infos =
      public_context()->GetRunningServiceWorkerInfos();
  ASSERT_EQ(1u, infos.size());

  const ServiceWorkerRunningInfo& running_info = infos.begin()->second;
  EXPECT_EQ(embedded_test_server()->GetURL("/service_worker/empty.js"),
            running_info.script_url);

  bool is_in_process =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID() ==
      running_info.render_process_id;
  EXPECT_TRUE(is_in_process);
}

INSTANTIATE_TEST_SUITE_P(All,
                         ServiceWorkerCrossOriginIsolatedBrowserTest,
                         testing::Combine(testing::Bool(), testing::Bool()));
INSTANTIATE_TEST_SUITE_P(All, ServiceWorkerCoopBrowserTest, testing::Bool());

// Tests with BackForwardCache enabled.
class ServiceWorkerBackForwardCacheAndKeepActiveFreezingBrowserTest
    : public ServiceWorkerBrowserTest {
 protected:
  ServiceWorkerBackForwardCacheAndKeepActiveFreezingBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        GetDefaultEnabledBackForwardCacheFeaturesForTesting(
            {{features::kBackForwardCache,
              {{"process_binding_strength", "NORMAL"}}}},
            /*ignore_outstanding_network_request=*/false),
        GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

  WebContentsImpl* web_contents() const {
    return static_cast<WebContentsImpl*>(shell()->web_contents());
  }

  RenderFrameHostImpl* current_frame_host() {
    return web_contents()->GetPrimaryFrameTree().root()->current_frame_host();
  }

  const std::string kTryToTriggerEvictionScript = R"(
    window.addEventListener('freeze', () => {
      setTimeout(() => {
        console.log('script that might cause eviction');
      }, 0);
    })
  )";

  const std::string kPostMessageScript = R"(
    new Promise((resolve, reject) => {
      navigator.serviceWorker.addEventListener('message', (event) => {
        resolve(event.data);
      });
      navigator.serviceWorker.controller.postMessage(
        "postMessage from the page");
    });
  )";

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that a service worker that shares a renderer process with a
// back-forward cached page and an active page still runs normally.
IN_PROC_BROWSER_TEST_F(
    ServiceWorkerBackForwardCacheAndKeepActiveFreezingBrowserTest,
    ShareProcessWithBackForwardCachedPageAndLivePage) {
  StartServerAndNavigateToSetup();

  GURL url_1(embedded_test_server()->GetURL(
      "/service_worker/create_service_worker.html"));
  GURL url_2(embedded_test_server()->GetURL("/service_worker/empty.html"));
  GURL service_worker_url(
      embedded_test_server()->GetURL("/service_worker/hello.js"));

  // 1) Navigate to |url_1|, and register a service worker for it.
  EXPECT_TRUE(NavigateToURL(shell(), url_1));
  RenderFrameHostImpl* rfh_1 = current_frame_host();

  {
    WorkerRunningStatusObserver observer(public_context());
    // Register service worker in the current page. This will run a new service
    // worker.
    EXPECT_EQ("DONE", EvalJs(rfh_1, "register('hello.js');"));
    observer.WaitUntilRunning();
  }

  {
    // Assert that there's only 1 service worker running.
    const base::flat_map<int64_t, ServiceWorkerRunningInfo>& infos =
        public_context()->GetRunningServiceWorkerInfos();
    ASSERT_EQ(1u, infos.size());

    // The service worker shares the process with the page that requested it.
    const ServiceWorkerRunningInfo& running_info = infos.begin()->second;
    EXPECT_EQ(service_worker_url, running_info.script_url);
    EXPECT_EQ(rfh_1->GetProcess()->GetID(), running_info.render_process_id);
  }

  // Reload the page so that it would use the service worker.
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  rfh_1 = current_frame_host();

  // Fetch something from the service worker.
  EXPECT_EQ(
      "hello from the service worker\n",
      EvalJs(rfh_1, "fetch('./hello_sw').then(response => response.text())"));

  // Send message to the service worker, and expect a reply.
  EXPECT_EQ("postMessage from the service worker",
            EvalJs(rfh_1, kPostMessageScript));

  // When the page is about to be frozen before getting into the back-forward
  // cache, set a timeout that will run script and cause the page to be evicted
  // from the back-forward cache if the task queues are not properly frozen.
  EXPECT_TRUE(ExecJs(rfh_1, kTryToTriggerEvictionScript));

  // 2) Navigate to |url_2|, which is in-scope of the service worker.
  EXPECT_TRUE(NavigateToURL(shell(), url_2));
  EXPECT_TRUE(rfh_1->IsInBackForwardCache());
  RenderFrameHostImpl* rfh_2 = current_frame_host();

  // |rfh_1| and |rfh_2| uses the same renderer process.
  EXPECT_EQ(rfh_1->GetProcess(), rfh_2->GetProcess());

  {
    // Assert that there's still only 1 service worker running.
    const base::flat_map<int64_t, ServiceWorkerRunningInfo>& infos =
        public_context()->GetRunningServiceWorkerInfos();
    ASSERT_EQ(1u, infos.size());

    // The service worker also shares the same process as |rfh_2|.
    const ServiceWorkerRunningInfo& running_info = infos.begin()->second;
    EXPECT_EQ(service_worker_url, running_info.script_url);
    EXPECT_EQ(rfh_2->GetProcess()->GetID(), running_info.render_process_id);
  }

  // Fetch something from the service worker.
  EXPECT_EQ(
      "hello from the service worker\n",
      EvalJs(rfh_2, "fetch('./hello_sw').then(response => response.text())"));

  // Send message to the service worker, and expect a reply.
  EXPECT_EQ("postMessage from the service worker",
            EvalJs(rfh_2, kPostMessageScript));

  // This test passes if the service worker still runs and responds correctly,
  // and |rfh_1| stays in the back-forward cache, and we're able to restore it
  // from the back-forward cache when we go back.
  EXPECT_TRUE(rfh_1->IsInBackForwardCache());
  web_contents()->GetController().GoBack();
  EXPECT_TRUE(WaitForLoadStop(web_contents()));
  EXPECT_EQ(rfh_1, current_frame_host());
}

// Tests that a service worker that shares a renderer process with a
// back-forward cached page and no active pages still runs normally.
IN_PROC_BROWSER_TEST_F(
    ServiceWorkerBackForwardCacheAndKeepActiveFreezingBrowserTest,
    ShareProcessWithBackForwardCachedPageOnly) {
  StartServerAndNavigateToSetup();

  GURL url_1(embedded_test_server()->GetURL(
      "/service_worker/create_service_worker.html"));
  GURL url_2(embedded_test_server()->GetURL("/service_worker/empty.html"));
  GURL webui_url(std::string(kChromeUIScheme) + "://" +
                 std::string(kChromeUIGpuHost));
  GURL service_worker_url(
      embedded_test_server()->GetURL("/service_worker/hello.js"));

  // 1) Navigate to |url_1|, and register a service worker for it.
  EXPECT_TRUE(NavigateToURL(shell(), url_1));
  RenderFrameHostImpl* rfh_1 = current_frame_host();

  {
    WorkerRunningStatusObserver observer(public_context());
    // Register service worker in the current page. This will run a new service
    // worker.
    EXPECT_EQ("DONE", EvalJs(rfh_1, "register('hello.js');"));
    observer.WaitUntilRunning();
  }

  {
    // Assert that there's only 1 service worker running.
    const base::flat_map<int64_t, ServiceWorkerRunningInfo>& infos =
        public_context()->GetRunningServiceWorkerInfos();
    ASSERT_EQ(1u, infos.size());

    // The service worker shares the process with the page that requested it.
    const ServiceWorkerRunningInfo& running_info = infos.begin()->second;
    EXPECT_EQ(service_worker_url, running_info.script_url);
    EXPECT_EQ(rfh_1->GetProcess()->GetID(), running_info.render_process_id);
  }

  // Reload the page so that it would use the service worker.
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  rfh_1 = current_frame_host();

  // Fetch something from the service worker.
  EXPECT_EQ(
      "hello from the service worker\n",
      EvalJs(rfh_1, "fetch('./hello_sw').then(response => response.text())"));

  // Send message to the service worker, and expect a reply.
  EXPECT_EQ("postMessage from the service worker",
            EvalJs(rfh_1, kPostMessageScript));

  // When the page is about to be frozen before getting into the back-forward
  // cache, set a timeout that will run script and cause the page to be evicted
  // from the back-forward cache if the task queues are not properly frozen.
  EXPECT_TRUE(ExecJs(rfh_1, kTryToTriggerEvictionScript));

  // 2) Navigate to a WebUI page that will use a different process than |rfh_1|.
  EXPECT_TRUE(NavigateToURL(shell(), webui_url));
  // The previous page will get into the back-forward cache. At this point, the
  // service worker does not share a process with any active pages.
  EXPECT_TRUE(rfh_1->IsInBackForwardCache());
  EXPECT_NE(rfh_1->GetProcess(), current_frame_host()->GetProcess());

  // 3) Open a new tab and navigate it to |url_2|, which is in-scope of the
  // service worker.
  Shell* new_shell = Shell::CreateNewWindow(
      web_contents()->GetController().GetBrowserContext(), GURL(), nullptr,
      gfx::Size());
  EXPECT_TRUE(NavigateToURL(new_shell, url_2));
  RenderFrameHostImpl* rfh_2 = static_cast<RenderFrameHostImpl*>(
      new_shell->web_contents()->GetPrimaryMainFrame());

  // |rfh_1| and |rfh_2| are in different renderer processes because they are
  // in different tabs.
  EXPECT_NE(rfh_1->GetProcess(), rfh_2->GetProcess());

  {
    // Assert that there's only 1 service worker running.
    const base::flat_map<int64_t, ServiceWorkerRunningInfo>& infos =
        public_context()->GetRunningServiceWorkerInfos();
    ASSERT_EQ(1u, infos.size());

    // The service worker is in a different process than |rfh_2| (it's still
    // in |rfh_1|'s process).
    const ServiceWorkerRunningInfo& running_info = infos.begin()->second;
    EXPECT_EQ(service_worker_url, running_info.script_url);
    EXPECT_NE(rfh_2->GetProcess()->GetID(), running_info.render_process_id);
    EXPECT_EQ(rfh_1->GetProcess()->GetID(), running_info.render_process_id);
  }

  // Fetch something from the service worker.
  EXPECT_EQ(
      "hello from the service worker\n",
      EvalJs(rfh_2, "fetch('./hello_sw').then(response => response.text())"));

  // Send message to the service worker, and expect a reply.
  EXPECT_EQ("postMessage from the service worker",
            EvalJs(rfh_2, kPostMessageScript));

  // This test passes if the service worker still runs and responds correctly,
  // and |rfh_1| stays in the back-forward cache, and we're able to restore it
  // from the back-forward cache when we go back.
  EXPECT_TRUE(rfh_1->IsInBackForwardCache());
  web_contents()->GetController().GoBack();
  EXPECT_TRUE(WaitForLoadStop(web_contents()));
  EXPECT_EQ(rfh_1, current_frame_host());
}

// Regression test for https://crbug.com/590071818: verifies that if
// EvictBackForwardCachedControllee() synchronously cancels an in-flight
// back/forward cache restore whose teardown re-entrantly calls
// EvictBackForwardCachedControllees() on the same ServiceWorkerVersion and
// drops all external references to it, `this` stays alive until
// EvictBackForwardCachedControllee() returns and the controllee is not removed
// from `bfcached_controllee_map_` twice.
IN_PROC_BROWSER_TEST_F(
    ServiceWorkerBackForwardCacheAndKeepActiveFreezingBrowserTest,
    EvictBackForwardCachedControlleeReentrancy) {
  StartServerAndNavigateToSetup();

  GURL url_1(embedded_test_server()->GetURL(
      "/service_worker/create_service_worker.html"));
  GURL url_2(std::string(kChromeUIScheme) + "://" +
             std::string(kChromeUIGpuHost));

  EXPECT_TRUE(NavigateToURL(shell(), url_1));
  int64_t version_id = blink::mojom::kInvalidServiceWorkerVersionId;
  {
    WorkerRunningStatusObserver observer(public_context());
    EXPECT_EQ("DONE", EvalJs(current_frame_host(), "register('hello.js');"));
    observer.WaitUntilRunning();
    version_id = observer.version_id();
  }

  // Keep `pending_update_hint_count_` positive so the reload's post-load
  // `HintToUpdateServiceWorker()` does not call `ScheduleUpdate()` (which would
  // hold an extra reference in
  // `ServiceWorkerContextCore::protected_versions_`).
  RenderFrameHostImplWrapper rfh_0(current_frame_host());
  wrapper()->GetLiveVersion(version_id)->IncrementPendingUpdateHintCount();

  ReloadBlockUntilNavigationsComplete(shell(), 1);
  if (rfh_0.get() != current_frame_host()) {
    ASSERT_TRUE(rfh_0.WaitUntilRenderFrameDeleted());
  }
  RenderFrameHostImplWrapper rfh_1(current_frame_host());

  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(version_id);
  ASSERT_TRUE(version);
  scoped_refptr<ServiceWorkerRegistration> registration =
      wrapper()->GetLiveRegistration(version->registration_id());
  ASSERT_TRUE(registration);
  ASSERT_EQ(1u, version->controllee_map().size());
  base::WeakPtr<ServiceWorkerClient> controllee =
      version->controllee_map().begin()->second;
  ASSERT_TRUE(controllee);
  const std::string client_uuid = controllee->client_uuid();

  // Navigate cross-site so `rfh_1` enters the back/forward cache, and stop the
  // worker so `worker_host_` does not hold an extra reference to `version`.
  EXPECT_TRUE(NavigateToURL(shell(), url_2));
  ASSERT_TRUE(rfh_1->IsInBackForwardCache());
  ASSERT_TRUE(version->BFCacheContainsControllee(client_uuid));
  StopServiceWorker(version.get());
  controllee->HintToUpdateServiceWorker();

  // Start restoring `rfh_1` from the back/forward cache and defer commit.
  auto installer = std::make_unique<MockCommitDeferringConditionInstaller>(
      url_1, CommitDeferringCondition::Result::kDefer);
  web_contents()->GetController().GoBack();
  installer->WaitUntilInstalled();
  installer->condition().WaitUntilInvoked();

  // When cancelling the in-flight restore runs `DidFinishNavigation`
  // synchronously inside `EvictBackForwardCachedControllee()`, re-entrantly
  // invoke `EvictBackForwardCachedControllees()` (as `ActivateWaitingVersion()`
  // does) and drop all external references to `version` so only the stack
  // `protect` in `EvictBackForwardCachedControllee()` keeps it alive.
  ServiceWorkerVersion* raw_version = version.get();
  bool did_reenter = false;
  DidFinishNavigationObserver navigation_observer(
      web_contents(),
      base::BindLambdaForTesting([&](NavigationHandle* navigation_handle) {
        if (did_reenter) {
          return;
        }
        did_reenter = true;
        EXPECT_FALSE(navigation_handle->HasCommitted());
        installer.reset();
        version->EvictBackForwardCachedControllees(
            BackForwardCacheMetrics::NotRestoredReason::
                kServiceWorkerVersionActivation);
        registration->UnsetVersion(version.get());
        controllee->SetControllerRegistration(
            nullptr, /*notify_controllerchange=*/false);
        controllee->container_host()->version_object_manager().RemoveHost(
            version_id);
        EXPECT_FALSE(version->HasOneRef());
        version.reset();
        EXPECT_TRUE(raw_version->HasOneRef());
      }));
  raw_version->EvictBackForwardCachedControllee(
      controllee.get(),
      BackForwardCacheMetrics::NotRestoredReason::kServiceWorkerPostMessage);

  EXPECT_TRUE(did_reenter);
  EXPECT_FALSE(wrapper()->GetLiveVersion(version_id));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return web_contents()->GetLastCommittedURL() == url_1 &&
           !web_contents()->IsLoading();
  }));
  EXPECT_TRUE(rfh_1.WaitUntilRenderFrameDeleted());
}

// Regression test for https://crbug.com/590106543: notifying a back/forward
// cached controllee in `Doom()` can synchronously remove another cached
// controllee, which must not leave `Doom()` reading a freed map node.
IN_PROC_BROWSER_TEST_F(
    ServiceWorkerBackForwardCacheAndKeepActiveFreezingBrowserTest,
    DoomEvictingControlleeRemovesSiblingControllee) {
  StartServerAndNavigateToSetup();

  GURL url_1(embedded_test_server()->GetURL(
      "/service_worker/create_service_worker.html"));
  GURL url_2(std::string(kChromeUIScheme) + "://" +
             std::string(kChromeUIGpuHost));

  EXPECT_TRUE(NavigateToURL(shell(), url_1));
  int64_t version_id = blink::mojom::kInvalidServiceWorkerVersionId;
  {
    WorkerRunningStatusObserver observer(public_context());
    EXPECT_EQ("DONE", EvalJs(current_frame_host(), "register('hello.js');"));
    observer.WaitUntilRunning();
    version_id = observer.version_id();
  }
  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(version_id);
  ASSERT_TRUE(version);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return version->status() == ServiceWorkerVersion::ACTIVATED; }));
  scoped_refptr<ServiceWorkerRegistration> registration =
      wrapper()->GetLiveRegistration(version->registration_id());
  ASSERT_TRUE(registration);

  // Load two controlled pages in two windows.
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  Shell* shell_2 = Shell::CreateNewWindow(
      web_contents()->GetController().GetBrowserContext(), GURL(), nullptr,
      gfx::Size());
  EXPECT_TRUE(NavigateToURL(shell_2, url_1));
  ASSERT_EQ(2u, version->controllee_map().size());

  // Both controllee maps are ordered by client UUID, so `client_1` is visited
  // first in `Doom()`.
  base::WeakPtr<ServiceWorkerClient> client_1 =
      version->controllee_map().begin()->second;
  base::WeakPtr<ServiceWorkerClient> client_2 =
      std::next(version->controllee_map().begin())->second;
  ASSERT_TRUE(client_1);
  ASSERT_TRUE(client_2);
  const std::string uuid_2 = client_2->client_uuid();
  RenderFrameHostImplWrapper rfh_1(
      RenderFrameHostImpl::FromID(client_1->GetRenderFrameHostId()));
  ASSERT_TRUE(rfh_1.get());
  WebContents* contents_1 = WebContents::FromRenderFrameHost(rfh_1.get());

  // Put both pages in the back/forward cache.
  EXPECT_TRUE(NavigateToURL(shell(), url_2));
  EXPECT_TRUE(NavigateToURL(shell_2, url_2));
  ASSERT_TRUE(rfh_1->IsInBackForwardCache());
  ASSERT_TRUE(version->BFCacheContainsControllee(client_1->client_uuid()));
  ASSERT_TRUE(version->BFCacheContainsControllee(uuid_2));

  // Start restoring the first page and defer its commit. Defer before the
  // BFCache commit deferring condition, which re-checks eligibility and can
  // evict the page and restart the navigation before Doom() runs.
  auto installer = std::make_unique<MockCommitDeferringConditionInstaller>(
      url_1, CommitDeferringCondition::Result::kDefer,
      CommitDeferringConditionRunner::InsertOrder::kBefore);
  contents_1->GetController().GoBack();
  installer->WaitUntilInstalled();
  installer->condition().WaitUntilInvoked();

  // Notifying `client_1` evicts its page, which synchronously cancels the
  // restore. Removing `client_2` there stands in for the real chain (eviction
  // -> process release -> dedicated worker host deletion), and erases the next
  // `bfcached_controllee_map_` node while `Doom()` iterates over it.
  bool removed_sibling = false;
  DidFinishNavigationObserver navigation_observer(
      contents_1,
      base::BindLambdaForTesting([&](NavigationHandle* navigation_handle) {
        if (removed_sibling) {
          return;
        }
        removed_sibling = true;
        EXPECT_FALSE(navigation_handle->HasCommitted());
        installer.reset();
        client_2->SetControllerRegistration(nullptr,
                                            /*notify_controllerchange=*/false);
      }));

  registration->UnsetVersion(version.get());
  version->Doom();

  EXPECT_TRUE(removed_sibling);
  EXPECT_EQ(ServiceWorkerVersion::REDUNDANT, version->status());
  EXPECT_FALSE(version->BFCacheContainsControllee(uuid_2));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return contents_1->GetLastCommittedURL() == url_1 &&
           !contents_1->IsLoading();
  }));
  EXPECT_TRUE(rfh_1.WaitUntilRenderFrameDeleted());
}

// Tests with BackForwardCache enabled.
class ServiceWorkerBackForwardCacheBrowserTest
    : public ServiceWorkerBrowserTest {
 protected:
  ServiceWorkerBackForwardCacheBrowserTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        features::kBackForwardCache, {});
  }

  RenderFrameHostImpl* current_frame_host() {
    return static_cast<WebContentsImpl*>(shell()->web_contents())
        ->GetPrimaryFrameTree()
        .root()
        ->current_frame_host();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Fails on Android. https://crbug.com/1216619
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_EvictionOfBackForwardCacheWithMultipleServiceWorkers \
  DISABLED_EvictionOfBackForwardCacheWithMultipleServiceWorkers
#else
#define MAYBE_EvictionOfBackForwardCacheWithMultipleServiceWorkers \
  EvictionOfBackForwardCacheWithMultipleServiceWorkers
#endif

// Regression test for https://crbug.com/1212618.
IN_PROC_BROWSER_TEST_F(
    ServiceWorkerBackForwardCacheBrowserTest,
    MAYBE_EvictionOfBackForwardCacheWithMultipleServiceWorkers) {
  StartServerAndNavigateToSetup();

  ASSERT_TRUE(NavigateToURL(shell(),
                            embedded_test_server()->GetURL(
                                "/service_worker/create_service_worker.html")));
  auto rfh = RenderFrameHostImplWrapper(current_frame_host());

  int first_worker_version_id;

  {
    // Register the first service worker.
    WorkerRunningStatusObserver observer(public_context());
    EXPECT_EQ(
        "DONE",
        EvalJs(current_frame_host(),
               "register('skip_waiting_and_clients_claim_worker.js', '/');"));
    observer.WaitUntilRunning();
    first_worker_version_id = observer.version_id();
  }

  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/service_worker/"
                                              "create_service_worker.html?1")));
  EXPECT_TRUE(rfh->IsInBackForwardCache());

  {
    // Register the second service worker. `rfh` and the current frame host
    // will be controlled by this new service worker. It doesn't await for
    // navigator.serviceWorker.ready.
    WorkerRunningStatusObserver observer(public_context());
    EXPECT_EQ("DONE",
              EvalJs(current_frame_host(),
                     "registerWithoutAwaitingReady('clients_claim_worker.js', "
                     "'/service_worker/');"));
    observer.WaitUntilRunning();
  }

  {
    // `update()` invokes ServiceWorkerContainerHost::UpdateController() which
    // should updates controllees for the first service worker version and the
    // second service worker version. It will cause the BFCache eviction and
    // which causes the ServiceWorkerContainerHost to be destroyed.
    WorkerClientDestroyedObserver observer(wrapper());
    EXPECT_EQ("DONE", EvalJs(current_frame_host(), "update('/');"));
    observer.WaitUntilDestroyed();
  }

  // Try to evict back forward cached controllees in the first service worker
  // version. Since the ServiceWorkerContainerHost has been destroyed, it should
  // have been removed from the first service worker's controllee map. If it
  // hasn't, then calling version->EvictBackForwardCacheControllees() will do a
  // UAF.
  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(first_worker_version_id);
  version->EvictBackForwardCachedControllees(
      BackForwardCacheMetrics::NotRestoredReason::kUnknown);

  {
    base::RunLoop loop;
    GURL url = embedded_test_server()->GetURL("/");
    const blink::StorageKey key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(url));
    public_context()->UnregisterServiceWorker(
        url, key,
        base::BindOnce(&ExpectUnregisterResultAndRun,
                       blink::ServiceWorkerStatusCode::kOk,
                       loop.QuitClosure()));
    loop.Run();
  }
}

class ServiceWorkerBrowserTestWithStoragePartitioning
    : public base::test::WithFeatureOverride,
      public ServiceWorkerBrowserTest {
 public:
  ServiceWorkerBrowserTestWithStoragePartitioning()
      : base::test::WithFeatureOverride(
            net::features::kThirdPartyStoragePartitioning) {}
  bool ThirdPartyStoragePartitioningEnabled() const {
    return IsParamFeatureEnabled();
  }

  WebContentsImpl* web_contents() const {
    return static_cast<WebContentsImpl*>(shell()->web_contents());
  }

  void SetUpOnMainThread() override {
    ServiceWorkerBrowserTest::SetUpOnMainThread();

    host_resolver()->AddRule("*", "127.0.0.1");
    SetupCrossSiteRedirector(embedded_test_server());
    embedded_test_server()->StartAcceptingConnections();
  }

  std::vector<GURL> GetClientURLsForStorageKey(const blink::StorageKey& key) {
    std::vector<GURL> urls;
    for (auto it = wrapper()
                       ->context()
                       ->service_worker_client_owner()
                       .GetServiceWorkerClients(
                           key, /*include_reserved_clients=*/true,
                           /*include_back_forward_cached_clients=*/false);
         !it.IsAtEnd(); ++it) {
      urls.push_back(it->url());
    }
    return urls;
  }

  void RunTestWithWorkers(const std::string& worker_attribute) {
    GURL main_url(embedded_test_server()->GetURL(
        "a.com", "/cross_site_iframe_factory.html?a{" + worker_attribute +
                     "}(b(a{" + worker_attribute + "}))"));
    GURL main_worker_url(embedded_test_server()->GetURL(
        "a.com", "/workers/empty.js?a{" + worker_attribute + "}(b(a{" +
                     worker_attribute + "}))"));
    GURL child_url(embedded_test_server()->GetURL(
        "b.com", "/cross_site_iframe_factory.html?b(a%7B" + worker_attribute +
                     "%7D())"));
    GURL grandchild_url(embedded_test_server()->GetURL(
        "a.com",
        "/cross_site_iframe_factory.html?a%7B" + worker_attribute + "%7D()"));
    GURL grandchild_worker_url(embedded_test_server()->GetURL(
        "a.com", "/workers/empty.js?a{" + worker_attribute + "}()"));
    ASSERT_TRUE(NavigateToURL(shell(), main_url));

    RenderFrameHostImpl* root_rfh = web_contents()->GetPrimaryMainFrame();

    // Check root document setup. The StorageKey at the root should be the same
    // regardless of if `kThirdPartyStoragePartitioning` is enabled.
    auto root_storage_key =
        blink::StorageKey::CreateFirstParty(url::Origin::Create(main_url));
    EXPECT_EQ(root_storage_key, root_rfh->GetStorageKey());

    if (ThirdPartyStoragePartitioningEnabled()) {
      // With storage partitioning enabled, the three different frames should
      // each have a different storage key when no host permissions are set.
      EXPECT_THAT(GetClientURLsForStorageKey(root_storage_key),
                  testing::UnorderedElementsAre(main_url, main_worker_url));
      EXPECT_THAT(GetClientURLsForStorageKey(blink::StorageKey::Create(
                      url::Origin::Create(child_url),
                      net::SchemefulSite(root_rfh->GetLastCommittedOrigin()),
                      blink::mojom::AncestorChainBit::kCrossSite)),
                  testing::UnorderedElementsAre(child_url));
      EXPECT_THAT(
          GetClientURLsForStorageKey(blink::StorageKey::Create(
              url::Origin::Create(grandchild_url),
              net::SchemefulSite(root_rfh->GetLastCommittedOrigin()),
              blink::mojom::AncestorChainBit::kCrossSite)),
          testing::UnorderedElementsAre(grandchild_url, grandchild_worker_url));
    } else {
      // With storage partitioning disabled, main frame and grand child should
      // use the same storage key.
      EXPECT_THAT(
          GetClientURLsForStorageKey(root_storage_key),
          testing::UnorderedElementsAre(main_url, main_worker_url,
                                        grandchild_url, grandchild_worker_url));
      EXPECT_THAT(
          GetClientURLsForStorageKey(blink::StorageKey::CreateFirstParty(
              url::Origin::Create(child_url))),
          testing::UnorderedElementsAre(child_url));
    }

    // Give host permissions for b.com (child_rfh) to a.com (root_rfh).
    {
      std::vector<network::mojom::CorsOriginPatternPtr> patterns;
      base::RunLoop run_loop;
      patterns.push_back(network::mojom::CorsOriginPattern::New(
          "http", "b.com", 0,
          network::mojom::CorsDomainMatchMode::kAllowSubdomains,
          network::mojom::CorsPortMatchMode::kAllowAnyPort,
          network::mojom::CorsOriginAccessMatchPriority::kDefaultPriority));
      CorsOriginPatternSetter::Set(
          root_rfh->GetBrowserContext(), root_rfh->GetLastCommittedOrigin(),
          std::move(patterns), {}, run_loop.QuitClosure());
      run_loop.Run();
    }
    // Navigate main host to re-calculate StorageKey calculation.
    EXPECT_TRUE(NavigateToURL(shell(), main_url));
    root_rfh = web_contents()->GetPrimaryMainFrame();

    // root_rfh's storage key should not have changed.
    EXPECT_EQ(root_storage_key, root_rfh->GetStorageKey());

    if (ThirdPartyStoragePartitioningEnabled()) {
      EXPECT_THAT(GetClientURLsForStorageKey(root_storage_key),
                  testing::UnorderedElementsAre(main_url, main_worker_url));
      // With storage partitioning enabled, the child frame should now have a
      // top level StorageKey because it is the direct child of the root
      // document and the root has host permissions to it.
      EXPECT_THAT(GetClientURLsForStorageKey(blink::StorageKey::Create(
                      url::Origin::Create(child_url),
                      net::SchemefulSite(url::Origin::Create(child_url)),
                      blink::mojom::AncestorChainBit::kSameSite)),
                  testing::UnorderedElementsAre(child_url));
      // Similarly the grandchild document should now use the child document's
      // origin as the top level site.
      EXPECT_THAT(
          GetClientURLsForStorageKey(blink::StorageKey::Create(
              url::Origin::Create(grandchild_url),
              net::SchemefulSite(url::Origin::Create(child_url)),
              blink::mojom::AncestorChainBit::kCrossSite)),
          testing::UnorderedElementsAre(grandchild_url, grandchild_worker_url));
    } else {
      // With storage partitioning disabled, main frame and grand child should
      // use the same storage key, and generally storage keys are only dependent
      // on the origin.
      EXPECT_THAT(
          GetClientURLsForStorageKey(root_storage_key),
          testing::UnorderedElementsAre(main_url, main_worker_url,
                                        grandchild_url, grandchild_worker_url));
      EXPECT_THAT(
          GetClientURLsForStorageKey(blink::StorageKey::CreateFirstParty(
              url::Origin::Create(child_url))),
          testing::UnorderedElementsAre(child_url));
    }
  }
};

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    ServiceWorkerBrowserTestWithStoragePartitioning);

// http://crbug.com/1385779
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_ANDROID)
#define MAYBE_StorageKeyWithHostPermissionsWithDedicatedWorkers \
  DISABLED_StorageKeyWithHostPermissionsWithDedicatedWorkers
#else
#define MAYBE_StorageKeyWithHostPermissionsWithDedicatedWorkers \
  StorageKeyWithHostPermissionsWithDedicatedWorkers
#endif
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerBrowserTestWithStoragePartitioning,
    MAYBE_StorageKeyWithHostPermissionsWithDedicatedWorkers) {
  RunTestWithWorkers("with-worker");
}

// Android does not have Shared Workers, so skip the shared worker test.
#if !BUILDFLAG(IS_ANDROID)
// http://crbug.com/1385779
#if BUILDFLAG(IS_MAC)
#define MAYBE_StorageKeyWithHostPermissionsWithSharedWorkers \
  DISABLED_StorageKeyWithHostPermissionsWithSharedWorkers
#else
#define MAYBE_StorageKeyWithHostPermissionsWithSharedWorkers \
  StorageKeyWithHostPermissionsWithSharedWorkers
#endif  // BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_P(ServiceWorkerBrowserTestWithStoragePartitioning,
                       MAYBE_StorageKeyWithHostPermissionsWithSharedWorkers) {
  RunTestWithWorkers("with-shared-worker");
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, WarmUpAndStartServiceWorker) {
  base::HistogramTester histogram_tester;
  StartServerAndNavigateToSetup();
  const GURL create_service_worker_url(embedded_test_server()->GetURL(
      "/service_worker/create_service_worker.html"));
  const GURL out_scope_url(embedded_test_server()->GetURL("/empty.html"));
  const GURL in_scope_url(
      embedded_test_server()->GetURL("/service_worker/empty.html"));

  // Register a service worker.
  WorkerRunningStatusObserver observer1(public_context());
  EXPECT_TRUE(NavigateToURL(shell(), create_service_worker_url));
  EXPECT_EQ("DONE", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                           "register('fetch_event_respond_with_fetch.js');"));
  observer1.WaitUntilRunning();

  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer1.version_id());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());
  EXPECT_EQ(1, version->embedded_worker()->restart_count());

  // Stop the current running service worker.
  StopServiceWorker(version.get());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());

  // Navigate away from the service worker's scope.
  EXPECT_TRUE(NavigateToURL(shell(), out_scope_url));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());
  EXPECT_FALSE(version->timeout_timer_.IsRunning());
  EXPECT_FALSE(version->embedded_worker()->pause_initializing_global_scope());

  // Warm-up ServiceWorker. The script should be loaded without evaluating the
  // script.
  EXPECT_FALSE(version->IsWarmedUp());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            WarmUpServiceWorker(version.get()));
  EXPECT_TRUE(version->IsWarmedUp());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStarting, version->running_status());
  EXPECT_EQ(EmbeddedWorkerInstance::StartingPhase::SCRIPT_LOADED,
            version->embedded_worker()->starting_phase());
  EXPECT_TRUE(version->embedded_worker()->pause_initializing_global_scope());
  EXPECT_TRUE(version->timeout_timer_.IsRunning());
  const int restart_count_on_warm_up =
      version->embedded_worker()->restart_count();
  EXPECT_EQ(2, restart_count_on_warm_up);
  base::TimeTicks warm_up_start_time = version->start_time_;

  // 2nd ServiceWorker warm-up doesn't change anything except `start_time_`.
  EXPECT_TRUE(version->IsWarmedUp());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            WarmUpServiceWorker(version.get()));
  EXPECT_TRUE(version->IsWarmedUp());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStarting, version->running_status());
  EXPECT_EQ(EmbeddedWorkerInstance::StartingPhase::SCRIPT_LOADED,
            version->embedded_worker()->starting_phase());
  EXPECT_TRUE(version->embedded_worker()->pause_initializing_global_scope());
  EXPECT_TRUE(version->timeout_timer_.IsRunning());
  EXPECT_EQ(restart_count_on_warm_up,
            version->embedded_worker()->restart_count());
  // The 2nd ServiceWorker warm-up reset `start_time_` to be more recent time.
  EXPECT_LT(warm_up_start_time, version->start_time_);

  // Navigate to Service Worker controlled page.
  WorkerRunningStatusObserver observer2(public_context());
  shell()->LoadURL(in_scope_url);
  observer2.WaitUntilRunning();

  // The restart_count doesn't change because there is a warmed-up service
  // worker.
  EXPECT_EQ(restart_count_on_warm_up,
            version->embedded_worker()->restart_count());
  EXPECT_FALSE(version->embedded_worker()->pause_initializing_global_scope());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());
  histogram_tester.ExpectBucketCount(
      "ServiceWorker.StartWorker.Purpose",
      static_cast<int>(ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME), 1);
  histogram_tester.ExpectBucketCount(
      "ServiceWorker.StartWorker.StatusByPurpose_FETCH_MAIN_FRAME",
      static_cast<int>(blink::ServiceWorkerStatusCode::kOk), 1);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, WarmUpWorkerAndTimeout) {
  base::HistogramTester histogram_tester;
  StartServerAndNavigateToSetup();
  const GURL create_service_worker_url(embedded_test_server()->GetURL(
      "/service_worker/create_service_worker.html"));
  const GURL out_scope_url(embedded_test_server()->GetURL("/empty.html"));
  const GURL in_scope_url(
      embedded_test_server()->GetURL("/service_worker/empty.html"));

  // Register a service worker.
  WorkerRunningStatusObserver observer1(public_context());
  EXPECT_TRUE(NavigateToURL(shell(), create_service_worker_url));
  EXPECT_EQ("DONE", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                           "register('fetch_event_respond_with_fetch.js');"));
  observer1.WaitUntilRunning();

  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer1.version_id());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());
  EXPECT_EQ(1, version->embedded_worker()->restart_count());

  // Stop the current running service worker.
  StopServiceWorker(version.get());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());

  // Navigate away from the service worker's scope.
  EXPECT_TRUE(NavigateToURL(shell(), out_scope_url));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());
  EXPECT_FALSE(version->timeout_timer_.IsRunning());

  // Warm-up ServiceWorker. The script should be loaded without evaluating the
  // script.
  EXPECT_FALSE(version->IsWarmedUp());
  EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk,
            WarmUpServiceWorker(version.get()));
  EXPECT_TRUE(version->IsWarmedUp());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStarting, version->running_status());
  EXPECT_EQ(EmbeddedWorkerInstance::StartingPhase::SCRIPT_LOADED,
            version->embedded_worker()->starting_phase());
  EXPECT_TRUE(version->embedded_worker()->pause_initializing_global_scope());
  EXPECT_EQ(2, version->embedded_worker()->restart_count());

  // Simulate timeout.
  EXPECT_TRUE(version->timeout_timer_.IsRunning());
  version->start_time_ =
      base::TimeTicks::Now() -
      blink::features::kSpeculativeServiceWorkerWarmUpDuration.Get() -
      base::Minutes(1);
  version->timeout_timer_.user_task().Run();
  while (version->running_status() != blink::EmbeddedWorkerStatus::kStopped) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());
  EXPECT_FALSE(version->embedded_worker()->pause_initializing_global_scope());
  EXPECT_EQ(2, version->embedded_worker()->restart_count());

  // Navigate to Service Worker controlled page.
  WorkerRunningStatusObserver observer2(public_context());
  shell()->LoadURL(in_scope_url);
  observer2.WaitUntilRunning();

  EXPECT_EQ(3, version->embedded_worker()->restart_count());
  EXPECT_FALSE(version->embedded_worker()->pause_initializing_global_scope());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());
  histogram_tester.ExpectBucketCount(
      "ServiceWorker.StartWorker.Purpose",
      static_cast<int>(ServiceWorkerMetrics::EventType::FETCH_MAIN_FRAME), 1);
  histogram_tester.ExpectBucketCount(
      "ServiceWorker.StartWorker.StatusByPurpose_FETCH_MAIN_FRAME",
      static_cast<int>(blink::ServiceWorkerStatusCode::kOk), 1);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest, WarmUpWorkerTwice) {
  StartServerAndNavigateToSetup();
  const GURL create_service_worker_url(embedded_test_server()->GetURL(
      "/service_worker/create_service_worker.html"));
  const GURL out_scope_url(embedded_test_server()->GetURL("/empty.html"));
  const GURL in_scope_url(
      embedded_test_server()->GetURL("/service_worker/empty.html"));

  // Register a service worker.
  WorkerRunningStatusObserver observer1(public_context());
  EXPECT_TRUE(NavigateToURL(shell(), create_service_worker_url));
  EXPECT_EQ("DONE", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                           "register('fetch_event_respond_with_fetch.js');"));
  observer1.WaitUntilRunning();

  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer1.version_id());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());
  EXPECT_EQ(1, version->embedded_worker()->restart_count());

  // Stop ServiceWorker
  StopServiceWorker(version.get());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());
  EXPECT_FALSE(version->timeout_timer_.IsRunning());

  // Warm-up ServiceWorker.
  EXPECT_FALSE(version->IsWarmedUp());
  EXPECT_TRUE(WarmUpServiceWorker(*public_context(), in_scope_url));
  EXPECT_TRUE(version->IsWarmedUp());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStarting, version->running_status());

  // Stop ServiceWorker
  StopServiceWorker(version.get());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());
  EXPECT_FALSE(version->timeout_timer_.IsRunning());

  // Warm-up ServiceWorker again.
  EXPECT_FALSE(version->IsWarmedUp());
  EXPECT_TRUE(WarmUpServiceWorker(*public_context(), in_scope_url));
  EXPECT_TRUE(version->IsWarmedUp());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStarting, version->running_status());

  // Stop ServiceWorker
  StopServiceWorker(version.get());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());
  EXPECT_FALSE(version->timeout_timer_.IsRunning());
}

// This is a test class to verify an optimization to speculatively
// warm-up a service worker.
class ServiceWorkerWarmUpBrowserTestBase : public ServiceWorkerBrowserTest {
 public:
  ServiceWorkerWarmUpBrowserTestBase() = default;
  ~ServiceWorkerWarmUpBrowserTestBase() override = default;

  void SetUpOnMainThread() override {
    ServiceWorkerBrowserTest::SetUpOnMainThread();
    StartServerAndNavigateToSetup();
  }

  WebContents* web_contents() const { return shell()->web_contents(); }

  RenderFrameHost* GetPrimaryMainFrame() {
    return web_contents()->GetPrimaryMainFrame();
  }

  scoped_refptr<ServiceWorkerVersion> RegisterServiceWorker(const GURL& url,
                                                            const GURL& scope) {
    // Register a service worker.
    WorkerRunningStatusObserver observer1(public_context());
    EXPECT_TRUE(NavigateToURL(shell(), url));
    const std::string_view script = R"(
      (async () => {
        await navigator.serviceWorker.register('fetch_event.js', {scope: $1});
        await navigator.serviceWorker.ready;
        return 'DONE';
      })();
    )";
    EXPECT_EQ("DONE", EvalJs(GetPrimaryMainFrame(), JsReplace(script, scope)));
    observer1.WaitUntilRunning();

    scoped_refptr<ServiceWorkerVersion> version =
        wrapper()->GetLiveVersion(observer1.version_id());
    EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

    // Stop the current running service worker.
    StopServiceWorker(version.get());
    EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());
    return version;
  }

  void AddAnchor(const std::string& id, const GURL& url) {
    const std::string_view script = R"(
      const a = document.createElement('a');
      a.id = $1;
      a.href = $2;
      a.innerText = $1;
      document.body.appendChild(a);
    )";
    EXPECT_TRUE(ExecJs(GetPrimaryMainFrame(), JsReplace(script, id, url)));
    base::RunLoop().RunUntilIdle();
  }
};

// Pointer triggered ServiceWorkerWarmUp is not currently available on Android.
#if !BUILDFLAG(IS_ANDROID)

struct ServiceWorkerWarmUpByPointerBrowserTestParam {
  bool enable_warm_up_by_pointerover;
  bool enable_warm_up_by_pointerdown;
};

// This is a test class to verify an optimization to speculatively
// warm-up a service worker by pointer.
class ServiceWorkerWarmUpByPointerBrowserTest
    : public ServiceWorkerWarmUpBrowserTestBase,
      public testing::WithParamInterface<
          ServiceWorkerWarmUpByPointerBrowserTestParam> {
 public:
  ServiceWorkerWarmUpByPointerBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{blink::features::kSpeculativeServiceWorkerWarmUp,
          {
              {blink::features::kSpeculativeServiceWorkerWarmUpMaxCount.name,
               "10"},
              {blink::features::kSpeculativeServiceWorkerWarmUpOnPointerover
                   .name,
               base::ToString(GetParam().enable_warm_up_by_pointerover)},
              {blink::features::kSpeculativeServiceWorkerWarmUpOnPointerdown
                   .name,
               base::ToString(GetParam().enable_warm_up_by_pointerdown)},
          }}},
        {});
  }
  ~ServiceWorkerWarmUpByPointerBrowserTest() override = default;

  void SimulateMouseEventAndWait(blink::WebInputEvent::Type type,
                                 blink::WebMouseEvent::Button button,
                                 const gfx::Point& point) {
    base::RunLoop().RunUntilIdle();
    InputEventAckWaiter waiter(
        web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost(), type);
    SimulateMouseEvent(web_contents(), type, button, point);
    waiter.Wait();
    RunUntilInputProcessed(static_cast<WebContentsImpl*>(web_contents())
                               ->GetRenderWidgetHostWithPageFocus());
  }

  void SimulateMouseMoveWithElementIdAndWait(const std::string& id) {
    gfx::Point point = gfx::ToFlooredPoint(
        GetCenterCoordinatesOfElementWithId(web_contents(), id));
    SimulateMouseEventAndWait(blink::WebMouseEvent::Type::kMouseMove,
                              blink::WebMouseEvent::Button::kNoButton, point);
  }

  void SimulateMouseDownWithElementIdAndWait(const std::string& id) {
    gfx::Point point = gfx::ToFlooredPoint(
        GetCenterCoordinatesOfElementWithId(web_contents(), id));
    SimulateMouseEventAndWait(blink::WebMouseEvent::Type::kMouseDown,
                              blink::WebMouseEvent::Button::kLeft, point);
  }

  void WaitForWarmedUp(const ServiceWorkerVersion& version) {
    base::RunLoop run_loop;
    while (!version.IsWarmedUp()) {
      run_loop.RunUntilIdle();
    }
  }

  void RunUntilInputProcessed(RenderWidgetHost* host) {
    base::RunLoop run_loop;
    RenderWidgetHostImpl::From(host)->WaitForInputProcessed(
        run_loop.QuitClosure());
    run_loop.Run();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

const ServiceWorkerWarmUpByPointerBrowserTestParam
    kServiceWorkerWarmUpByPointerBrowserTestParams[] = {
        {
            .enable_warm_up_by_pointerover = true,
            .enable_warm_up_by_pointerdown = false,
        },
        {
            .enable_warm_up_by_pointerover = false,
            .enable_warm_up_by_pointerdown = true,
        },
        {
            .enable_warm_up_by_pointerover = true,
            .enable_warm_up_by_pointerdown = true,
        },
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerWarmUpByPointerBrowserTest,
    testing::ValuesIn(kServiceWorkerWarmUpByPointerBrowserTestParams));

IN_PROC_BROWSER_TEST_P(ServiceWorkerWarmUpByPointerBrowserTest,
                       PointeroverOrPointerdownWillWarmUpServiceWorker) {
  const GURL in_scope_url(
      embedded_test_server()->GetURL("/service_worker/empty.html"));
  const GURL out_scope_url(embedded_test_server()->GetURL("/empty.html"));

  scoped_refptr<ServiceWorkerVersion> version =
      RegisterServiceWorker(in_scope_url, in_scope_url);

  // Navigate away from the service worker's scope.
  EXPECT_TRUE(NavigateToURL(shell(), out_scope_url));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());

  AddAnchor("in_scope_url", in_scope_url);
  AddAnchor("out_scope_url", out_scope_url);

  // To ensure that the pointerover event is triggered, move the pointer away
  // from the anchor area.
  SimulateMouseEventAndWait(blink::WebMouseEvent::Type::kMouseMove,
                            blink::WebMouseEvent::Button::kNoButton,
                            gfx::Point(0, 0));

  SimulateMouseMoveWithElementIdAndWait("out_scope_url");
  SimulateMouseMoveWithElementIdAndWait("in_scope_url");

  if (GetParam().enable_warm_up_by_pointerdown) {
    SimulateMouseDownWithElementIdAndWait("in_scope_url");
  }

  WaitForWarmedUp(*version);
}

#endif  // !BUILDFLAG(IS_ANDROID)

class ServiceWorkerSkipEmptyFetchHandlerBrowserTest
    : public ServiceWorkerBrowserTest {
 public:
  ServiceWorkerSkipEmptyFetchHandlerBrowserTest() {
    ServiceWorkerControlleeRequestHandler::
        SetStartServiceWorkerForEmptyFetchHandlerDurationForTesting(0);
  }
  ~ServiceWorkerSkipEmptyFetchHandlerBrowserTest() override = default;

  WebContents* web_contents() const { return shell()->web_contents(); }

  RenderFrameHost* GetPrimaryMainFrame() {
    return web_contents()->GetPrimaryMainFrame();
  }

 protected:
  void SetUpOnMainThread() override {
    ServiceWorkerBrowserTest::SetUpOnMainThread();
    StartServerAndNavigateToSetup();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ServiceWorkerSkipEmptyFetchHandlerBrowserTest,
                       HasNotSkippedMetrics) {
  base::HistogramTester tester;

  const GURL create_service_worker_url(embedded_test_server()->GetURL(
      "/service_worker/create_service_worker.html"));
  const GURL out_scope_url(embedded_test_server()->GetURL("/empty.html"));
  const GURL in_scope_url(
      embedded_test_server()->GetURL("/service_worker/empty.html"));

  // Register a service worker.
  WorkerRunningStatusObserver observer(public_context());
  EXPECT_TRUE(NavigateToURL(shell(), create_service_worker_url));
  EXPECT_EQ(
      "DONE",
      EvalJs(GetPrimaryMainFrame(),
             "register('/service_worker/fetch_event_respond_with_fetch.js')"));
  observer.WaitUntilRunning();
  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer.version_id());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  // Stop the current running service worker.
  StopServiceWorker(version.get());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());

  // Navigate away from the service worker's scope.
  EXPECT_TRUE(NavigateToURL(shell(), out_scope_url));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());

  // Conduct a main resource load.
  EXPECT_TRUE(NavigateToURL(shell(), in_scope_url));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  tester.ExpectUniqueSample("ServiceWorker.FetchHandler.SkipReason",
                            ServiceWorkerControlleeRequestHandler::
                                FetchHandlerSkipReason::kNotSkipped,
                            1);
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// TODO(crbug.com/332989700): Disabled due to flakiness on Mac and Linux.
#define MAYBE_HasSkippedForEmptyFetchHandlerMetrics \
  DISABLED_HasSkippedForEmptyFetchHandlerMetrics
#else
#define MAYBE_HasSkippedForEmptyFetchHandlerMetrics \
  HasSkippedForEmptyFetchHandlerMetrics
#endif
IN_PROC_BROWSER_TEST_F(ServiceWorkerSkipEmptyFetchHandlerBrowserTest,
                       MAYBE_HasSkippedForEmptyFetchHandlerMetrics) {
  base::HistogramTester tester;

  const GURL create_service_worker_url(embedded_test_server()->GetURL(
      "/service_worker/create_service_worker.html"));
  const GURL out_scope_url(embedded_test_server()->GetURL("/empty.html"));
  const GURL in_scope_url(
      embedded_test_server()->GetURL("/service_worker/empty.html"));

  // Register a service worker.
  WorkerRunningStatusObserver observer1(public_context());
  EXPECT_TRUE(NavigateToURL(shell(), create_service_worker_url));
  EXPECT_EQ("DONE", EvalJs(GetPrimaryMainFrame(),
                           "register('/service_worker/empty_fetch_event.js')"));
  observer1.WaitUntilRunning();
  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer1.version_id());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  // Stop the current running service worker.
  StopServiceWorker(version.get());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());

  // Navigate away from the service worker's scope.
  EXPECT_TRUE(NavigateToURL(shell(), out_scope_url));
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());

  // Conduct a main resource load.
  WorkerRunningStatusObserver observer2(public_context());
  EXPECT_TRUE(NavigateToURL(shell(), in_scope_url));

  // The service worker is started while the fetch handler is skipped.
  observer2.WaitUntilRunning();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());
  tester.ExpectUniqueSample(
      "ServiceWorker.FetchHandler.SkipReason",
      ServiceWorkerControlleeRequestHandler::FetchHandlerSkipReason::
          kSkippedForEmptyFetchHandler,
      1);
}

// Browser test for the Static Routing API's `race-network-and-fetch-handler`
// source.
class ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest
    : public ServiceWorkerBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  static constexpr char kSwScriptUrl[] =
      "/service_worker/static_router_race_match_all.js";

  ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest()
      : https_server_(std::make_unique<net::EmbeddedTestServer>(
            net::EmbeddedTestServer::TYPE_HTTPS)) {
    RaceNetworkRequestWriteBufferManager::SetDataPipeCapacityBytesForTesting(
        1024);
  }
  ~ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest()
      override = default;

  WebContents* web_contents() const { return shell()->web_contents(); }

  RenderFrameHost* GetPrimaryMainFrame() {
    return web_contents()->GetPrimaryMainFrame();
  }

  scoped_refptr<ServiceWorkerVersion> SetupAndRegisterServiceWorker() {
    scoped_refptr<ServiceWorkerVersion> version =
        SetupAndRegisterServiceWorkerInternal(kSwScriptUrl);

    // Remove any UKMs recorded during setup
    test_ukm_recorder().Purge();
    return version;
  }

  scoped_refptr<ServiceWorkerVersion>
  SetupAndRegisterServiceWorkerWithHTTPSServer() {
    return RegisterRaceNetworkRequestServiceWorker(https_server(),
                                                   kSwScriptUrl);
  }

  EvalJsResult GetInnerText() {
    // This script asks the service worker what fetch events it saw.
    return EvalJs(GetPrimaryMainFrame(), "document.body.innerText;");
  }

  int GetRequestCount(const std::string& relative_url) const {
    base::AutoLock auto_lock(request_log_lock_);
    const auto& it = request_log_.find(relative_url);
    if (it == request_log_.end()) {
      return 0;
    }
    return it->second.size();
  }

  net::EmbeddedTestServer* https_server() { return https_server_.get(); }

  ukm::TestAutoSetUkmRecorder& test_ukm_recorder() {
    return *test_ukm_recorder_;
  }

 protected:
  void SetUpOnMainThread() override {
    ServiceWorkerBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server()->ServeFilesFromSourceDirectory("content/test/data");
    RegisterRequestMonitorForRequestCount(embedded_test_server());
    RegisterRequestMonitorForRequestCount(https_server());
    RegisterRequestHandlerForSlowResponsePage(embedded_test_server());
    RegisterRequestHandlerForSlowResponsePage(https_server());
    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

  scoped_refptr<ServiceWorkerVersion> SetupAndRegisterServiceWorkerInternal(
      const std::string& script_url) {
    StartServerAndNavigateToSetup();
    return RegisterRaceNetworkRequestServiceWorker(embedded_test_server(),
                                                   script_url);
  }

  bool IsProcessHtmlDataImmediatelyEnabled() { return GetParam(); }

 private:
  void RegisterRequestHandlerForSlowResponsePage(
      net::EmbeddedTestServer* test_server) {
    test_server->RegisterRequestHandler(base::BindRepeating(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (!request.GetURL().GetPath().contains(
                  "/service_worker/mock_response") &&
              !request.GetURL().GetPath().contains("/service_worker/no_race")) {
            return nullptr;
          }

          if (request.GetURL().GetQuery().contains("server_close_socket")) {
            return std::make_unique<net::test_server::RawHttpResponse>("", "");
          }

          const bool is_slow =
              request.GetURL().GetQuery().contains("server_slow");
          auto http_response =
              is_slow ? std::make_unique<net::test_server::DelayedHttpResponse>(
                            base::Seconds(2))
                      : std::make_unique<net::test_server::BasicHttpResponse>();

          if (request.GetURL().GetQuery().contains("server_allow_cors")) {
            http_response->AddCustomHeader("Access-Control-Allow-Origin", "*");
            http_response->AddCustomHeader("Access-Control-Expose-Headers",
                                           "X-Response-From");
            http_response->AddCustomHeader("X-Response-From", "network");
          }

          std::string redirect_location;
          if (net::GetValueForKeyInQuery(request.GetURL(), "redirect_location",
                                         &redirect_location)) {
            http_response->set_code(net::HTTP_FOUND);
            http_response->AddCustomHeader("Location", redirect_location);
            return http_response;
          }

          const char kQueryForRedirect[] = "server_redirect";
          if (request.GetURL().GetQuery().contains(kQueryForRedirect)) {
            http_response->set_code(net::HTTP_TEMPORARY_REDIRECT);

            const int pos = request.GetURL().GetQuery().find(kQueryForRedirect);
            const int len = strlen(kQueryForRedirect);
            const std::string new_query =
                request.GetURL().GetQuery().erase(pos, len);

            http_response->AddCustomHeader(
                "Location", request.GetURL().GetPath() + "?" + new_query);
            return http_response;
          }

          if (!request.GetURL().GetQuery().contains(
                  "server_unknown_mime_type")) {
            http_response->set_content_type("text/plain");
          }

          if (request.GetURL().GetQuery().contains("server_large_data")) {
            // The data pipe buffer size created for the RaceNetworkRequest test
            // is 1024 byte. Set large data to overflow the buffer.
            http_response->set_content(std::string(1024 * 3, 'A'));
            http_response->set_code(net::HTTP_OK);
            http_response->AddCustomHeader(
                "X-Response-From", "race-network-request-with-large-data");
            return http_response;
          }

          if (request.GetURL().GetQuery().contains("server_notfound")) {
            http_response->set_code(net::HTTP_NOT_FOUND);
            http_response->set_content(
                "[ServiceWorkerRaceNetworkRequest] Not found");
            return http_response;
          }

          http_response->set_code(net::HTTP_OK);
          http_response->set_content(is_slow
                                         ? "[ServiceWorkerRaceNetworkRequest] "
                                           "Slow response from the network"
                                         : "[ServiceWorkerRaceNetworkRequest] "
                                           "Response from the network");
          return http_response;
        }));
  }
  void RegisterRequestMonitorForRequestCount(
      net::EmbeddedTestServer* test_server) {
    test_server->RegisterRequestMonitor(base::BindRepeating(
        &ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest::
            MonitorRequestHandler,
        base::Unretained(this)));
  }
  void MonitorRequestHandler(const net::test_server::HttpRequest& request) {
    base::AutoLock auto_lock(request_log_lock_);
    request_log_[request.relative_url].push_back(request);
  }

  scoped_refptr<ServiceWorkerVersion> RegisterRaceNetworkRequestServiceWorker(
      net::EmbeddedTestServer* test_server,
      const std::string& script_url) {
    const GURL create_service_worker_url(
        test_server->GetURL("/service_worker/create_service_worker.html"));

    // Register a service worker.
    WorkerRunningStatusObserver observer(public_context());
    EXPECT_TRUE(NavigateToURL(shell(), create_service_worker_url));
    EXPECT_EQ("DONE", EvalJs(GetPrimaryMainFrame(),
                             base::StrCat({"register('", script_url, "')"})));
    observer.WaitUntilRunning();
    scoped_refptr<ServiceWorkerVersion> version =
        wrapper()->GetLiveVersion(observer.version_id());
    EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

    // Stop the current running service worker.
    StopServiceWorker(version.get());
    EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());

    return version;
  }

  mutable base::Lock request_log_lock_;
  std::map<std::string, std::vector<net::test_server::HttpRequest>> request_log_
      GUARDED_BY(request_log_lock_);
  std::unique_ptr<net::EmbeddedTestServer> https_server_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> test_ukm_recorder_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    testing::Bool());

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    NetworkRequest_Wins) {
  // Register the ServiceWorker and navigate to the in scope URL.
  SetupAndRegisterServiceWorker();
  // Capture the response head.
  const GURL test_url = embedded_test_server()->GetURL(
      "/service_worker/mock_response?sw_slow&sw_respond");

  NavigationHandleObserver observer(web_contents(), test_url);
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  EXPECT_TRUE(observer.has_committed());

  // ServiceWorker will respond after the delay, so we expect the response from
  // the network request initiated by the RaceNetworkRequest mode comes first.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            GetInnerText());

  // Check the response header. "X-Response-From: fetch-handler" is returned
  // when the result from the fetch handler is used.
  EXPECT_NE("fetch-handler",
            observer.GetNormalizedResponseHeader("X-Response-From"));

  // Check if the ukm shows the expected matched / actual source
  auto entries = test_ukm_recorder().GetEntriesByName(
      MainResourceLoadCompletedUkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);

  auto* entry = entries[0].get();

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry,
      MainResourceLoadCompletedUkmEntry::kMatchedFirstRouterSourceTypeName,
      static_cast<std::int64_t>(network::mojom::ServiceWorkerRouterSourceType::
                                    kRaceNetworkAndFetchEvent));

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry, MainResourceLoadCompletedUkmEntry::kActualRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kNetwork));
}

// TODO(crbug.com/406829401): Re-enable this test
#if defined(THREAD_SANITIZER)
#define MAYBE_NetworkRequest_Wins_PassThrough \
  DISABLED_NetworkRequest_Wins_PassThrough
#else
#define MAYBE_NetworkRequest_Wins_PassThrough NetworkRequest_Wins_PassThrough
#endif
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    MAYBE_NetworkRequest_Wins_PassThrough) {
  // Register the ServiceWorker and navigate to the in scope URL.
  SetupAndRegisterServiceWorker();
  // Capture the response head.
  const GURL test_url = embedded_test_server()->GetURL(
      "/service_worker/mock_response?sw_slow&sw_pass_through");

  NavigationHandleObserver observer(web_contents(), test_url);
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  EXPECT_TRUE(observer.has_committed());

  // ServiceWorker will respond after the delay, so we expect the response from
  // the network request initiated by the RaceNetworkRequest mode comes first.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            GetInnerText());

  // Check the response header. "X-Response-From: fetch-handler" is returned
  // when the result from the fetch handler is used.
  EXPECT_NE("fetch-handler",
            observer.GetNormalizedResponseHeader("X-Response-From"));

  // Dispatch another request that returns a response from the fetch handler,
  // which should ensure the first fetch handler execution has finished.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('/service_worker/no_race?sw_respond').then(response "
                   "=> response.text())"));

  // Check the network error count happened inside the fetch handler.
  const std::string script = R"(
    new Promise((resolve, reject) => {
      navigator.serviceWorker.addEventListener('message', (event) => {
        resolve(event.data.length);
      });
      navigator.serviceWorker.controller.postMessage('errors');
    });
  )";

  EXPECT_EQ(0, EvalJs(GetPrimaryMainFrame(), script));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_NetworkRequest_Wins_PassThrough) {
  // Register the ServiceWorker and navigate to the in scope URL.
  SetupAndRegisterServiceWorker();

  // TODO(crbug.com/374606637): Speculative fix for the test flakiness. It looks
  // the serviceworker.controller is sometimes lost and that causes the test
  // failure. Explicitly reload and check if that the page is controlled.
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));

  // The network request wins, fetch() will be executed with some delay.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('/service_worker/"
                   "mock_response?sw_slow&sw_pass_through').then(response => "
                   "response.text())"));

  // Dispatch another request that returns a response from the fetch handler,
  // which should ensure the first fetch handler execution has finished.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('/service_worker/no_race?sw_respond').then(response "
                   "=> response.text())"));

  // Check the network error count happened inside the fetch handler.
  const std::string script = R"(
    new Promise((resolve, reject) => {
      navigator.serviceWorker.addEventListener('message', (event) => {
        resolve(event.data.length);
      });
      navigator.serviceWorker.controller.postMessage('errors');
    });
  )";

  EXPECT_EQ(0, EvalJs(GetPrimaryMainFrame(), script));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    NetworkRequest_Wins_MarkedAsSecure) {
  // Register the ServiceWorker and navigate to the in scope URL.
  StartServerAndNavigateToSetup();
  ASSERT_TRUE(https_server()->Start());
  SetupAndRegisterServiceWorkerWithHTTPSServer();

  // Capture the response head.
  const GURL test_url = https_server()->GetURL(
      "/service_worker/mock_response?sw_slow&sw_respond");

  NavigationHandleObserver observer(web_contents(), test_url);
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  EXPECT_TRUE(observer.has_committed());

  // ServiceWorker will respond after the delay, so we expect the response from
  // the network request initiated by the RaceNetworkRequest mode comes first.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            GetInnerText());

  // The page should be marked as secure.
  CheckPageIsMarkedSecure(shell(), https_server()->GetCertificate());
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    NetworkRequest_Wins_MimeTypeSniffed) {
  // Register the ServiceWorker and navigate to the in scope URL.
  StartServerAndNavigateToSetup();

  {
    const GURL test_url = embedded_test_server()->GetURL(
        "/service_worker/mock_response?sw_slow&sw_respond");
    NavigationHandleObserver observer1(web_contents(), test_url);
    NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
    EXPECT_TRUE(observer1.has_committed());
    // Check MIME type as axpected.
    EXPECT_EQ(shell()->web_contents()->GetContentsMimeType(), "text/plain");
  }
  {
    // server_unknown_mime_type doesn't content-type from server.
    const GURL test_url = embedded_test_server()->GetURL(
        "/service_worker/"
        "mock_response?sw_slow&sw_respond&server_unknown_mime_type");
    NavigationHandleObserver observer2(web_contents(), test_url);
    NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
    EXPECT_TRUE(observer2.has_committed());
    // RaceNetworkRequset enables kURLLoadOptionSniffMimeType in URLLoader
    // options, so the mime type is sniffed from the response body.
    EXPECT_EQ(shell()->web_contents()->GetContentsMimeType(), "text/plain");
  }

  // ServiceWorker will respond after the delay, so we expect the response from
  // the network request initiated by the RaceNetworkRequest mode comes first.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            GetInnerText());
}

// TODO(crbug.com/406829401): Re-enable this test
#if defined(THREAD_SANITIZER)
#define MAYBE_NetworkRequest_Wins_Fetch_No_Respond \
  DISABLED_NetworkRequest_Wins_Fetch_No_Respond
#else
#define MAYBE_NetworkRequest_Wins_Fetch_No_Respond \
  FetchHandler_NetworkRequest_Wins_Fetch_No_Respond
#endif
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    MAYBE_NetworkRequest_Wins_Fetch_No_Respond) {
  // Register the ServiceWorker and navigate to the in scope URL.
  SetupAndRegisterServiceWorker();
  NavigateToURLBlockUntilNavigationsComplete(
      shell(),
      embedded_test_server()->GetURL("/service_worker/mock_response?sw_slow"),
      1);

  // ServiceWorker will respond after the delay, so we expect the response from
  // the network request initiated by the RaceNetworkRequest mode comes first.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            GetInnerText());
}
// TODO(crbug.com/40074498) Add tests for
// kURLLoadOptionSendSSLInfoForCertificateError

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    NetworkRequest_Wins_NotFound_FetchHandler_Respond) {
  SetupAndRegisterServiceWorker();

  // Network request is faster, but the response is not found.
  // If the fetch handler respondWith a meaningful response (i.e. 200 response
  // from the cache API), then expect the response from the fetch handler.
  NavigateToURLBlockUntilNavigationsComplete(
      shell(),
      embedded_test_server()->GetURL(
          "/service_worker/"
          "mock_response?server_notfound&sw_slow&sw_respond"),
      1);
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            GetInnerText());
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    NetworkRequest_Wins_NotFound_FetchHandler_NotRespond) {
  SetupAndRegisterServiceWorker();

  // If the fallback request is not found. Then expect 404.
  NavigateToURLBlockUntilNavigationsComplete(
      shell(),
      embedded_test_server()->GetURL("/service_worker/"
                                     "mock_response?server_notfound"),
      1);
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Not found", GetInnerText());
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    NetworkRequest_Wins_FetchHandler_Fallback) {
  // If RaceNetworkRequest comes first, there is a network error, and the fetch
  // handler result is a fallback. In this case the response from
  // RaceNetworkRequest is not used, because we need to support the case when
  // the fetch handler returns a meaningful response e.g. offline page.
  //
  // This test works in the following steps.
  // 1. Start RaceNetworkRequest.
  // 2. Start service worker, and trigger fetch handler that fallback to
  //    network.
  // 3. Get a network error during RaceNetworkRequest.
  // 4. Start fallback network request, neither RaceNetworkRequest nor the fetch
  //    handler is involved.
  // 5. Get the response from the fallback network request.
  SetupAndRegisterServiceWorker();
  const std::string relative_url =
      "/service_worker/mock_response?server_close_socket&sw_fallback&sw_slow";
  EXPECT_FALSE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  // Request count should be 2 (RaceNetworkRequest + fallback request).
  EXPECT_EQ(2, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    NetworkRequest_Wins_FetchHandler_Fallback_LargeData) {
  SetupAndRegisterServiceWorker();
  const std::string relative_url =
      "/service_worker/mock_response?sw_fallback&sw_slow&server_large_data";
  NavigationHandleObserver observer(
      web_contents(), embedded_test_server()->GetURL(relative_url));
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ(1, GetRequestCount(relative_url));
  EXPECT_EQ("race-network-request-with-large-data",
            observer.GetNormalizedResponseHeader("X-Response-From"));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    NetworkRequest_Wins_Post) {
  SetupAndRegisterServiceWorker();
  const std::string action = "/service_worker/mock_response?sw_slow&sw_respond";
  EXPECT_TRUE(ExecJs(GetPrimaryMainFrame(),
                     "document.body.innerHTML = '<form action=\"" + action +
                         "\" method=\"POST\"><button "
                         "type=\"submit\">submit</button></form>'"));

  TestNavigationObserver observer(web_contents());
  EXPECT_TRUE(
      ExecJs(GetPrimaryMainFrame(), "document.querySelector('form').submit()"));
  observer.Wait();

  // RaceNetworkRequest only supports GET method. So the fetch handler is always
  // involved for the navigation via POST.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            GetInnerText());
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    NetworkRequest_Wins_Redirect) {
  SetupAndRegisterServiceWorker();
  const std::string path =
      "/service_worker/mock_response?server_redirect&sw_slow&sw_respond";
  const std::string path_after_redirect =
      "/service_worker/mock_response?&sw_slow&sw_respond";
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL(path), 1);
  // When a redirect happens, RaceNetworkRequest doesn't handle the final
  // response, and forward the response to the fetch handler.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            GetInnerText());

  // The first request is deduped.
  EXPECT_EQ(1, GetRequestCount(path));
  // Fetch handler handles the second request, and respond with a cached
  // resource. RaceNetworkRequest is not triggered.
  EXPECT_EQ(0, GetRequestCount(path_after_redirect));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    NetworkRequest_Wins_Redirect_PassThrough) {
  SetupAndRegisterServiceWorker();
  const std::string path =
      "/service_worker/mock_response?server_redirect&sw_slow&sw_pass_through";
  const std::string path_after_redirect =
      "/service_worker/mock_response?&sw_slow&sw_pass_through";
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL(path), 1);
  // The final response is actually from the fetch handler but the fetch handler
  // just passes thorough to the network. So the expected output is "from
  // the network".
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            GetInnerText());

  // The first request is deduped.
  EXPECT_EQ(1, GetRequestCount(path));
  // Fetch handler handles the second request, and respond with a pass through
  // fetch request.
  EXPECT_EQ(1, GetRequestCount(path_after_redirect));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    FetchHandler_Wins) {
  SetupAndRegisterServiceWorker();
  // Need to navigate to the page with slow response.
  const GURL slow_url = embedded_test_server()->GetURL(
      "/service_worker/mock_response?server_slow&sw_respond");

  NavigationHandleObserver observer(web_contents(), slow_url);
  NavigateToURLBlockUntilNavigationsComplete(shell(), slow_url, 1);
  EXPECT_TRUE(observer.has_committed());
  // RaceNetworkRequest takes long time, but the fetch handler should respond
  // from the cache.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            GetInnerText());

  // Check the response header. "X-Response-From: fetch-handler" is returned
  // when the result from the fetch handler is used.
  EXPECT_EQ("fetch-handler",
            observer.GetNormalizedResponseHeader("X-Response-From"));

  // Check if the ukm shows the expected matched / actual source
  auto entries = test_ukm_recorder().GetEntriesByName(
      MainResourceLoadCompletedUkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);

  auto* entry = entries[0].get();

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry,
      MainResourceLoadCompletedUkmEntry::kMatchedFirstRouterSourceTypeName,
      static_cast<std::int64_t>(network::mojom::ServiceWorkerRouterSourceType::
                                    kRaceNetworkAndFetchEvent));

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry, MainResourceLoadCompletedUkmEntry::kActualRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kFetchEvent));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    FetchHandler_Wins_Fallback) {
  SetupAndRegisterServiceWorker();
  // Fetch handler will fallback. This case the response from RaceNetworkRequest
  // is returned as a final response.
  const std::string relative_url =
      "/service_worker/mock_response?server_slow&sw_fallback";
  const GURL slow_url = embedded_test_server()->GetURL(relative_url);
  NavigateToURLBlockUntilNavigationsComplete(shell(), slow_url, 1);
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Slow response from the network",
            GetInnerText());
  // Request count should be 1 (RaceNetworkRequest). No additional request to
  // the server.
  EXPECT_EQ(1, GetRequestCount(relative_url));

  // TODO(crbug.com/40258805) Ensure if the network error result is from
  // RaceNetworkRequest. The current code only tests if the network error
  // happens.
  ASSERT_TRUE(embedded_test_server()->ShutdownAndWaitUntilComplete());
  EXPECT_FALSE(NavigateToURL(shell(), slow_url));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    FetchHandler_Wins_NotFound) {
  SetupAndRegisterServiceWorker();
  const GURL slow_url = embedded_test_server()->GetURL(
      "/service_worker/mock_response?server_slow&server_notfound&sw_fallback");

  // Fetch handler is fallback but the response is 404. In this case
  // RaceNetworkRequest is not involved with the navigation.
  EXPECT_TRUE(NavigateToURL(shell(), slow_url));
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Not found", GetInnerText());
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    FetchHandler_Wins_Redirect) {
  SetupAndRegisterServiceWorker();
  const std::string path =
      "/service_worker/mock_response?server_redirect&server_slow&sw_respond";
  const std::string path_after_redirect =
      "/service_worker/mock_response?&server_slow&sw_respond";
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL(path), 1);
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            GetInnerText());
  // The first request is deduped.
  EXPECT_EQ(1, GetRequestCount(path));
  // Fetch handler handles the second request, and respond with a cached
  // resource. RaceNetworkRequest is not triggered.
  EXPECT_EQ(0, GetRequestCount(path_after_redirect));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    FetchHandler_Wins_Redirect_PassThrough) {
  SetupAndRegisterServiceWorker();
  const std::string path =
      "/service_worker/"
      "mock_response?server_redirect&server_slow&sw_pass_through";
  const std::string path_after_redirect =
      "/service_worker/mock_response?&server_slow&sw_pass_through";
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL(path), 1);
  // The final response is actually from the fetch handler but the fetch handler
  // just passes thorough to the network. So the expected output is "from
  // the network".
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Slow response from the network",
            GetInnerText());
  // The first request is deduped.
  EXPECT_EQ(1, GetRequestCount(path));
  // Fetch handler handles the second request, and respond with a pass through
  // fetch request.
  EXPECT_EQ(1, GetRequestCount(path_after_redirect));
}

// TODO(crbug.com/406829401): Re-enable this test
#if defined(THREAD_SANITIZER)
#define MAYBE_FetchHandler_PassThrough DISABLED_FetchHandler_PassThrough
#else
#define MAYBE_FetchHandler_PassThrough FetchHandler_PassThrough
#endif
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    MAYBE_FetchHandler_PassThrough) {
  // Register the ServiceWorker and navigate to the in scope URL.
  scoped_refptr<ServiceWorkerVersion> version = SetupAndRegisterServiceWorker();
  // Capture the response head.
  const std::string relative_url =
      "/service_worker/mock_response?sw_pass_through";
  const GURL test_url = embedded_test_server()->GetURL(relative_url);

  WorkerRunningStatusObserver service_worker_running_status_observer(
      public_context());
  NavigationHandleObserver observer(web_contents(), test_url);
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  EXPECT_TRUE(observer.has_committed());
  service_worker_running_status_observer.WaitUntilRunning();

  // Request count should be 1. RaceNetworkRequest + pass through request from
  // fetch handler but the fetch handler request will reuse the response from
  // RaceNetworkRequest.
  //
  // TODO(crbug.com/40258805) Add the mechanism to wait for the fetch handler
  // completion signal to ensure the request count is exactly not incremented
  // anymore. Currently we don't record the UMA for the fetch handler completion
  // if the RaceNetworkRequest wins.
  while (GetRequestCount(relative_url) != 1) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

// TODO(crbug.com/406829401): Re-enable this test
#if defined(THREAD_SANITIZER)
#define MAYBE_FetchHandler_PassThrough_Clone \
  DISABLED_FetchHandler_PassThrough_Clone
#else
#define MAYBE_FetchHandler_PassThrough_Clone FetchHandler_PassThrough_Clone
#endif
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    MAYBE_FetchHandler_PassThrough_Clone) {
  // Register the ServiceWorker and navigate to the in scope URL.
  scoped_refptr<ServiceWorkerVersion> version = SetupAndRegisterServiceWorker();
  // URL which create a cloned request and pass-through.
  const std::string relative_url_for_clone =
      "/service_worker/mock_response?sw_clone_pass_through";
  const GURL test_url_for_clone =
      embedded_test_server()->GetURL(relative_url_for_clone);

  WorkerRunningStatusObserver service_worker_running_status_observer(
      public_context());
  NavigationHandleObserver observer_for_clone(web_contents(),
                                              test_url_for_clone);
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url_for_clone, 1);
  EXPECT_TRUE(observer_for_clone.has_committed());
  service_worker_running_status_observer.WaitUntilRunning();

  // Request count should be 2. RaceNetworkRequest + pass through cloned request
  // from fetch handler. The fetch handler will create a new request because the
  // request is cloned hence it may have different metadata from the one
  // initiated by RaceNetworkRequest.
  while (GetRequestCount(relative_url_for_clone) != 2) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_EQ(2, GetRequestCount(relative_url_for_clone));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_NetworkRequest_Wins) {
  SetupAndRegisterServiceWorker();
  WorkerRunningStatusObserver observer(public_context());
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  observer.WaitUntilRunning();
  // Fetch something from the service worker.
  EXPECT_EQ(
      "[ServiceWorkerRaceNetworkRequest] Response from the network",
      EvalJs(GetPrimaryMainFrame(),
             "fetch('/service_worker/mock_response?sw_slow').then(response "
             "=> response.text())"));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_NetworkRequest_Wins_Fetch_No_Respond) {
  SetupAndRegisterServiceWorker();
  WorkerRunningStatusObserver observer(public_context());
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  observer.WaitUntilRunning();
  EXPECT_EQ(
      "[ServiceWorkerRaceNetworkRequest] Response from the network",
      EvalJs(GetPrimaryMainFrame(),
             "fetch('/service_worker/mock_response?sw_slow').then(response "
             "=> response.text())"));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_NetworkRequest_Wins_NotFound) {
  SetupAndRegisterServiceWorker();
  WorkerRunningStatusObserver observer(public_context());
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  observer.WaitUntilRunning();

  // Network request is faster, but the response is not found.
  // If the fetch handler respondWith a meaningful response (i.e. 200 response
  // from the cache API), then expect the response from the fetch handler.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('/service_worker/"
                   "mock_response?sw_respond&server_notfound').then(response "
                   "=> response.text())"));

  // If the fallback request is not found. Then expect 404.
  EXPECT_EQ(404, EvalJs(GetPrimaryMainFrame(),
                        "fetch('/service_worker/mock_response?"
                        "server_notfound').then(response => response.status)"));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_NetworkRequest_Wins_FetchHandler_Fallback) {
  SetupAndRegisterServiceWorker();
  // Network request is faster, and the fetch handler will fallback.
  // This case the response from RaceNetworkRequset is used.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('/service_worker/mock_response?"
                   "sw_fallback&sw_slow').then(response => "
                   "response.text())"));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_NetworkRequest_Wins_FetchHandler_Fallback_LargeData) {
  SetupAndRegisterServiceWorker();
  EXPECT_EQ("race-network-request-with-large-data",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('/service_worker/mock_response?"
                   "sw_fallback&sw_slow&server_large_data').then(response => "
                   "response.headers.get('X-Response-From'))"));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_NetworkRequest_Wins_FetchHandler_Fallback_Redirect) {
  SetupAndRegisterServiceWorker();
  WorkerRunningStatusObserver observer(public_context());
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  observer.WaitUntilRunning();

  const std::string path =
      "/service_worker/mock_response?server_redirect&sw_fallback&sw_slow";
  const std::string path_after_redirect =
      "/service_worker/mock_response?&sw_fallback&sw_slow";

  // Network request is faster, and the fetch handler will fallback.
  // This case the response from RaceNetworkRequset is used.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('" + path + "').then(response => response.text())"));

  // The first request is NOT deduped.
  EXPECT_EQ(2, GetRequestCount(path));
  // The second request is sent as a fallback, the RaceNetworkRequest is reused
  // for the fallback.
  EXPECT_EQ(1, GetRequestCount(path_after_redirect));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_NetworkRequest_Wins_Post) {
  SetupAndRegisterServiceWorker();
  ReloadBlockUntilNavigationsComplete(shell(), 1);

  // RaceNetworkRequest only supports GET method. So the fetch handler is always
  // involved for the request via POST.
  const std::string script = R"(
    const option = {
      method: 'POST',
      body: 'fake body text'
    };
    fetch('service_worker/mock_response?sw_slow&sw_respond', option)
      .then(response => response.text());
  )";
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            EvalJs(GetPrimaryMainFrame(), script));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_Redirect_Multiple) {
  SetupAndRegisterServiceWorker();
  ReloadBlockUntilNavigationsComplete(shell(), 1);

  const std::string path1 =
      "/service_worker/"
      "mock_response?server_redirect&server_redirect&sw_pass_through";
  const std::string path2 =
      "/service_worker/mock_response?&server_redirect&sw_pass_through";
  const std::string path3 = "/service_worker/mock_response?&&sw_pass_through";

  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('" + path1 + "').then(response => response.text())"));
  // The first request (redirect) is deduped.
  EXPECT_EQ(1, GetRequestCount(path1));
  // The second request (redirect) is also deduped.
  EXPECT_EQ(1, GetRequestCount(path2));
  // The final request is also deduped.
  EXPECT_EQ(1, GetRequestCount(path3));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_NetworkRequest_Wins_Redirect) {
  SetupAndRegisterServiceWorker();
  ReloadBlockUntilNavigationsComplete(shell(), 1);

  const std::string path =
      "/service_worker/mock_response?server_redirect&sw_slow&sw_respond";
  const std::string path_after_redirect =
      "/service_worker/mock_response?&sw_slow&sw_respond";

  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('" + path + "').then(response => response.text())"));
  // The first request is deduped.
  EXPECT_EQ(1, GetRequestCount(path));
  // Fetch handler handles the second request, and respond with a cached
  // resource. RaceNetworkRequest is not triggered.
  EXPECT_EQ(0, GetRequestCount(path_after_redirect));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_NetworkRequest_Wins_Redirect_PassThrough) {
  SetupAndRegisterServiceWorker();
  ReloadBlockUntilNavigationsComplete(shell(), 1);

  const std::string path =
      "/service_worker/mock_response?server_redirect&sw_slow&sw_pass_through";
  const std::string path_after_redirect =
      "/service_worker/mock_response?&sw_slow&sw_pass_through";

  // The final response is actually from the fetch handler but the fetch handler
  // just passes thorough to the network. So the expected output is "from
  // the network".
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('" + path + "').then(response => response.text())"));
  // The first request is deduped.
  EXPECT_EQ(1, GetRequestCount(path));
  // Fetch handler handles the second request, and respond with a pass through
  // fetch request.
  EXPECT_EQ(1, GetRequestCount(path_after_redirect));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_FetchHandler_Wins) {
  SetupAndRegisterServiceWorker();
  WorkerRunningStatusObserver observer(public_context());
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  observer.WaitUntilRunning();
  // RaceNetworkRequest takes long time, but the fetch handler should respond
  // from the cache.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('/service_worker/mock_response?"
                   "server_slow&sw_respond').then(response => "
                   "response.text())"));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_FetchHandler_Wins_Fallback) {
  SetupAndRegisterServiceWorker();
  WorkerRunningStatusObserver observer(public_context());
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  observer.WaitUntilRunning();
  // Fetch handler will fallback. This case the response from RaceNetworkRequest
  // is returned as a final response.
  const std::string relative_url =
      "/service_worker/mock_response?server_slow&sw_fallback";
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Slow response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('" + relative_url +
                       "').then(response => response.text())"));
  // Request count should be 1 (RaceNetworkRequest). No additional request to
  // the server.
  EXPECT_EQ(1, GetRequestCount(relative_url));

  // TODO(crbug.com/40258805) Ensure if the network error result is from
  // RaceNetworkRequest. The current code only tests if the network error
  // happens.
  ASSERT_TRUE(embedded_test_server()->ShutdownAndWaitUntilComplete());
  EXPECT_FALSE(ExecJs(GetPrimaryMainFrame(), "fetch('" + relative_url + "')"));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_FetchHandler_Wins_Fallback_Redirect) {
  SetupAndRegisterServiceWorker();
  WorkerRunningStatusObserver observer(public_context());
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  observer.WaitUntilRunning();

  // Fetch handler will fallback. This case the response from RaceNetworkRequest
  // is returned as a final response.
  const std::string path =
      "/service_worker/mock_response?server_redirect&server_slow&sw_fallback";
  const std::string path_after_redirect =
      "/service_worker/mock_response?&server_slow&sw_fallback";
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Slow response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('" + path + "').then(response => response.text())"));

  // The first request is deduped.
  EXPECT_EQ(1, GetRequestCount(path));
  // The second request is sent as a fallback, the RaceNetworkRequest is reused
  // for the fallback without dispatching a second fetch event.
  EXPECT_EQ(1, GetRequestCount(path_after_redirect));
  EXPECT_EQ(false, EvalJs(GetPrimaryMainFrame(), R"(
    new Promise(resolve => {
      navigator.serviceWorker.addEventListener(
          'message',
          e => resolve(e.data.some(u => u.includes('?&server_slow'))),
          {once: true});
      navigator.serviceWorker.controller.postMessage('requests');
    })
  )"));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_FetchHandler_Wins_Fallback_CrossOriginRedirect) {
  SetupAndRegisterServiceWorker();
  WorkerRunningStatusObserver observer(public_context());
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  observer.WaitUntilRunning();

  auto post_to_sw = [&](std::string_view message) {
    return EvalJs(GetPrimaryMainFrame(),
                  JsReplace("new Promise(r => {"
                            "  navigator.serviceWorker.addEventListener("
                            "      'message', e => r(e.data), {once: true});"
                            "  navigator.serviceWorker.controller.postMessage("
                            "      $1);"
                            "})",
                            message));
  };

  // Case 1: Cross-origin CORS request that falls back in the fetch handler and
  // receives a 302 redirect to another origin with query, fragment, and
  // `sw_respond`. Per Fetch spec, network redirects after fallback must not be
  // exposed to the ServiceWorker and must preserve CORS headers.
  ASSERT_EQ("cleared", post_to_sw("clear_requests"));
  const std::string cors_target_path =
      "/service_worker/mock_response?sw_respond&server_allow_cors&token="
      "sample_data";
  const GURL cors_target_url = embedded_test_server()->GetURL(
      "b.test", cors_target_path + "#section=sample_fragment");
  const std::string cors_initial_path =
      "/service_worker/mock_response?server_slow&sw_fallback&server_allow_cors&"
      "redirect_location=" +
      base::EscapeQueryParamValue(cors_target_url.spec(), /*use_plus=*/false);
  const GURL cors_initial_url =
      embedded_test_server()->GetURL("a.test", cors_initial_path);

  EXPECT_EQ(
      "network:[ServiceWorkerRaceNetworkRequest] Response from the network",
      EvalJs(GetPrimaryMainFrame(),
             JsReplace("fetch($1).then(async r => "
                       "r.headers.get('X-Response-From') + ':' + await "
                       "r.text())",
                       cors_initial_url)));
  EXPECT_EQ(1, GetRequestCount(cors_initial_path));
  EXPECT_EQ(1, GetRequestCount(cors_target_path));
  EXPECT_EQ(base::Value(base::ListValue().Append(cors_initial_url.spec())),
            post_to_sw("requests"));

  // Case 2: Cross-origin credentialed no-cors request that redirects back to
  // the page's own origin. The ServiceWorker must not observe the redirect URL,
  // and the response must remain tainted ("opaque") rather than "basic".
  ASSERT_EQ("cleared", post_to_sw("clear_requests"));
  const std::string same_origin_target_path =
      "/service_worker/no_race?sw_respond&token=same_origin_target";
  const GURL same_origin_target_url = embedded_test_server()->GetURL(
      same_origin_target_path + "#section=same_origin_fragment");
  const std::string second_initial_path =
      "/service_worker/"
      "mock_response?server_slow&sw_fallback&redirect_location=" +
      base::EscapeQueryParamValue(same_origin_target_url.spec(),
                                  /*use_plus=*/false);
  const GURL second_initial_url =
      embedded_test_server()->GetURL("a.test", second_initial_path);

  EXPECT_EQ("opaque",
            EvalJs(GetPrimaryMainFrame(),
                   JsReplace("fetch($1, {mode: 'no-cors', credentials: "
                             "'include'}).then(r => r.type)",
                             second_initial_url)));
  EXPECT_EQ(1, GetRequestCount(second_initial_path));
  EXPECT_EQ(1, GetRequestCount(same_origin_target_path));
  EXPECT_EQ(base::Value(base::ListValue().Append(second_initial_url.spec())),
            post_to_sw("requests"));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_FetchHandler_Wins_NotFound) {
  SetupAndRegisterServiceWorker();
  WorkerRunningStatusObserver observer(public_context());
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  observer.WaitUntilRunning();
  // Fetch handler is fallback but the response is 404. In this case
  // RaceNetworkRequest is not involved.
  EXPECT_EQ(404,
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('/service_worker/mock_response?"
                   "server_slow&sw_fallback&server_notfound').then(response => "
                   "response.status)"));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_FetchHandler_Wins_Redirect) {
  // Hold the raced network request on the server until the fetch handler
  // starts committing its response so ServiceWorkerSubresourceLoader does not
  // self-delete and cancel the raced URLLoader before the request reaches
  // EmbeddedTestServer.
  const std::string path =
      "/service_worker/controllable_redirect?sw_deferred_stream_respond";
  const std::string path_after_redirect =
      "/service_worker/controllable_redirect_target";
  net::test_server::ControllableHttpResponse controllable_response(
      embedded_test_server(), path);

  SetupAndRegisterServiceWorker();
  WorkerRunningStatusObserver observer(public_context());
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  observer.WaitUntilRunning();

  ASSERT_TRUE(ExecJs(GetPrimaryMainFrame(),
                     JsReplace("window.responsePromise = fetch($1);", path),
                     EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));
  controllable_response.WaitForRequest();

  // Release the fetch handler's response headers while keeping its body stream
  // open so the subresource loader stays alive to receive the 307 redirect on
  // the losing raced network request.
  EXPECT_EQ("fetch-handler", EvalJs(GetPrimaryMainFrame(), R"(
              (async () => {
                navigator.serviceWorker.controller.postMessage(
                    'start_deferred_response');
                const response = await window.responsePromise;
                window.bodyPromise = response.text();
                return response.headers.get('X-Response-From');
              })()
            )"));

  controllable_response.Send(
      net::HTTP_TEMPORARY_REDIRECT, "text/plain", "", {},
      {"Content-Length: 0", "Location: " + path_after_redirect});
  controllable_response.Done();

  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            EvalJs(GetPrimaryMainFrame(), R"(
              (async () => {
                navigator.serviceWorker.controller.postMessage(
                    'finish_deferred_response');
                return await window.bodyPromise;
              })()
            )"));
  // The raced network request reached the server once, and the redirect target
  // was never requested because the fetch handler won the race.
  EXPECT_EQ(1, GetRequestCount(path));
  EXPECT_EQ(0, GetRequestCount(path_after_redirect));
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    Subresource_FetchHandler_Wins_Redirect_PassThrough) {
  SetupAndRegisterServiceWorker();
  ReloadBlockUntilNavigationsComplete(shell(), 1);

  const std::string path =
      "/service_worker/"
      "mock_response?server_redirect&server_slow&sw_pass_through";
  const std::string path_after_redirect =
      "/service_worker/mock_response?&server_slow&sw_pass_through";

  // The final response is actually from the fetch handler but the fetch handler
  // just passes thorough to the network. So the expected output is "from
  // the network".
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Slow response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('" + path + "').then(response => response.text())"));
  // The first request is deduped.
  EXPECT_EQ(1, GetRequestCount(path));
  // Fetch handler handles the second request, and respond with a pass through
  // fetch request.
  EXPECT_EQ(1, GetRequestCount(path_after_redirect));
}

#if BUILDFLAG(IS_LINUX) && defined(THREAD_SANITIZER)
#define MAYBE_Subresource_FetchHandler_PassThrough \
  DISABLED_Subresource_FetchHandler_PassThrough
#else
#define MAYBE_Subresource_FetchHandler_PassThrough \
  Subresource_FetchHandler_PassThrough
#endif
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest,
    MAYBE_Subresource_FetchHandler_PassThrough) {
  SetupAndRegisterServiceWorker();
  WorkerRunningStatusObserver observer(public_context());
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  observer.WaitUntilRunning();

  const std::string relative_url =
      "/service_worker/mock_response?sw_pass_through";
  EXPECT_TRUE(ExecJs(GetPrimaryMainFrame(), "fetch('" + relative_url + "')"));

  // Request count should be 1. RaceNetworkRequest + pass through request from
  // fetch handler but the fetch handler request will reuse the response from
  // RaceNetworkRequest.
  //
  // TODO(crbug.com/40258805) Add the mechanism to wait for the fetch handler
  // completion signal to ensure the request count is exactly not incremented
  // anymore. Currently we don't record the UMA for the fetch handler
  // completion if the RaceNetworkRequest wins.
  while (GetRequestCount(relative_url) != 1) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

class ServiceWorkerRaceNetworkRequestUnconsumedLeakBrowserTest
    : public ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest {
 public:
  ServiceWorkerRaceNetworkRequestUnconsumedLeakBrowserTest() {
    // Cover both shipping default (FallbackOnDisconnect disabled ->
    // `pending_url_loader_factory_`) and fieldtrial config (enabled ->
    // `url_loader_factory_remote_`).
    feature_list_.InitWithFeatureStates({
        {kServiceWorkerRaceNetworkRequestCloseUnconsumedClientPipe, true},
        {blink::features::kServiceWorkerRaceNetworkRequestFallbackOnDisconnect,
         GetParam()},
    });
  }
  ~ServiceWorkerRaceNetworkRequestUnconsumedLeakBrowserTest() override =
      default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerRaceNetworkRequestUnconsumedLeakBrowserTest,
    testing::Bool());

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerRaceNetworkRequestUnconsumedLeakBrowserTest,
    Large200Response_UnconsumedByFetchHandler_DoesNotLeakLoader) {
  base::HistogramTester histogram_tester;
  SetupAndRegisterServiceWorker();

  // Server sends 3072 bytes (> 1024-byte pipe capacity) with 200 OK while the
  // Service Worker responds synthetically (`sw_respond`) without calling
  // `fetch(event.request)`.
  const GURL test_url = embedded_test_server()->GetURL(
      "/service_worker/mock_response?server_large_data&sw_slow&sw_respond");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);

  // Navigate away so the previous navigation's URLLoader connection closes.
  // `DataTransferResult` is recorded in
  // `~ServiceWorkerRaceNetworkRequestURLLoaderClient()`, so recording 1 sample
  // proves `ServiceWorkerMainResourceLoader` did not leak in
  // `ShouldDelayDeletion()`.
  ASSERT_TRUE(NavigateToURL(shell(), GURL("about:blank")));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester
               .GetAllSamples(
                   "ServiceWorker.FetchEvent.MainResource.RaceNetworkRequest."
                   "DataTransferResult")
               .size() > 0;
  }));
  histogram_tester.ExpectTotalCount(
      "ServiceWorker.FetchEvent.MainResource.RaceNetworkRequest."
      "DataTransferResult",
      1);
}

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerRaceNetworkRequestUnconsumedLeakBrowserTest,
    Large200Response_ServiceWorkerWins_UnconsumedByFetchHandler_DoesNotLeakLoader) {
  base::HistogramTester histogram_tester;
  SetupAndRegisterServiceWorker();

  // Service Worker wins the race (`server_slow` delays the server by 2s) and
  // responds synthetically without calling `fetch(event.request)`.
  const GURL test_url = embedded_test_server()->GetURL(
      "/service_worker/mock_response?server_slow&server_large_data&sw_respond");
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            EvalJs(GetPrimaryMainFrame(), "document.body.innerText"));

  // Navigate away so the previous navigation's URLLoader connection closes.
  // Because the raced request is aborted before `OnReceiveResponse()`,
  // `simple_buffer_manager_` is never created and
  // `~ServiceWorkerRaceNetworkRequestURLLoaderClient()` records
  // `CloneResponseForFetchHandlerCancelled` instead of `DataTransferResult`.
  ASSERT_TRUE(NavigateToURL(shell(), GURL("about:blank")));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester
               .GetAllSamples(
                   "ServiceWorker.FetchEvent.MainResource.RaceNetworkRequest."
                   "CloneResponseForFetchHandlerCancelled")
               .size() > 0;
  }));
  histogram_tester.ExpectTotalCount(
      "ServiceWorker.FetchEvent.MainResource.RaceNetworkRequest."
      "CloneResponseForFetchHandlerCancelled",
      1);
}

class ServiceWorkerRaceNetworkRequestCloseUnconsumedPipeTwoPhaseWriteBrowserTest
    : public ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest {
 public:
  ServiceWorkerRaceNetworkRequestCloseUnconsumedPipeTwoPhaseWriteBrowserTest() {
    feature_list_.InitWithFeatureStates({
        {kServiceWorkerRaceNetworkRequestCloseUnconsumedClientPipe, true},
        {kServiceWorkerRaceNetworkRequestDeprecateTwoPhaseWrite, false},
        {blink::features::kServiceWorkerRaceNetworkRequestFallbackOnDisconnect,
         GetParam()},
    });
  }
  ~ServiceWorkerRaceNetworkRequestCloseUnconsumedPipeTwoPhaseWriteBrowserTest()
      override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerRaceNetworkRequestCloseUnconsumedPipeTwoPhaseWriteBrowserTest,
    testing::Bool());

IN_PROC_BROWSER_TEST_P(
    ServiceWorkerRaceNetworkRequestCloseUnconsumedPipeTwoPhaseWriteBrowserTest,
    FetchHandlerFallback_LargeBody_DoesNotAbort) {
  SetupAndRegisterServiceWorker();

  // SW falls back without calling `fetch(event.request)` before the slow server
  // sends headers. With `DeprecateTwoPhaseWrite` disabled, the multi-chunk
  // response flows through `TwoPhaseWrite` after `forwarding_client_` has
  // already disconnected; cancelling the fetch-handler pipe must not abort the
  // committed navigation response.
  const std::string relative_url =
      "/service_worker/mock_response?server_slow&server_large_data&sw_fallback";
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL(relative_url), 1);
  EXPECT_EQ(std::string(1024 * 3, 'A'), GetInnerText());
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

class ServiceWorkerRaceNetworkRequestAbortedErrorMessageBrowserTest
    : public ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest {
 public:
  static constexpr char kExpectedAbortedMessage[] =
      "The service worker race-network-and-fetch-handler request was "
      "cancelled before 'fetch()' settled.";

  ServiceWorkerRaceNetworkRequestAbortedErrorMessageBrowserTest() {
    feature_list_.InitWithFeatureState(
        blink::features::kServiceWorkerRaceNetworkRequestAbortedErrorMessage,
        IsCustomAbortedErrorMessageEnabled());
  }
  ~ServiceWorkerRaceNetworkRequestAbortedErrorMessageBrowserTest() override =
      default;

 protected:
  bool IsCustomAbortedErrorMessageEnabled() const { return GetParam(); }

  std::string ExpectedRaceAbortedMessage() const {
    return IsCustomAbortedErrorMessageEnabled() ? kExpectedAbortedMessage
                                                : "Failed to fetch";
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerRaceNetworkRequestAbortedErrorMessageBrowserTest,
    testing::Bool());

// Verifies that when a main-resource `race-network-and-fetch-handler` request
// fails with `net::ERR_ABORTED` before receiving response headers,
// `fetch(event.request)` rejects with the custom cancellation TypeError message
// when the feature flag is enabled, and preserves `"Failed to fetch"` when
// disabled.
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerRaceNetworkRequestAbortedErrorMessageBrowserTest,
    MainResource_AbortedBeforeHeaders) {
  SetupAndRegisterServiceWorker();
  const GURL test_url = embedded_test_server()->GetURL(
      "/service_worker/mock_response?sw_report_fetch_error");

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url != test_url) {
          return false;
        }
        params->client->OnComplete(
            network::URLLoaderCompletionStatus(net::ERR_ABORTED));
        return true;
      }));

  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);

  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      GetInnerText().ExtractString(), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(dict.has_value());

  EXPECT_EQ(true, dict->FindBool("isTypeError"));
  EXPECT_EQ("TypeError", *dict->FindString("name"));
  EXPECT_EQ(ExpectedRaceAbortedMessage(), *dict->FindString("message"));

  const std::string* stack = dict->FindString("stack");
  ASSERT_TRUE(stack);
  EXPECT_NE(std::string::npos, stack->find(ExpectedRaceAbortedMessage()));
  if (IsCustomAbortedErrorMessageEnabled()) {
    EXPECT_EQ(std::string::npos, stack->find("Failed to fetch"));
  } else {
    EXPECT_NE(std::string::npos, stack->find("race_network_request_base.js"));
  }
}

// Verifies the authentic subresource cancellation path without URL loader
// interception: when the fetch handler responds immediately with a synthetic
// response while holding `fetch(event.request)` in `waitUntil()`, client pipe
// teardown cancels the slow race network request (`ERR_ABORTED`) before
// headers arrive.
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerRaceNetworkRequestAbortedErrorMessageBrowserTest,
    Subresource_ClientDisconnectAbortsRaceBeforeHeaders) {
  SetupAndRegisterServiceWorker();
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  ASSERT_EQ(true, EvalJs(GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));

  const std::string subresource_script = R"(
    new Promise(async resolve => {
      let responseText = '';
      const errorPromise = new Promise(resolveError => {
        navigator.serviceWorker.addEventListener('message', event => {
          if (event.data && event.data.type === 'race_error_recorded') {
            resolveError(event.data.error);
          }
        });
      });
      responseText = await fetch(
          '/service_worker/mock_response?server_slow&' +
          'sw_synthetic_reply_and_record_race_error')
          .then(r => r.text());
      const error = await errorPromise;
      resolve(JSON.stringify({responseText, error}));
    });
  )";
  std::optional<base::DictValue> result = base::JSONReader::ReadDict(
      EvalJs(GetPrimaryMainFrame(), subresource_script).ExtractString(),
      base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            *result->FindString("responseText"));
  const base::DictValue* err = result->FindDict("error");
  ASSERT_TRUE(err);

  EXPECT_EQ(true, err->FindBool("isTypeError"));
  EXPECT_EQ("TypeError", *err->FindString("name"));
  EXPECT_EQ(ExpectedRaceAbortedMessage(), *err->FindString("message"));
  const std::string* stack = err->FindString("stack");
  ASSERT_TRUE(stack);
  EXPECT_NE(std::string::npos, stack->find(ExpectedRaceAbortedMessage()));
  if (IsCustomAbortedErrorMessageEnabled()) {
    EXPECT_EQ(std::string::npos, stack->find("Failed to fetch"));
  } else {
    EXPECT_NE(std::string::npos, stack->find("race_network_request_base.js"));
  }
}

// Verifies that when `net::ERR_ABORTED` occurs after response headers have been
// received, `fetch(event.request)` has already resolved with the `Response`,
// and `response.text()` fails with `"Failed to fetch"` rather than the
// pre-settlement race cancellation message.
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerRaceNetworkRequestAbortedErrorMessageBrowserTest,
    MainResource_AbortedAfterHeadersResolvesFetch) {
  SetupAndRegisterServiceWorker();
  const GURL test_url = embedded_test_server()->GetURL(
      "/service_worker/mock_response?sw_report_post_headers_abort");

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url != test_url) {
          return false;
        }
        auto head = network::mojom::URLResponseHead::New();
        head->headers = net::HttpResponseHeaders::Builder(
                            net::HttpVersion(1, 1), "404 Not Found")
                            .AddHeader("Content-Type", "text/plain")
                            .Build();
        head->mime_type = "text/plain";
        head->parsed_headers = network::PopulateParsedHeaders(
            head->headers.get(), params->url_request.url);

        mojo::ScopedDataPipeProducerHandle producer;
        mojo::ScopedDataPipeConsumerHandle consumer;
        CHECK_EQ(MOJO_RESULT_OK,
                 mojo::CreateDataPipe(nullptr, producer, consumer));
        params->client->OnReceiveResponse(std::move(head), std::move(consumer),
                                          std::nullopt);
        producer.reset();
        params->client->OnComplete(
            network::URLLoaderCompletionStatus(net::ERR_ABORTED));
        return true;
      }));

  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);

  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      GetInnerText().ExtractString(), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(dict.has_value());

  EXPECT_EQ(true, dict->FindBool("fetchResolved"));
  EXPECT_EQ(404, dict->FindInt("status"));
  const base::DictValue* body_err = dict->FindDict("bodyError");
  ASSERT_TRUE(body_err);
  EXPECT_EQ(true, body_err->FindBool("isTypeError"));
  EXPECT_EQ("Failed to fetch", *body_err->FindString("message"));
}

// Verifies that non-`ERR_ABORTED` network errors (such as connection resets)
// continue to reject with `"Failed to fetch"` even when the feature is enabled,
// so genuine network failures are never masked as race cancellations.
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerRaceNetworkRequestAbortedErrorMessageBrowserTest,
    MainResource_NonAbortedNetworkErrorPreservesFailedToFetch) {
  SetupAndRegisterServiceWorker();
  const GURL test_url = embedded_test_server()->GetURL(
      "/service_worker/mock_response?sw_report_fetch_error");

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url != test_url) {
          return false;
        }
        params->client->OnComplete(
            network::URLLoaderCompletionStatus(net::ERR_CONNECTION_RESET));
        return true;
      }));

  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);

  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      GetInnerText().ExtractString(), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(dict.has_value());

  EXPECT_EQ(true, dict->FindBool("isTypeError"));
  EXPECT_EQ("TypeError", *dict->FindString("name"));
  EXPECT_EQ("Failed to fetch", *dict->FindString("message"));
}

// Verifies that only the `fetch(event.request)` call that actually consumed the
// race loader receives the custom cancellation message; concurrent
// `fetch(event.request.clone())` and subsequent fallback `fetch(event.request)`
// calls preserve `"Failed to fetch"`.
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerRaceNetworkRequestAbortedErrorMessageBrowserTest,
    FallbackAndClonedFetchesPreserveFailedToFetch) {
  SetupAndRegisterServiceWorker();
  const GURL test_url = embedded_test_server()->GetURL(
      "/service_worker/mock_response?sw_report_second_fetch_error");

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url != test_url) {
          return false;
        }
        params->client->OnComplete(
            network::URLLoaderCompletionStatus(net::ERR_ABORTED));
        return true;
      }));

  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);

  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      GetInnerText().ExtractString(), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(dict.has_value());

  const base::DictValue* first_err = dict->FindDict("firstError");
  const base::DictValue* second_err = dict->FindDict("secondError");
  const base::DictValue* clone_err = dict->FindDict("cloneError");
  ASSERT_TRUE(first_err && second_err && clone_err);

  EXPECT_EQ(ExpectedRaceAbortedMessage(), *first_err->FindString("message"));
  EXPECT_EQ("Failed to fetch", *second_err->FindString("message"));
  EXPECT_EQ("Failed to fetch", *clone_err->FindString("message"));
}

// Verifies that explicit script cancellation via `AbortController.abort()`
// continues to reject with `AbortError` (`DOMException`) rather than the
// race cancellation `TypeError`.
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerRaceNetworkRequestAbortedErrorMessageBrowserTest,
    ExplicitAbortSignalPreservesAbortError) {
  SetupAndRegisterServiceWorker();
  const GURL test_url = embedded_test_server()->GetURL(
      "/service_worker/mock_response?server_slow&sw_report_abort_signal_error");

  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);

  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      GetInnerText().ExtractString(), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(dict.has_value());

  EXPECT_EQ(false, dict->FindBool("isTypeError"));
  EXPECT_EQ("AbortError", *dict->FindString("name"));
}

// Verifies that non-racing ServiceWorker routes (`source: 'fetch-event'`)
// continue to reject with `"Failed to fetch"` on `net::ERR_ABORTED`.
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerRaceNetworkRequestAbortedErrorMessageBrowserTest,
    NonRaceRoutePreservesFailedToFetch) {
  SetupAndRegisterServiceWorker();
  const GURL test_url = embedded_test_server()->GetURL(
      "/service_worker/no_race?sw_report_fetch_error");

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url != test_url) {
          return false;
        }
        params->client->OnComplete(
            network::URLLoaderCompletionStatus(net::ERR_ABORTED));
        return true;
      }));

  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);

  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      GetInnerText().ExtractString(), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(dict.has_value());

  EXPECT_EQ(true, dict->FindBool("isTypeError"));
  EXPECT_EQ("Failed to fetch", *dict->FindString("message"));
}

class ServiceWorkerAutoPreloadBrowserTest
    : public ServiceWorkerStaticRouterRaceNetworkAndFetchHandlerSourceBrowserTest {
 public:
  static constexpr char kSwScriptUrl[] = "/service_worker/auto_preload.js";

  ServiceWorkerAutoPreloadBrowserTest() {
    // We excplitly enable/disable `ProcessHtmlDataImmediately`. Because the
    // `ProcessHtmlDataImmediately` changes the scheduling of processing HTML
    // tokenizer in the renderer, and the `ServiceWorkerAutoPreload` should
    // guarantee that the response data is successfully delivered to the
    // renderer regardless of it's timing. See crbug.com/468821930 fore more
    // details.
    if (IsProcessHtmlDataImmediatelyEnabled()) {
      feature_list_.InitWithFeatures(
          {{features::kServiceWorkerAutoPreload},
           {blink::features::kProcessHtmlDataImmediately}},
          {});
    } else {
      feature_list_.InitWithFeatures(
          {
              {features::kServiceWorkerAutoPreload},
          },
          {{blink::features::kProcessHtmlDataImmediately}});
    }
    RaceNetworkRequestWriteBufferManager::SetDataPipeCapacityBytesForTesting(
        1024);
  }

  ~ServiceWorkerAutoPreloadBrowserTest() override = default;

  scoped_refptr<ServiceWorkerVersion> SetupAndRegisterServiceWorker() {
    return SetupAndRegisterServiceWorkerInternal(kSwScriptUrl);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         ServiceWorkerAutoPreloadBrowserTest,
                         testing::Bool());

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadBrowserTest,
                       NetworkRequestRepliedFirstButFetchHandlerResultIsUsed) {
  // Register the ServiceWorker and navigate to the in scope URL.
  SetupAndRegisterServiceWorker();
  const std::string relative_url =
      "/service_worker/mock_response?sw_slow&sw_respond";
  const GURL test_url = embedded_test_server()->GetURL(relative_url);
  NavigationHandleObserver observer(web_contents(), test_url);
  WorkerRunningStatusObserver service_worker_running_status_observer(
      public_context());
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  EXPECT_TRUE(observer.has_committed());
  service_worker_running_status_observer.WaitUntilRunning();

  // ServiceWorker will respond after the delay, so we expect the network
  // request initiated by the RaceNetworkRequest is requested to the server
  // although it's not actually used.
  while (GetRequestCount(relative_url) != 1) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_EQ(1, GetRequestCount(relative_url));

  // Unlike RaceNetworkRequest, AutoPreload always waits for the response is
  // from the fetch handler.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            GetInnerText());

  // Check the response header. "X-Response-From: fetch-handler" is returned
  // when the result from the fetch handler is used.
  EXPECT_EQ("fetch-handler",
            observer.GetNormalizedResponseHeader("X-Response-From"));
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadBrowserTest, PassThrough) {
  base::HistogramTester histogram_tester;
  // Register the ServiceWorker and navigate to the in scope URL.
  SetupAndRegisterServiceWorker();
  // Capture the response head.
  const std::string relative_url =
      "/service_worker/mock_response?sw_pass_through";
  const GURL test_url = embedded_test_server()->GetURL(relative_url);

  WorkerRunningStatusObserver service_worker_running_status_observer(
      public_context());
  NavigationHandleObserver observer(web_contents(), test_url);
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  EXPECT_TRUE(observer.has_committed());
  service_worker_running_status_observer.WaitUntilRunning();

  // Request count should be 1. RaceNetworkRequest + pass through request from
  // fetch handler but the fetch handler request will reuse the response from
  // RaceNetworkRequest.
  while (GetRequestCount(relative_url) < 1) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_EQ(1, GetRequestCount(relative_url));
  // Check the response body is processed correctly to ensure if the request
  // initiated by the ServiceWorkerAutoPreload is dispatched, and the response
  // is delivered to the renderer.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            GetInnerText());

  histogram_tester.ExpectUniqueSample("ServiceWorker.AutoPreload.Dispatched",
                                      true, 1);
  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.AutoPreload.MainFrame.Dispatched", true, 1);
  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.AutoPreload.DispatchResult",
      ServiceWorkerAutoPreloadDispatchResult::kDispatched, 1);
  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.AutoPreload.MainFrame.DispatchResult",
      ServiceWorkerAutoPreloadDispatchResult::kDispatched, 1);
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadBrowserTest,
                       PassThrough_LargeData) {
  SetupAndRegisterServiceWorker();
  const std::string relative_url =
      "/service_worker/mock_response?sw_pass_through&server_large_data";
  const GURL test_url = embedded_test_server()->GetURL(relative_url);

  WorkerRunningStatusObserver service_worker_running_status_observer(
      public_context());
  NavigationHandleObserver observer(web_contents(), test_url);
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  EXPECT_TRUE(observer.has_committed());
  service_worker_running_status_observer.WaitUntilRunning();

  // Request count should be 1. RaceNetworkRequest + pass through request from
  // fetch handler but the fetch handler request will reuse the response from
  // RaceNetworkRequest.
  while (GetRequestCount(relative_url) != 1) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_EQ(1, GetRequestCount(relative_url));
  EXPECT_EQ("race-network-request-with-large-data",
            observer.GetNormalizedResponseHeader("X-Response-From"));
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadBrowserTest,
                       NetworkRequest_Wins_FetchHandler_Fallback) {
  // Register the ServiceWorker and navigate to the in scope URL.
  SetupAndRegisterServiceWorker();
  const std::string relative_url =
      "/service_worker/mock_response?sw_slow&sw_fallback";
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL(relative_url), 1);

  // ServiceWorker will respond after the delay, so we expect the network
  // request initiated by the RaceNetworkRequest responds first, then get a
  // fallback result from the fetch handler. In that case AutoPreload doesn't
  // send another network request for the fallback, but reuses the
  // RaceNetworkRequest.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            GetInnerText());
  EXPECT_EQ(1, GetRequestCount(relative_url));

  ReloadBlockUntilNavigationsComplete(shell(), 1);
  EXPECT_EQ(2, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadBrowserTest,
                       NetworkRequest_Wins_FetchHandler_Fallback_Redirect) {
  SetupAndRegisterServiceWorker();
  const std::string relative_url =
      "/service_worker/mock_response?server_redirect&sw_slow&sw_fallback";
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL(relative_url), 1);

  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            GetInnerText());
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadBrowserTest,
                       FetchHandler_Wins_Fallback) {
  // Register the ServiceWorker and navigate to the in scope URL.
  SetupAndRegisterServiceWorker();
  const std::string relative_url =
      "/service_worker/mock_response?server_slow&sw_fallback";
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL(relative_url), 1);

  // Server will respond after the delay, so we expect the fetch handler
  // responds first and the result is fallback. In that case AutoPreload doesn't
  // send another network request for the fallback, but reuses the
  // RaceNetworkRequest.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Slow response from the network",
            GetInnerText());
  EXPECT_EQ(1, GetRequestCount(relative_url));

  ReloadBlockUntilNavigationsComplete(shell(), 1);
  EXPECT_EQ(2, GetRequestCount(relative_url));
}

class ServiceWorkerAutoPreloadCloseUnconsumedPipeBrowserTest
    : public ServiceWorkerAutoPreloadBrowserTest {
 public:
  ServiceWorkerAutoPreloadCloseUnconsumedPipeBrowserTest() {
    feature_list_.InitAndEnableFeature(
        kServiceWorkerRaceNetworkRequestCloseUnconsumedClientPipe);
  }
  ~ServiceWorkerAutoPreloadCloseUnconsumedPipeBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         ServiceWorkerAutoPreloadCloseUnconsumedPipeBrowserTest,
                         testing::Bool());

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadCloseUnconsumedPipeBrowserTest,
                       FetchHandlerFallback_LargeBody_DoesNotAbort) {
  SetupAndRegisterServiceWorker();

  // AutoPreload uses `TwoPhaseWrite` even when `DeprecateTwoPhaseWrite` is
  // enabled. Verify multi-chunk fallback responses still complete cleanly when
  // the unconsumed fetch-handler pipe disconnects on FetchEvent completion.
  const std::string relative_url =
      "/service_worker/mock_response?server_slow&server_large_data&sw_fallback";
  NavigateToURLBlockUntilNavigationsComplete(
      shell(), embedded_test_server()->GetURL(relative_url), 1);
  EXPECT_EQ(std::string(1024 * 3, 'A'), GetInnerText());
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

// TODO(crbug.com/448009920): Clean up tests for subresources.
// ServiceWorkerAutoPreload is not applied to subresource requests anymore.
IN_PROC_BROWSER_TEST_P(
    ServiceWorkerAutoPreloadBrowserTest,
    Subresource_NetworkRequestRepliedFirstButFetchHandlerResultIsUsed) {
  SetupAndRegisterServiceWorker();
  ReloadBlockUntilNavigationsComplete(shell(), 1);

  // Fetch something from the service worker.
  const std::string relative_url =
      "/service_worker/mock_response?sw_slow&sw_respond";
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('" + relative_url +
                       "').then(response => response.text())"));

  // `RaceNetworkRequest` is not expected to trigger for subresources.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadBrowserTest,
                       Subresource_PassThrough) {
  SetupAndRegisterServiceWorker();
  ReloadBlockUntilNavigationsComplete(shell(), 1);

  const std::string relative_url =
      "/service_worker/mock_response?sw_pass_through";
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('" + relative_url +
                       "').then(response => response.text())"));

  // Request count should be 1. RaceNetworkRequest + pass through request from
  // fetch handler but the fetch handler request will reuse the response from
  // RaceNetworkRequest.
  while (GetRequestCount(relative_url) != 1) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadBrowserTest,
                       Subresource_PassThrough_LargeData) {
  SetupAndRegisterServiceWorker();
  ReloadBlockUntilNavigationsComplete(shell(), 1);

  const std::string relative_url =
      "/service_worker/mock_response?sw_pass_through&server_large_data";
  EXPECT_EQ(200, EvalJs(GetPrimaryMainFrame(),
                        "fetch('" + relative_url +
                            "').then(response => response.status)"));

  // Request count should be 1. RaceNetworkRequest + pass through request from
  // fetch handler but the fetch handler request will reuse the response from
  // RaceNetworkRequest.
  while (GetRequestCount(relative_url) != 1) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadBrowserTest,
                       Subresource_NetworkRequest_Wins_FetchHandler_Fallback) {
  SetupAndRegisterServiceWorker();
  ReloadBlockUntilNavigationsComplete(shell(), 1);

  const std::string relative_url =
      "/service_worker/mock_response?sw_slow&sw_fallback";
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('" + relative_url +
                       "').then(response => response.text())"));

  while (GetRequestCount(relative_url) != 1) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadBrowserTest,
                       Subresource_FetchHandler_Wins_Fallback) {
  SetupAndRegisterServiceWorker();
  ReloadBlockUntilNavigationsComplete(shell(), 1);

  const std::string relative_url =
      "/service_worker/mock_response?server_slow&sw_fallback";
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Slow response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('" + relative_url +
                       "').then(response => response.text())"));

  while (GetRequestCount(relative_url) != 1) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

class ServiceWorkerAutoPreloadOptOutBrowserTest
    : public ServiceWorkerAutoPreloadBrowserTest {
 public:
  ServiceWorkerAutoPreloadOptOutBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {
            {features::kServiceWorkerAutoPreload, {{"strategy", "optin"}}},
        },
        {});
  }
  ~ServiceWorkerAutoPreloadOptOutBrowserTest() override = default;

  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(ALL,
                         ServiceWorkerAutoPreloadOptOutBrowserTest,
                         testing::Bool());

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadOptOutBrowserTest,
                       MainResourceFetchHandlerShouldNotRace) {
  SetupAndRegisterServiceWorker();
  const std::string relative_url = "/service_worker/no_race?sw_slow&sw_respond";
  // Capture the response head.
  const GURL test_url = embedded_test_server()->GetURL(relative_url);

  NavigationHandleObserver observer(web_contents(), test_url);
  NavigateToURLBlockUntilNavigationsComplete(shell(), test_url, 1);
  EXPECT_TRUE(observer.has_committed());

  // ServiceWorker will respond after the delay.
  // If race is enabled, the response will come from the network request.
  // This test expects not.
  EXPECT_NE("[ServiceWorkerRaceNetworkRequest] Response from the network",
            GetInnerText());
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            GetInnerText());

  // Check the response header. "X-Response-From: fetch-handler" is returned
  // when the result from the fetch handler is used.
  EXPECT_EQ("fetch-handler",
            observer.GetNormalizedResponseHeader("X-Response-From"));

  EXPECT_EQ(0, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerAutoPreloadOptOutBrowserTest,
                       SubresourceFetchHandlerShouldNotRace) {
  SetupAndRegisterServiceWorker();
  WorkerRunningStatusObserver observer(public_context());
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  observer.WaitUntilRunning();
  const std::string relative_url = "/service_worker/no_race?sw_slow&sw_respond";
  // Fetch something from the service worker.
  EXPECT_EQ("[ServiceWorkerRaceNetworkRequest] Response from the fetch handler",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('" + relative_url +
                       "').then(response => response.text())"));

  EXPECT_EQ(0, GetRequestCount(relative_url));
}

class CacheStorageDataChecker
    : public base::RefCounted<CacheStorageDataChecker> {
 public:
  enum class Status {
    kUnknown,
    kExist,
    kNotExist,
  };
  static Status Exist(
      storage::mojom::CacheStorageControl* cache_storage_control,
      const GURL& origin,
      const std::string& cache_name,
      const GURL& url) {
    mojo::PendingRemote<blink::mojom::CacheStorage> cache_storage_remote;
    network::CrossOriginEmbedderPolicy cross_origin_embedder_policy;
    network::DocumentIsolationPolicy document_isolation_policy;
    cache_storage_control->AddReceiver(
        cross_origin_embedder_policy, mojo::NullRemote(),
        document_isolation_policy, mojo::NullRemote(),
        storage::BucketLocator::ForDefaultBucket(
            blink::StorageKey::CreateFirstParty(url::Origin::Create(origin))),
        storage::mojom::CacheStorageOwner::kCacheAPI,
        cache_storage_remote.InitWithNewPipeAndPassReceiver());

    auto checker = base::MakeRefCounted<CacheStorageDataChecker>(
        std::move(cache_storage_remote), cache_name, url);
    return checker->ExistImpl();
  }

  CacheStorageDataChecker(
      mojo::PendingRemote<blink::mojom::CacheStorage> cache_storage,
      const std::string& cache_name,
      const GURL& url)
      : cache_storage_(std::move(cache_storage)),
        cache_name_(cache_name),
        url_(url) {}

  CacheStorageDataChecker(const CacheStorageDataChecker&) = delete;
  CacheStorageDataChecker& operator=(const CacheStorageDataChecker&) = delete;

 private:
  friend class base::RefCounted<CacheStorageDataChecker>;

  virtual ~CacheStorageDataChecker() = default;

  Status ExistImpl() {
    Status result = Status::kUnknown;
    base::RunLoop loop;
    cache_storage_->Open(
        base::UTF8ToUTF16(cache_name_), /*trace_id=*/0,
        base::BindOnce(&CacheStorageDataChecker::OnCacheStorageOpenCallback,
                       this, &result, loop.QuitClosure()));
    loop.Run();
    return result;
  }

  void OnCacheStorageOpenCallback(
      Status* result,
      base::OnceClosure continuation,
      blink::mojom::CacheStorage::OpenResult open_result) {
    ASSERT_TRUE(open_result.has_value());

    auto scoped_request = blink::mojom::FetchAPIRequest::New();
    scoped_request->url = url_;

    // Preserve lifetime of this remote across the Match call.
    cache_storage_cache_.emplace(std::move(open_result.value()));

    (*cache_storage_cache_)
        ->Match(std::move(scoped_request),
                blink::mojom::CacheQueryOptions::New(),
                /*in_related_fetch_event=*/false,
                /*in_range_fetch_event=*/false, /*trace_id=*/0,
                base::BindOnce(
                    &CacheStorageDataChecker::OnCacheStorageCacheMatchCallback,
                    this, result, std::move(continuation)));
  }

  void OnCacheStorageCacheMatchCallback(
      Status* result,
      base::OnceClosure continuation,
      blink::mojom::CacheStorage::MatchResult match_result) {
    if (!match_result.has_value()) {
      ASSERT_EQ(match_result.error(), CacheStorageError::kErrorNotFound);
      *result = Status::kNotExist;
      std::move(continuation).Run();
      return;
    }
    ASSERT_TRUE(match_result.value()->is_response());
    *result = Status::kExist;
    std::move(continuation).Run();
  }

  mojo::Remote<blink::mojom::CacheStorage> cache_storage_;
  std::optional<mojo::AssociatedRemote<blink::mojom::CacheStorageCache>>
      cache_storage_cache_;
  const std::string cache_name_;
  const GURL url_;
};

// Test class for static routing API (crbug.com/1420517) browsertest.
class ServiceWorkerStaticRouterBrowserTest : public ServiceWorkerBrowserTest {
 public:
  enum class TestType {
    kNetwork,
    kRaceNetworkAndFetch,
  };

  ServiceWorkerStaticRouterBrowserTest() {
    // Explicitly enable automatic worker startup because tests in this fixture
    // assert that behavior even when field trial configs disable the feature.
    feature_list_.InitAndEnableFeature(
        features::kServiceWorkerStaticRouterStartServiceWorker);
  }
  ~ServiceWorkerStaticRouterBrowserTest() override = default;

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ServiceWorkerBrowserTest::SetUpOnMainThread();
    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

  WebContents* web_contents() const { return shell()->web_contents(); }

  RenderFrameHost* GetPrimaryMainFrame() {
    return web_contents()->GetPrimaryMainFrame();
  }

  ukm::TestAutoSetUkmRecorder& test_ukm_recorder() {
    return *test_ukm_recorder_;
  }

  void SetupAndRegisterServiceWorker(TestType type) {
    RegisterRequestMonitorForRequestCount();
    RegisterRequestHandlerForTest();
    StartServerAndNavigateToSetup();

    const GURL create_service_worker_url(embedded_test_server()->GetURL(
        "/service_worker/create_service_worker.html"));

    // Register a service worker.
    WorkerRunningStatusObserver observer1(public_context());
    ASSERT_TRUE(NavigateToURL(shell(), create_service_worker_url));
    if (type == TestType::kNetwork) {
      ASSERT_EQ("DONE", EvalJs(GetPrimaryMainFrame(),
                               "register('/service_worker/static_router.js')"));
    } else if (type == TestType::kRaceNetworkAndFetch) {
      ASSERT_EQ("DONE",
                EvalJs(GetPrimaryMainFrame(),
                       "register('/service_worker/static_router_race.js')"));
    }
    observer1.WaitUntilRunning();
    active_version_ = wrapper()->GetLiveVersion(observer1.version_id());
    ASSERT_EQ(blink::EmbeddedWorkerStatus::kRunning,
              active_version_->running_status());

    // Stop the current running service worker.
    StopServiceWorker(active_version_.get());
    ASSERT_EQ(blink::EmbeddedWorkerStatus::kStopped,
              active_version_->running_status());

    // Remove any UKMs recorded during setup
    test_ukm_recorder().Purge();
  }

  int GetRequestCount(const std::string& relative_url) const {
    const auto& it = request_log_.find(relative_url);
    if (it == request_log_.end()) {
      return 0;
    }
    return it->second.size();
  }

  EvalJsResult GetInnerText() {
    return EvalJs(GetPrimaryMainFrame(), "document.body.innerText;");
  }

  scoped_refptr<ServiceWorkerVersion> version() { return active_version_; }

  base::HistogramTester& histogram_tester() { return histogram_tester_; }

  void WaitUntilRelativeUrlStoredInCache(const std::string& relative_url) {
    StoragePartition* partition = shell()
                                      ->web_contents()
                                      ->GetBrowserContext()
                                      ->GetDefaultStoragePartition();
    int retries = 10;
    while (retries-- > 0) {
      if (CacheStorageDataChecker::Exist(
              partition->GetCacheStorageControl(),
              embedded_test_server()->base_url(), std::string("test"),
              embedded_test_server()->GetURL(relative_url)) ==
          CacheStorageDataChecker::Status::kExist) {
        return;
      }
      EXPECT_TRUE(ExecJs(GetPrimaryMainFrame(),
                         R"(
          caches.open("test").then((c) => {
              const headers = new Headers();
              headers.append('Content-Type', 'text/html');
              headers.append('X-Response-From', 'cache');
              const options = {
                  status: 200,
                  statusText: 'Custom response from cache',
                  headers
              };
              const response = new Response(
                  '[ServiceWorkerStaticRouter] Response from the cache',
                  options);
              c.put("/service_worker/cache_hit", response.clone());
              c.put("/service_worker/cache_with_name", response.clone());
              c.put("/service_worker/cache_with_wrong_name", response.clone());
          });)"));
    }
  }

  void WaitUntilOpaqueResponseStoredInCache(const std::string& relative_url,
                                            const GURL& cross_origin_url) {
    StoragePartition* partition = shell()
                                      ->web_contents()
                                      ->GetBrowserContext()
                                      ->GetDefaultStoragePartition();
    int retries = 10;
    while (retries-- > 0) {
      if (CacheStorageDataChecker::Exist(
              partition->GetCacheStorageControl(),
              embedded_test_server()->base_url(), std::string("test"),
              embedded_test_server()->GetURL(relative_url)) ==
          CacheStorageDataChecker::Status::kExist) {
        return;
      }
      EXPECT_EQ("opaque", EvalJs(GetPrimaryMainFrame(),
                                 JsReplace(R"(
          (async () => {
            const iframe = document.createElement('iframe');
            iframe.src = '/empty.html';
            document.body.appendChild(iframe);
            await new Promise(resolve => iframe.onload = resolve);
            const res = await iframe.contentWindow.fetch($1, { mode:'no-cors'});
            const type = res.type;
            const c = await iframe.contentWindow.caches.open("test");
            await c.put($2, res);
            iframe.remove();
            return type;
          })();)",
                                           cross_origin_url, relative_url)));
    }
    ASSERT_EQ(CacheStorageDataChecker::Exist(
                  partition->GetCacheStorageControl(),
                  embedded_test_server()->base_url(), std::string("test"),
                  embedded_test_server()->GetURL(relative_url)),
              CacheStorageDataChecker::Status::kExist);
  }

 private:
  void RegisterRequestHandlerForTest() {
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (request.GetURL().GetPath().contains("/service_worker/direct") ||
              request.GetURL().GetPath().contains(
                  "/service_worker/direct_if_not_running") ||
              request.GetURL().GetPath().contains(
                  "/service_worker/cache_with_wrong_name") ||
              request.GetURL().GetPath().contains(
                  "/service_worker/cache_miss") ||
              request.GetURL().GetPath().contains(
                  "/service_worker/not_not_match")) {
            auto http_response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            http_response->set_code(net::HTTP_OK);
            http_response->set_content_type("text/plain");
            http_response->set_content(
                "[ServiceWorkerStaticRouter] "
                "Response from the network");
            return http_response;
          }
          if (request.GetURL().GetPath().contains(
                  "/service_worker/race_network_and_fetch")) {
            auto http_response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            http_response->set_code(net::HTTP_OK);
            http_response->set_content_type("text/plain");
            http_response->set_content(
                "[ServiceWorkerStaticRouter] "
                "Response from the race network");
            return http_response;
          }
          return nullptr;
        }));
  }

  void RegisterRequestMonitorForRequestCount() {
    embedded_test_server()->RegisterRequestMonitor(base::BindRepeating(
        &ServiceWorkerStaticRouterBrowserTest::MonitorRequestHandler,
        base::Unretained(this)));
  }
  void MonitorRequestHandler(const net::test_server::HttpRequest& request) {
    request_log_[request.relative_url].push_back(request);
  }

  base::test::ScopedFeatureList feature_list_;
  std::map<std::string, std::vector<net::test_server::HttpRequest>>
      request_log_;
  scoped_refptr<ServiceWorkerVersion> active_version_;
  base::HistogramTester histogram_tester_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> test_ukm_recorder_;
};

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       MainResourceFromFetchEventRule) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  // UKM records reloads conducted in `ReloadBlockUntilNavigationComplete`.
  // Remove them to make sue UKM only has record for main test.
  test_ukm_recorder().Purge();

  const std::string relative_url = "/service_worker/fetch_event_rule";
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the fetch handler",
            GetInnerText());
  // The result should be got from the fetch handler, and no network access is
  // expected.
  EXPECT_EQ(0, GetRequestCount(relative_url));

  // Check if the ukm shows the expected matched / actual source
  auto entries = test_ukm_recorder().GetEntriesByName(
      MainResourceLoadCompletedUkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);

  auto* entry = entries[0].get();

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry,
      MainResourceLoadCompletedUkmEntry::kMatchedFirstRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kFetchEvent));

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry, MainResourceLoadCompletedUkmEntry::kActualRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kFetchEvent));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       MainResourceNoRuleMatchedResponseFromFetchHandler) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  // UKM records reloads conducted in `ReloadBlockUntilNavigationComplete`.
  // Remove them to make sue UKM only has record for main test.
  test_ukm_recorder().Purge();

  const std::string relative_url = "/service_worker/fetch_handler";
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the fetch handler",
            GetInnerText());
  // The result should be got from the fetch handler, and no network access is
  // expected.
  EXPECT_EQ(0, GetRequestCount(relative_url));

  // Check if the ukm shows the expected matched / actual source
  auto entries = test_ukm_recorder().GetEntriesByName(
      MainResourceLoadCompletedUkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);

  auto* entry = entries[0].get();

  EXPECT_FALSE(ukm::TestAutoSetUkmRecorder::EntryHasMetric(
      entry,
      MainResourceLoadCompletedUkmEntry::kMatchedFirstRouterSourceTypeName));

  EXPECT_FALSE(ukm::TestAutoSetUkmRecorder::EntryHasMetric(
      entry, MainResourceLoadCompletedUkmEntry::kActualRouterSourceTypeName));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       MainResourceFromNetworkRule) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  WorkerRunningStatusObserver observer(public_context());
  const std::string relative_url = "/service_worker/direct";
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the network",
            GetInnerText());
  // The result should be got from the network.
  EXPECT_EQ(1, GetRequestCount(relative_url));

  // Ensure the ServiceWorker will start even if the navigation results in the
  // fallback via Static Routing.
  observer.WaitUntilRunning();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version()->running_status());
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.StartWorker.Purpose",
      static_cast<int>(ServiceWorkerMetrics::EventType::STATIC_ROUTER), 1);

  // Check if the ukm shows the expected matched / actual source
  auto entries = test_ukm_recorder().GetEntriesByName(
      MainResourceLoadCompletedUkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);

  auto* entry = entries[0].get();
  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry,
      MainResourceLoadCompletedUkmEntry::kMatchedFirstRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kNetwork));

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry, MainResourceLoadCompletedUkmEntry::kActualRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kNetwork));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       SubresourceNoRuleMatchedResponseFromFetchHandler) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  StopServiceWorker(version().get());
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the fetch handler",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('/service_worker/fetch_handler').then(response => "
                   "response.text())"));
  // The result should be got from the fetch handler, and no network access is
  // expected.
  EXPECT_EQ(0, GetRequestCount("/service_worker/fetch_handler"));
  // Fetch handler source starts the ServiceWorker.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version()->running_status());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       SubresourceFromNetworkRule) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  StopServiceWorker(version().get());
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('/service_worker/direct').then(response => "
                   "response.text())"));
  // The result should be got from the network.
  EXPECT_EQ(1, GetRequestCount("/service_worker/direct"));
  // Network fallback doesn't start the ServiceWorker.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version()->running_status());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       MainResourceRaceNetworkAndFetch) {
  SetupAndRegisterServiceWorker(TestType::kRaceNetworkAndFetch);
  WorkerRunningStatusObserver observer(public_context());
  // If the race happens, we expect the network access happens twice;
  // the browser process directly fetch from the network, and the SW fetch
  // handler calls fetch API to fetch from the network.  The latter one
  // can be deduped, and enforcing clone to avoid the dedupe.
  const std::string relative_url =
      "/service_worker/race_network_and_fetch?sw_clone_pass_through";
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the race network",
            GetInnerText());

  while (GetRequestCount(relative_url) != 2) {
    base::RunLoop().RunUntilIdle();
  }
  // two fetches for clone.
  EXPECT_EQ(2, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       SubresourceRaceNetworkAndFetch) {
  SetupAndRegisterServiceWorker(TestType::kRaceNetworkAndFetch);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  // If the race happens, we expect the network access happens twice;
  // the browser process directly fetch from the network, and the SW fetch
  // handler calls fetch API to fetch from the network.  The latter one
  // can be deduped, and enforcing clone to avoid the dedupe.
  const std::string relative_url =
      "/service_worker/race_network_and_fetch?sw_clone_pass_through";
  EXPECT_EQ(
      "[ServiceWorkerStaticRouter] Response from the race network",
      EvalJs(GetPrimaryMainFrame(), "fetch('" + relative_url +
                                        "')"
                                        ".then(response => response.text())"));

  while (GetRequestCount(relative_url) != 2) {
    base::RunLoop().RunUntilIdle();
  }
  // two fetches for clone.
  EXPECT_EQ(2, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       MainResourceRunningStatus) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  WorkerRunningStatusObserver observer(public_context());
  const std::string relative_url = "/service_worker/direct_if_not_running";

  // Initial state is stopped, and should go to network.
  ASSERT_EQ(blink::EmbeddedWorkerStatus::kStopped, version()->running_status());
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the network",
            GetInnerText());
  // The result should be got from the network.
  EXPECT_EQ(1, GetRequestCount(relative_url));

  // Since the ServiceWorker will start after using static routing,
  // wait for that.
  observer.WaitUntilRunning();
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version()->running_status());

  // Ensure that the fetch handler is used this time.
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the fetch handler",
            GetInnerText());
  // The result should not be got from the network, and access count
  // should not change.
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       SubresourceRunningStatus) {
  const std::string relative_url = "/service_worker/direct_if_not_running";
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  StopServiceWorker(version().get());
  ASSERT_EQ(blink::EmbeddedWorkerStatus::kStopped, version()->running_status());
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the network",
            EvalJs(GetPrimaryMainFrame(), "fetch('" + relative_url +
                                              "').then(response => "
                                              "response.text())"));
  // The result should be got from the network.
  EXPECT_EQ(1, GetRequestCount(relative_url));

  // Start service worker, and the result should eventually got from
  // the fetch handler.
  EXPECT_EQ(StartServiceWorker(version().get()),
            blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version()->running_status());
  // We know there is a delay to make the renderer know the running
  // status. Or, test will timeout.
  for (;;) {
    auto result = EvalJs(GetPrimaryMainFrame(), "fetch('" + relative_url +
                                                    "').then(response => "
                                                    "response.text())");
    if (result != "[ServiceWorkerStaticRouter] Response from the network") {
      EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the fetch handler",
                result);
      break;
    }
  }
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       MainResourceCacheStorageHit) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  WorkerRunningStatusObserver observer(public_context());
  const std::string relative_url = "/service_worker/cache_hit";
  WaitUntilRelativeUrlStoredInCache(relative_url);
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the cache",
            GetInnerText());
  // The result should be got from the cache.
  EXPECT_EQ(0, GetRequestCount(relative_url));

  // Check if the ukm shows the expected matched / actual source
  auto entries = test_ukm_recorder().GetEntriesByName(
      MainResourceLoadCompletedUkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);

  auto* entry = entries[0].get();

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry,
      MainResourceLoadCompletedUkmEntry::kMatchedFirstRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kCache));

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry, MainResourceLoadCompletedUkmEntry::kActualRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kCache));

  ukm::TestAutoSetUkmRecorder::EntryHasMetric(
      entry, MainResourceLoadCompletedUkmEntry::kCacheLookupTimeName);

  histogram_tester().ExpectBucketCount(
      "ServiceWorker.StaticRouter.MainResource.ValidResponse", true, 1);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       MainResourceCacheStorageMissThenNetworkFallback) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  WorkerRunningStatusObserver observer(public_context());
  const std::string relative_url = "/service_worker/cache_miss";
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the network",
            GetInnerText());
  // The result should be got from the network.
  EXPECT_EQ(1, GetRequestCount(relative_url));

  // Check if the ukm shows the expected matched / actual source
  auto entries = test_ukm_recorder().GetEntriesByName(
      MainResourceLoadCompletedUkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);

  auto* entry = entries[0].get();

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry,
      MainResourceLoadCompletedUkmEntry::kMatchedFirstRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kCache));

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry, MainResourceLoadCompletedUkmEntry::kActualRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kNetwork));

  ukm::TestAutoSetUkmRecorder::EntryHasMetric(
      entry, MainResourceLoadCompletedUkmEntry::kCacheLookupTimeName);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       MainResourceCacheStorageHitWithName) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  WorkerRunningStatusObserver observer(public_context());
  const std::string relative_url = "/service_worker/cache_with_name";
  WaitUntilRelativeUrlStoredInCache(relative_url);
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the cache",
            GetInnerText());
  // The result should be got from the cache.
  EXPECT_EQ(0, GetRequestCount(relative_url));

  // Check if the ukm shows the expected matched / actual source
  auto entries = test_ukm_recorder().GetEntriesByName(
      MainResourceLoadCompletedUkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);

  auto* entry = entries[0].get();

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry,
      MainResourceLoadCompletedUkmEntry::kMatchedFirstRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kCache));

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry, MainResourceLoadCompletedUkmEntry::kActualRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kCache));

  ukm::TestAutoSetUkmRecorder::EntryHasMetric(
      entry, MainResourceLoadCompletedUkmEntry::kCacheLookupTimeName);

  histogram_tester().ExpectBucketCount(
      "ServiceWorker.StaticRouter.MainResource.ValidResponse", true, 1);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       MainResourceCacheStorageMissDueToNameMismatch) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  ReloadBlockUntilNavigationsComplete(shell(), 1);

  // UKM records reloads conducted in `ReloadBlockUntilNavigationComplete`.
  // Remove them to make sue UKM only has record for main test.
  test_ukm_recorder().Purge();

  const std::string relative_url = "/service_worker/cache_with_wrong_name";
  WaitUntilRelativeUrlStoredInCache(relative_url);
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the network",
            GetInnerText());
  // Due to the cache miss, the result should be got from the network.
  EXPECT_EQ(1, GetRequestCount(relative_url));

  // Check if the ukm shows the expected matched / actual source
  auto entries = test_ukm_recorder().GetEntriesByName(
      MainResourceLoadCompletedUkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);

  auto* entry = entries[0].get();

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry,
      MainResourceLoadCompletedUkmEntry::kMatchedFirstRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kCache));

  ukm::TestAutoSetUkmRecorder::ExpectEntryMetric(
      entry, MainResourceLoadCompletedUkmEntry::kActualRouterSourceTypeName,
      static_cast<std::int64_t>(
          network::mojom::ServiceWorkerRouterSourceType::kNetwork));

  ukm::TestAutoSetUkmRecorder::EntryHasMetric(
      entry, MainResourceLoadCompletedUkmEntry::kCacheLookupTimeName);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       SubresourceCacheStorageHit) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  StopServiceWorker(version().get());

  const std::string relative_url = "/service_worker/cache_hit";
  WaitUntilRelativeUrlStoredInCache(relative_url);
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the cache",
            EvalJs(GetPrimaryMainFrame(), "fetch('" + relative_url +
                                              "').then(response => "
                                              "response.text())"));
  // The result should be got from the cache, and no network access is
  // expected.
  EXPECT_EQ(0, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       SubresourceCacheStorageMiss) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  StopServiceWorker(version().get());

  const std::string relative_url = "/service_worker/cache_miss";
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the network",
            EvalJs(GetPrimaryMainFrame(), "fetch('" + relative_url +
                                              "').then(response => "
                                              "response.text())"));
  // Due to the cache miss, the result should be got from the network.
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       SubresourceCacheStorageHitWithName) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  StopServiceWorker(version().get());

  const std::string relative_url = "/service_worker/cache_with_name";
  WaitUntilRelativeUrlStoredInCache(relative_url);
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the cache",
            EvalJs(GetPrimaryMainFrame(), "fetch('" + relative_url +
                                              "').then(response => "
                                              "response.text())"));
  // The result should be got from the cache, and no network access is
  // expected.
  EXPECT_EQ(0, GetRequestCount(relative_url));

  // Sync histograms from the renderer process.
  FetchHistogramsFromChildProcesses();

  // Check UMA (success case should record true).
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.StaticRouter.Subresource.ValidResponse", true, 1);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       SubresourceCacheStorageMissDueToNameMissmatch) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  StopServiceWorker(version().get());

  const std::string relative_url = "/service_worker/cache_with_wrong_name";
  WaitUntilRelativeUrlStoredInCache(relative_url);
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the network",
            EvalJs(GetPrimaryMainFrame(), "fetch('" + relative_url +
                                              "').then(response => "
                                              "response.text())"));
  // Due to the cache miss, the result should be got from the network.
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       MainResourceCacheStorageOpaqueResponseBlocked) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  WorkerRunningStatusObserver observer(public_context());
  const std::string relative_url = "/service_worker/cache_opaque";
  const GURL cross_origin_url =
      embedded_test_server()->GetURL("b.com", "/service_worker/empty.html");
  WaitUntilOpaqueResponseStoredInCache(relative_url, cross_origin_url);

  // Main resource navigation with an opaque cached response should not succeed.
  EXPECT_FALSE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));

  histogram_tester().ExpectBucketCount(
      "ServiceWorker.StaticRouter.MainResource.ValidResponse", false, 1);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       IframeCacheStorageOpaqueResponseBlocked) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  WorkerRunningStatusObserver observer(public_context());
  const std::string relative_url = "/service_worker/cache_opaque";
  const GURL cross_origin_url =
      embedded_test_server()->GetURL("b.com", "/service_worker/empty.html");
  WaitUntilOpaqueResponseStoredInCache(relative_url, cross_origin_url);

  EXPECT_TRUE(ExecJs(GetPrimaryMainFrame(), R"(
      const iframe = document.createElement('iframe');
      iframe.id = 'test_iframe';
      iframe.src = '/service_worker/cache_opaque';
      document.body.appendChild(iframe);
  )"));

  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  histogram_tester().ExpectBucketCount(
      "ServiceWorker.StaticRouter.MainResource.ValidResponse", false, 1);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       SubresourceCacheStorageOpaqueResponseBlocked) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  StopServiceWorker(version().get());

  const std::string relative_url = "/service_worker/cache_opaque";
  const GURL cross_origin_url =
      embedded_test_server()->GetURL("b.com", "/service_worker/empty.html");
  WaitUntilOpaqueResponseStoredInCache(relative_url, cross_origin_url);

  EXPECT_EQ(
      "TypeError: Failed to fetch",
      EvalJs(GetPrimaryMainFrame(),
             "fetch('" + relative_url +
                 "').then(() => 'FETCH_SUCCEEDED').catch(e => e.name + ': ' + "
                 "e.message)"));

  FetchHistogramsFromChildProcesses();

  histogram_tester().ExpectBucketCount(
      "ServiceWorker.StaticRouter.Subresource.ValidResponse", false, 1);
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest,
                       FetchEventShouldBeUsedWithFetchHandler) {
  StartServerAndNavigateToSetup();

  const GURL create_service_worker_url(embedded_test_server()->GetURL(
      "/service_worker/create_service_worker.html"));

  WorkerRunningStatusObserver observer1(public_context());
  ASSERT_TRUE(NavigateToURL(shell(), create_service_worker_url));
  ASSERT_EQ("DONE",
            EvalJs(GetPrimaryMainFrame(),
                   "register('/service_worker/static_router_no_handler.js')"));
  observer1.WaitUntilRunning();
  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer1.version_id());
  // Expected to raise during addRoutes.
  // No route should be added.
  EXPECT_FALSE(version->router_evaluator());
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest, MainResourceNot) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  WorkerRunningStatusObserver observer(public_context());
  const std::string relative_url = "/service_worker/not_not_match";
  WaitUntilRelativeUrlStoredInCache(relative_url);
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the network",
            GetInnerText());
  // The result should be got from the network.
  EXPECT_EQ(1, GetRequestCount(relative_url));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerStaticRouterBrowserTest, SubresourceNot) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  ReloadBlockUntilNavigationsComplete(shell(), 1);
  StopServiceWorker(version().get());
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the network",
            EvalJs(GetPrimaryMainFrame(),
                   "fetch('/service_worker/not_not_match').then(response => "
                   "response.text())"));
  // The result should be got from the network.
  EXPECT_EQ(1, GetRequestCount("/service_worker/not_not_match"));
  // Network fallback doesn't start the ServiceWorker.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version()->running_status());
}

// Test class for static routing API, if disables starting the ServiceWorker
// automatically when the request matches the registered route.
class ServiceWorkerStaticRouterDisablingServiceWorkerStartBrowserTest
    : public ServiceWorkerStaticRouterBrowserTest {
 public:
  ServiceWorkerStaticRouterDisablingServiceWorkerStartBrowserTest() {
    feature_list_.InitWithFeatures(
        {}, {features::kServiceWorkerStaticRouterStartServiceWorker});
  }
  ~ServiceWorkerStaticRouterDisablingServiceWorkerStartBrowserTest() override =
      default;
  base::HistogramTester& histogram_tester() { return histogram_tester_; }

 private:
  base::test::ScopedFeatureList feature_list_;
  base::HistogramTester histogram_tester_;
};

IN_PROC_BROWSER_TEST_F(
    ServiceWorkerStaticRouterDisablingServiceWorkerStartBrowserTest,
    MainResourceNetworkFallback) {
  SetupAndRegisterServiceWorker(TestType::kNetwork);
  WorkerRunningStatusObserver observer(public_context());
  const std::string relative_url = "/service_worker/direct";
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL(relative_url)));
  EXPECT_EQ("[ServiceWorkerStaticRouter] Response from the network",
            GetInnerText());
  // The result should be got from the network.
  EXPECT_EQ(1, GetRequestCount(relative_url));

  // Ensure the ServiceWorker won't start if the navigation results in the
  // fallback via Static Routing.
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version()->running_status());
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.StartWorker.Purpose",
      static_cast<int>(ServiceWorkerMetrics::EventType::STATIC_ROUTER), 0);
}

// Test class for synthetic response (crbug.com/352578800) browsertest.
class ServiceWorkerSyntheticResponseBrowserTest
    : public ServiceWorkerBrowserTest,
      public testing::WithParamInterface<std::tuple<
          bool,
          blink::features::ServiceWorkerSyntheticResponseProcessingMode,
          bool>> {
 public:
  static constexpr char kHostname[] = "synthetic-response.test";
  static constexpr char kTargetPath[] =
      "/service_worker/synthetic_response?query=";
  static constexpr std::string_view kWorkerFetchScript = R"(
    new Promise((resolve, reject) => {
      const script = `
        fetch(location.origin + '/service_worker/empty.html')
          .then(r => r.status)
          .then(status => postMessage({status}))
          .catch(err => postMessage({error: err.toString()}));
      `;
      const blob = new Blob([script], {type: 'application/javascript'});
      const worker = new Worker(URL.createObjectURL(blob));
      worker.onmessage = (e) => {
        if (e.data.status) {
          resolve(e.data.status);
        } else {
          reject(e.data.error);
        }
      };
      worker.onerror = (err) => reject(err.message);
    })
  )";

  ServiceWorkerSyntheticResponseBrowserTest()
      : allowed_url_(GURL(base::StrCat({"https://", kHostname, kTargetPath}))) {
    feature_list_.InitWithFeaturesAndParameters(
        {{blink::features::kServiceWorkerSyntheticResponse,
          {{blink::features::kServiceWorkerSyntheticResponseAllowedUrl.name,
            allowed_url_.spec()},
           {blink::features::kServiceWorkerSyntheticResponseOffMainThread.name,
            GetProcessingModeFeatureParamString()},
           {blink::features::
                kServiceWorkerSyntheticResponseSkipUnnecessaryBuffering.name,
            IsUnnecessaryBufferingSkipped() ? "true" : "false"}}},
         {network::features::kURLLoaderUseProvidedResponseBodyStream, {}},
         {network::features::kServiceWorkerSyntheticResponseHeaderCheck, {}}},
        {features::kPrerender2FallbackPrefetchSpecRules});
    prerender_helper_ = std::make_unique<content::test::PrerenderTestHelper>(
        base::BindRepeating(
            &ServiceWorkerSyntheticResponseBrowserTest::web_contents,
            base::Unretained(this)));
  }

  ~ServiceWorkerSyntheticResponseBrowserTest() override = default;

  void SetUpOnMainThread() override {
    mock_cert_verifier_.mock_cert_verifier()->set_default_result(net::OK);
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    RegisterRequestHandlerForSlowResponsePage(embedded_test_server());
    https_server_->ServeFilesFromSourceDirectory(GetTestDataFilePath());
    RegisterRequestHandlerForSlowResponsePage(https_server());
    prerender_helper_->RegisterServerRequestMonitor(https_server());
    ASSERT_TRUE(https_server_->InitializeAndListen());
    https_server_->StartAcceptingConnections();
    ServiceWorkerBrowserTest::SetUpOnMainThread();
    ServiceWorkerSyntheticResponseManager::SetDryRunMode(IsDryRunMode());
  }

  RenderFrameHost* GetPrimaryMainFrame() {
    return web_contents()->GetPrimaryMainFrame();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ServiceWorkerBrowserTest::SetUpCommandLine(command_line);
    mock_cert_verifier_.SetUpCommandLine(command_line);
  }

  void SetUpInProcessBrowserTestFixture() override {
    ServiceWorkerBrowserTest::SetUpInProcessBrowserTestFixture();
    mock_cert_verifier_.SetUpInProcessBrowserTestFixture();
  }

  void TearDownInProcessBrowserTestFixture() override {
    ServiceWorkerBrowserTest::TearDownInProcessBrowserTestFixture();
    mock_cert_verifier_.TearDownInProcessBrowserTestFixture();
    ASSERT_TRUE(https_server_->ShutdownAndWaitUntilComplete());
  }

  net::EmbeddedTestServer* https_server() { return https_server_.get(); }
  WebContents* web_contents() const { return shell()->web_contents(); }

  const GURL& allowed_url() const { return allowed_url_; }

  EvalJsResult GetInnerText() {
    return EvalJs(GetPrimaryMainFrame(), "document.body.innerText;");
  }

  content::test::PrerenderTestHelper* prerender_helper() {
    return prerender_helper_.get();
  }

 protected:
  base::HistogramTester& histogram_tester() { return histogram_tester_; }
  void SetUpMockContentBrowserClient() {
    mock_content_browser_client = std::make_unique<MockContentBrowserClient>();
    mock_content_browser_client->set_synthetic_response_enabled(true);
  }
  bool IsDryRunMode() { return std::get<0>(GetParam()); }
  blink::features::ServiceWorkerSyntheticResponseProcessingMode
  GetProcessingMode() {
    return std::get<1>(GetParam());
  }
  std::string GetProcessingModeFeatureParamString() {
    switch (GetProcessingMode()) {
      case blink::features::ServiceWorkerSyntheticResponseProcessingMode::
          kDefault:
        return "default";
      case blink::features::ServiceWorkerSyntheticResponseProcessingMode::
          kBackgroundThread:
        return "background_thread";
      case blink::features::ServiceWorkerSyntheticResponseProcessingMode::
          kNetworkService:
        return "network_service";
    }
  }
  bool IsUnnecessaryBufferingSkipped() { return std::get<2>(GetParam()); }

  std::unique_ptr<MockContentBrowserClient> mock_content_browser_client;

 private:
  void RegisterRequestHandlerForSlowResponsePage(
      net::EmbeddedTestServer* test_server) {
    test_server->RegisterRequestHandler(base::BindRepeating(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (!request.GetURL().GetPath().contains(
                  "/service_worker/synthetic_response")) {
            return nullptr;
          }

          if (request.GetURL().GetQuery().contains("redirect")) {
            auto response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            response->set_code(net::HTTP_TEMPORARY_REDIRECT);
            response->AddCustomHeader(
                "Location", request.GetURL().GetPath() + "?query=bar");
            return response;
          }

          const bool is_slow =
              request.GetURL().GetQuery().contains("server_slow");

          std::string csp = "script-src 'unsafe-inline'";
          if (request.GetURL().GetQuery().contains("allow_worker")) {
            csp += "; worker-src 'self' blob:";
          }

          std::string headers = base::StrCat({
              "HTTP/1.1 200 OK\r\n",
              "Connection: close\r\n",
              "Content-Type: text/html\r\n",
              "Service-Worker-Synthetic-Response: ?1\r\n",
              "Content-Security-Policy: ",
              csp,
              "\r\n",
              "Date: Fri, 27 Jun 2025 10:50:00 JST\r\n",
              "Test-Duplicated-Header: x\r\n",
          });

          if (request.GetURL().GetQuery().contains(
                  "header_mismatch_ignored_header")) {
            headers += "Alt-Svc: h2=\":443\"; ma=2592000;\r\n";
          } else if (request.GetURL().GetQuery().contains(
                         "header_mismatch_with_duplicated_header")) {
            headers +=
                "Test-Duplicated-Header: y, z\r\n"
                "Test-Duplicated-Header: x\r\n";
          } else if (request.GetURL().GetQuery().contains("header_mismatch")) {
            headers += "X-Inconsistent-Header: ?1\r\n";
          }

          std::string content;
          if (request.GetURL().GetQuery().contains("echo=foo")) {
            content = "[SyntheticResponse] foo";
          } else if (request.GetURL().GetQuery().contains("echo=bar")) {
            content = "[SyntheticResponse] bar";
          } else if (request.GetURL().GetQuery().contains(
                         "inline_script_without_csp")) {
            content = "<script>window.is_inline_script_executed=true;</script>";
          } else if (request.GetURL().GetQuery().contains(
                         "inline_script_with_csp")) {
            content =
                "<meta http-equiv=\"Content-Security-Policy\" "
                "content=\"script-src 'nonce-jDHFShrQe4XmmH47DWyhaQ'\" />"
                "<script nonce=\"jDHFShrQe4XmmH47DWyhaQ\">"
                "window.is_inline_script_executed=true;</script>";
          } else if (request.GetURL().GetQuery().contains("allow_worker")) {
            content =
                "<meta http-equiv=\"Content-Security-Policy\" "
                "content=\"script-src 'unsafe-inline'; worker-src 'self' "
                "blob:; "
                "connect-src 'self'\" />"
                "[SyntheticResponse] Response from the network";
          } else {
            content = is_slow ? "[SyntheticResponse] "
                                "Slow response from the network"
                              : "[SyntheticResponse] "
                                "Response from the network";
          }

          if (is_slow) {
            base::PlatformThread::Sleep(base::Seconds(2));
          }

          // Use `RawHttpResponse` instead of `BasicHttpResponse`, since
          // `BasicHttpResponse` automatically sets `Content-Length` header to
          // the response, which makes header always insonsistent in tests.
          return std::make_unique<net::test_server::RawHttpResponse>(headers,
                                                                     content);
        }));
  }

  std::unique_ptr<net::EmbeddedTestServer> https_server_;
  base::test::ScopedFeatureList feature_list_;
  GURL allowed_url_;
  ContentMockCertVerifier mock_cert_verifier_;
  base::HistogramTester histogram_tester_;
  std::unique_ptr<content::test::PrerenderTestHelper> prerender_helper_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ServiceWorkerSyntheticResponseBrowserTest,
    testing::Combine(
        testing::Bool(),
        testing::Values(
            blink::features::ServiceWorkerSyntheticResponseProcessingMode::
                kDefault,
            blink::features::ServiceWorkerSyntheticResponseProcessingMode::
                kBackgroundThread,
            blink::features::ServiceWorkerSyntheticResponseProcessingMode::
                kNetworkService),
        testing::Bool()));

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       FakeRegistration) {
  GURL::Replacements replacements;
  replacements.ClearQuery();
  replacements.SetPathStr("/service_worker");
  const GURL client_url = allowed_url().ReplaceComponents(replacements);

  // Ensure `client_url` has a fake service worker registration if the
  // URL is in the allowed URLs.
  EXPECT_EQ(
      FindRegistration(GURL(client_url.spec() + "/synthetic_response?query=")),
      blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(FindRegistration(
                GURL(client_url.spec() + "/synthetic_response?query=foo")),
            blink::ServiceWorkerStatusCode::kOk);

  // The registration is not found if the query param is added to the allowlist,
  // and not in the client url.
  EXPECT_EQ(FindRegistration(GURL(client_url.spec() + "/synthetic_response")),
            blink::ServiceWorkerStatusCode::kErrorNotFound);
  // The registration is not found if the query param is wrong.
  EXPECT_EQ(
      FindRegistration(GURL(client_url.spec() + "/synthetic_response?foo=")),
      blink::ServiceWorkerStatusCode::kErrorNotFound);
  // The registration is not found if the pathname is wrong.
  EXPECT_EQ(FindRegistration(GURL(client_url.spec() + "/empty.html")),
            blink::ServiceWorkerStatusCode::kErrorNotFound);
  EXPECT_EQ(FindRegistration(GURL(client_url.spec() + "/empty.html?query=foo")),
            blink::ServiceWorkerStatusCode::kErrorNotFound);
  // The registration is not found if the origin is different.
  EXPECT_EQ(FindRegistration(embedded_test_server()->GetURL(
                base::StrCat({"/service_worker/synthetic_response?foo="}))),
            blink::ServiceWorkerStatusCode::kErrorNotFound);
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       MatchedPageIsServiceWorkerControlled) {
  SetUpMockContentBrowserClient();
  // Navigated URL matched with the URL in the allowlist is controlled by
  // ServiceWorker.
  EXPECT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kHostname, base::StrCat({kTargetPath, "foo"}))));
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));
  EXPECT_EQ("[SyntheticResponse] Response from the network", GetInnerText());
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       SubresourceAndWorkerSubresourceBypassServiceWorker) {
  SetUpMockContentBrowserClient();
  EXPECT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kHostname,
                             base::StrCat({kTargetPath, "foo&allow_worker"}))));
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));

  // Main frame subresource fetch should succeed and bypass Service Worker.
  EXPECT_EQ(200,
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "fetch('/service_worker/empty.html').then(r => r.status)"));

  // Dedicated Worker subresource fetch should also succeed and bypass Service
  // Worker.
  EXPECT_EQ(200, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                        kWorkerFetchScript));

  FetchHistogramsFromChildProcesses();
  histogram_tester().ExpectTotalCount("ServiceWorker.Subresource.Handled.Type2",
                                      0);
  histogram_tester().ExpectTotalCount(
      "ServiceWorker.Subresource.Fallbacked.Type2", 0);
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       SubresourceBypassServiceWorker_OnReload) {
  SetUpMockContentBrowserClient();
  const GURL target_url = https_server()->GetURL(
      kHostname, base::StrCat({kTargetPath, "foo&allow_worker"}));
  EXPECT_TRUE(NavigateToURL(shell(), target_url));
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));

  // Reload the page.
  TestNavigationObserver reload_observer(web_contents());
  shell()->Reload();
  reload_observer.Wait();
  EXPECT_TRUE(reload_observer.last_navigation_succeeded());

  // Main frame subresource fetch should succeed and bypass Service Worker.
  EXPECT_EQ(200,
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "fetch('/service_worker/empty.html').then(r => r.status)"));

  // Dedicated Worker subresource fetch should also succeed and bypass Service
  // Worker.
  EXPECT_EQ(200, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                        kWorkerFetchScript));

  FetchHistogramsFromChildProcesses();
  histogram_tester().ExpectTotalCount("ServiceWorker.Subresource.Handled.Type2",
                                      0);
  histogram_tester().ExpectTotalCount(
      "ServiceWorker.Subresource.Fallbacked.Type2", 0);
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       SubresourceBypassServiceWorker_OnBackNavigation) {
  SetUpMockContentBrowserClient();
  // Disable BackForwardCache so that `GoBack()` triggers a full navigation
  // loader pass with `net::LOAD_SKIP_CACHE_VALIDATION` rather than restoring
  // a cached RenderFrameHost from memory.
  DisableBackForwardCacheForTesting(web_contents(),
                                    BackForwardCache::TEST_REQUIRES_NO_CACHING);

  const GURL first_url = https_server()->GetURL(
      kHostname, base::StrCat({kTargetPath, "foo&echo=foo&allow_worker"}));
  EXPECT_TRUE(NavigateToURL(shell(), first_url));
  EXPECT_EQ("[SyntheticResponse] foo", GetInnerText());
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.SyntheticResponse.Eligibility",
      static_cast<int>(ServiceWorkerMetrics::SyntheticResponseEligibility::
                           kNotEligibleByNoHeaderStored),
      1);

  const GURL second_url = https_server()->GetURL(
      kHostname, base::StrCat({kTargetPath, "foo&echo=bar&allow_worker"}));
  EXPECT_TRUE(NavigateToURL(shell(), second_url));
  EXPECT_EQ("[SyntheticResponse] bar", GetInnerText());
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.SyntheticResponse.Eligibility",
      static_cast<int>(
          ServiceWorkerMetrics::SyntheticResponseEligibility::kEligible),
      1);

  // Navigate back to `first_url`. Because history navigations set
  // `net::LOAD_SKIP_CACHE_VALIDATION`, synthetic response registration
  // injection is bypassed.
  TestNavigationObserver back_observer(web_contents());
  web_contents()->GetController().GoBack();
  back_observer.Wait();
  EXPECT_TRUE(back_observer.last_navigation_succeeded());
  EXPECT_EQ("[SyntheticResponse] foo", GetInnerText());
  EXPECT_EQ(false, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                          "!!navigator.serviceWorker.controller"));
  histogram_tester().ExpectTotalCount(
      "ServiceWorker.SyntheticResponse.Eligibility", 2);

  // Main frame and Dedicated Worker subresource fetches should succeed and
  // bypass Service Worker.
  EXPECT_EQ(200,
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "fetch('/service_worker/empty.html').then(r => r.status)"));
  EXPECT_EQ(200, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                        kWorkerFetchScript));

  FetchHistogramsFromChildProcesses();
  histogram_tester().ExpectTotalCount("ServiceWorker.Subresource.Handled.Type2",
                                      0);
  histogram_tester().ExpectTotalCount(
      "ServiceWorker.Subresource.Fallbacked.Type2", 0);
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       SubresourceBypassServiceWorker_OnTabRestore) {
  SetUpMockContentBrowserClient();
  const GURL target_url = https_server()->GetURL(
      kHostname, base::StrCat({kTargetPath, "foo&allow_worker"}));
  EXPECT_TRUE(NavigateToURL(shell(), target_url));
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.SyntheticResponse.Eligibility",
      static_cast<int>(ServiceWorkerMetrics::SyntheticResponseEligibility::
                           kNotEligibleByNoHeaderStored),
      1);

  // Restore `target_url` into a new tab using `RestoreType::kRestored`, which
  // sets `net::LOAD_SKIP_CACHE_VALIDATION`. Even though response headers were
  // stored by the initial navigation, the restored tab navigation must bypass
  // synthetic response registration injection.
  Shell* restored_shell = Shell::CreateNewWindow(
      web_contents()->GetBrowserContext(), GURL(), nullptr, gfx::Size());
  std::unique_ptr<NavigationEntry> restored_entry =
      NavigationController::CreateNavigationEntry(
          target_url, Referrer(), /*initiator_origin=*/std::nullopt,
          /*initiator_base_url=*/std::nullopt, ui::PAGE_TRANSITION_RELOAD,
          /*is_renderer_initiated=*/false, std::string(),
          restored_shell->web_contents()->GetBrowserContext(),
          /*blob_url_loader_factory=*/nullptr);
  std::vector<std::unique_ptr<NavigationEntry>> entries;
  entries.push_back(std::move(restored_entry));
  NavigationController& restore_controller =
      restored_shell->web_contents()->GetController();
  restore_controller.Restore(0, RestoreType::kRestored, &entries);
  ASSERT_EQ(0u, entries.size());

  TestNavigationObserver restore_observer(restored_shell->web_contents());
  restore_controller.LoadIfNecessary();
  restore_observer.Wait();
  EXPECT_TRUE(restore_observer.last_navigation_succeeded());
  EXPECT_EQ(false, EvalJs(restored_shell->web_contents()->GetPrimaryMainFrame(),
                          "!!navigator.serviceWorker.controller"));
  histogram_tester().ExpectTotalCount(
      "ServiceWorker.SyntheticResponse.Eligibility", 1);

  // Main frame and Dedicated Worker subresource fetches in the restored tab
  // should succeed and bypass Service Worker.
  EXPECT_EQ(200,
            EvalJs(restored_shell->web_contents()->GetPrimaryMainFrame(),
                   "fetch('/service_worker/empty.html').then(r => r.status)"));
  EXPECT_EQ(200, EvalJs(restored_shell->web_contents()->GetPrimaryMainFrame(),
                        kWorkerFetchScript));

  FetchHistogramsFromChildProcesses();
  histogram_tester().ExpectTotalCount("ServiceWorker.Subresource.Handled.Type2",
                                      0);
  histogram_tester().ExpectTotalCount(
      "ServiceWorker.Subresource.Fallbacked.Type2", 0);
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       SubresourceBypassServiceWorker_OnPrefetch) {
  SetUpMockContentBrowserClient();
  const GURL target_url = https_server()->GetURL(
      kHostname, base::StrCat({kTargetPath, "foo&allow_worker"}));
  EXPECT_TRUE(NavigateToURL(shell(), target_url));
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));

  // Subresource prefetch via <link rel="prefetch"> should succeed and bypass
  // Service Worker.
  const std::string_view prefetch_script = R"(
    new Promise((resolve) => {
      const link = document.createElement('link');
      link.rel = 'prefetch';
      link.href = '/service_worker/empty.html';
      link.onload = () => resolve('loaded');
      link.onerror = () => resolve('error');
      document.head.appendChild(link);
    })
  )";
  EXPECT_EQ("loaded", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                             prefetch_script));

  // Regular subresource fetch should also succeed and bypass Service Worker.
  EXPECT_EQ(200,
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "fetch('/service_worker/empty.html').then(r => r.status)"));

  // Dedicated Worker subresource fetch should also succeed and bypass Service
  // Worker.
  EXPECT_EQ(200, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                        kWorkerFetchScript));

  FetchHistogramsFromChildProcesses();
  histogram_tester().ExpectTotalCount("ServiceWorker.Subresource.Handled.Type2",
                                      0);
  histogram_tester().ExpectTotalCount(
      "ServiceWorker.Subresource.Fallbacked.Type2", 0);
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       SubresourceBypassServiceWorker_OnPrerender) {
  SetUpMockContentBrowserClient();

  // Navigate to an initial non-synthetic-response page.
  const GURL initial_url =
      https_server()->GetURL(kHostname, "/service_worker/empty.html");
  EXPECT_TRUE(NavigateToURL(shell(), initial_url));

  // Prerender the synthetic response target URL.
  const GURL target_url = https_server()->GetURL(
      kHostname, base::StrCat({kTargetPath, "foo&allow_worker"}));
  PrerenderHostId host_id = prerender_helper()->AddPrerender(target_url);
  ASSERT_TRUE(host_id);
  RenderFrameHost* prerender_rfh =
      prerender_helper()->GetPrerenderedMainFrameHost(host_id);
  ASSERT_TRUE(prerender_rfh);

  // Subresource fetch in the prerendered frame before activation should
  // succeed and bypass Service Worker.
  EXPECT_EQ(200,
            EvalJs(prerender_rfh,
                   "fetch('/service_worker/empty.html').then(r => r.status)"));

  // Activate the prerendered page.
  prerender_helper()->NavigatePrimaryPage(target_url);
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));

  // Subresource fetch after activation should also succeed and bypass Service
  // Worker.
  EXPECT_EQ(200,
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "fetch('/service_worker/empty.html').then(r => r.status)"));

  // Dedicated Worker subresource fetch after activation should also succeed and
  // bypass Service Worker.
  EXPECT_EQ(200, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                        kWorkerFetchScript));

  FetchHistogramsFromChildProcesses();
  histogram_tester().ExpectTotalCount("ServiceWorker.Subresource.Handled.Type2",
                                      0);
  histogram_tester().ExpectTotalCount(
      "ServiceWorker.Subresource.Fallbacked.Type2", 0);
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       ResponseHeaderIsStored) {
  SetUpMockContentBrowserClient();
  // Navigate and store the response header.
  EXPECT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(
          kHostname, base::StrCat({kTargetPath, "foo&echo=foo&server_slow"}))));
  EXPECT_EQ("[SyntheticResponse] foo", GetInnerText());
  // Without SyntheticResponse, `responseStart` is 2000ms due to the server
  // delay.
  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     "Math.ceil(performance.getEntriesByType('navigation')[0]."
                     "responseStart) >= 2000"));
  EXPECT_EQ("", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                       "performance.getEntriesByType('navigation')[0]."
                       "deliveryType"));
  EXPECT_LT(0, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                      "performance.getEntriesByType('navigation')[0]."
                      "transferSize"));
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.SyntheticResponse.Eligibility",
      static_cast<int>(ServiceWorkerMetrics::SyntheticResponseEligibility::
                           kNotEligibleByNoHeaderStored),
      1);
  // If dry run mode, `IsHeaderStored` is not recorded.
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.SyntheticResponse.IsHeaderStored", true,
      IsDryRunMode() ? 0 : 1);

  // The second navigation. The browser should have stored the response header
  // from the previous navigation, and receive the response header locally.
  EXPECT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(
          kHostname, base::StrCat({kTargetPath, "foo&echo=bar&server_slow"}))));
  EXPECT_EQ("[SyntheticResponse] bar", GetInnerText());
  // Without SyntheticResponse, `responseStart` doesn't wait for the actual
  // server response.
  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     "Math.ceil(performance.getEntriesByType('navigation')[0]."
                     "responseStart) < 2000"));
  EXPECT_EQ("", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                       "performance.getEntriesByType('navigation')[0]."
                       "deliveryType"));
  EXPECT_LT(0, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                      "performance.getEntriesByType('navigation')[0]."
                      "transferSize"));
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.SyntheticResponse.Eligibility",
      static_cast<int>(
          ServiceWorkerMetrics::SyntheticResponseEligibility::kEligible),
      1);

  histogram_tester().ExpectTotalCount(
      "ServiceWorker.SyntheticResponse.StartRequestToReceiveResponse",
      IsDryRunMode() ? 0 : 2);
  histogram_tester().ExpectTotalCount(
      "ServiceWorker.SyntheticResponse.ReceiveResponseToComplete",
      IsDryRunMode() ? 0 : 2);
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       InlineScriptIsNotAllowedUntilMetaCSPScriptSrc) {
  SetUpMockContentBrowserClient();
  // Navigate and store the response header.
  EXPECT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(kHostname, base::StrCat({kTargetPath, "foo"}))));
  EXPECT_EQ("[SyntheticResponse] Response from the network", GetInnerText());

  // The second navigation. Synthetic response is enabled, inline scripts are
  // blocked until the new CSP is added via <meta> tag.
  EXPECT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(
          kHostname,
          base::StrCat({kTargetPath, "foo&inline_script_without_csp"}))));
  EXPECT_EQ(base::Value(),
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "window.is_inline_script_executed"));

  // The third navigation. Synthetic response is enabled, inline scripts are
  // allowed after the script-src update in <meta> tag.
  EXPECT_TRUE(NavigateToURL(
      shell(), https_server()->GetURL(
                   kHostname,
                   base::StrCat({kTargetPath, "foo&inline_script_with_csp"}))));
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "window.is_inline_script_executed"));
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       HeaderMismatch) {
  SetUpMockContentBrowserClient();
  // Navigate and store the response header.
  EXPECT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(
          kHostname, base::StrCat({kTargetPath, "foo&echo=foo&server_slow"}))));
  EXPECT_EQ("[SyntheticResponse] foo", GetInnerText());
  // Without SyntheticResponse, `responseStart` is 2000ms due to the server
  // delay.
  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     "Math.ceil(performance.getEntriesByType('navigation')[0]."
                     "responseStart) >= 2000"));

  // The second navigation. Headers stored in local and the network are not
  // consistent. If the header mismatch is detected, the browser reloads the
  // page.
  NavigateToURLBlockUntilNavigationsComplete(
      web_contents(),
      https_server()->GetURL(
          kHostname,
          base::StrCat(
              {kTargetPath, "foo&echo=bar&server_slow&header_mismatch"})),
      /*number_of_navigations=*/IsDryRunMode() ? 1 : 2,
      /*ignore_uncommitted_navigations=*/false);
  EXPECT_EQ("[SyntheticResponse] bar", GetInnerText());
  // After the reload, synthetic response is not enabled. `responseStart` is
  // 2000ms due to the server delay.
  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     "Math.ceil(performance.getEntriesByType('navigation')[0]."
                     "responseStart) >= 2000"));
  // Reload navigation doesn't involve service worker anymore. Hence the
  // histogram is not recorded.
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.SyntheticResponse.Eligibility",
      static_cast<int>(ServiceWorkerMetrics::SyntheticResponseEligibility::
                           kNotEligibleByReload),
      0);

  // The fallback body is written to the data pipe.
  bool is_network_service =
      GetProcessingMode() ==
      blink::features::ServiceWorkerSyntheticResponseProcessingMode::
          kNetworkService;
  if (is_network_service) {
    // In kNetworkService mode, the fallback logic is executed in the network
    // service, and the histogram is recorded there.
    FetchHistogramsFromChildProcesses();
  }
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.SyntheticResponse.WriteFallbackBodyResult", MOJO_RESULT_OK,
      IsDryRunMode() ? 0 : 1);
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       HeaderMismatch_DuplicatedHeader) {
  SetUpMockContentBrowserClient();
  // Navigate and store the response header.
  EXPECT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(
          kHostname, base::StrCat({kTargetPath, "foo&echo=foo&server_slow"}))));
  EXPECT_EQ("[SyntheticResponse] foo", GetInnerText());
  // Without SyntheticResponse, `responseStart` is 2000ms due to the server
  // delay.
  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     "Math.ceil(performance.getEntriesByType('navigation')[0]."
                     "responseStart) >= 2000"));

  // The second navigation. Headers stored in local and the network are not
  // consistent by duplicated headers. If the header mismatch is detected, the
  // browser reloads the page.
  NavigateToURLBlockUntilNavigationsComplete(
      web_contents(),
      https_server()->GetURL(kHostname,
                             base::StrCat({kTargetPath,
                                           "foo&echo=bar&server_slow&header_"
                                           "mismatch_with_duplicated_header"})),
      /*number_of_navigations=*/IsDryRunMode() ? 1 : 2,
      /*ignore_uncommitted_navigations=*/false);
  EXPECT_EQ("[SyntheticResponse] bar", GetInnerText());
  // After the reload, synthetic response is not enabled. `responseStart` is
  // 2000ms due to the server delay.
  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     "Math.ceil(performance.getEntriesByType('navigation')[0]."
                     "responseStart) >= 2000"));
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       HeaderMismatch_IgnoredHeader) {
  SetUpMockContentBrowserClient();
  // Navigate and store the response header.
  EXPECT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(
          kHostname, base::StrCat({kTargetPath, "foo&echo=foo&server_slow"}))));
  EXPECT_EQ("[SyntheticResponse] foo", GetInnerText());
  // Without SyntheticResponse, `responseStart` is 2000ms due to the server
  // delay.
  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     "Math.ceil(performance.getEntriesByType('navigation')[0]."
                     "responseStart) >= 2000"));

  // The second navigation. Headers stored in local and the network are not
  // consistent, but the inconsistent header is in the ignored list. This case,
  // the reload won't happen.
  EXPECT_TRUE(NavigateToURL(
      shell(),
      https_server()->GetURL(
          kHostname,
          base::StrCat(
              {kTargetPath,
               "foo&echo=bar&server_slow&header_mismatch_ignored_header"}))));
  EXPECT_EQ("[SyntheticResponse] bar", GetInnerText());
  // Without SyntheticResponse, `responseStart` doesn't wait for the actual
  // server response.
  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     "Math.ceil(performance.getEntriesByType('navigation')[0]."
                     "responseStart) < 2000"));
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       WriteToFallbackBodyFails) {
  if (IsDryRunMode()) {
    // This test is not for the dry-run mode. In the dry-run mode, the browser
    // doesn't write the fallback body.
    return;
  }

  SetUpMockContentBrowserClient();
  // Navigate and store the response header.
  EXPECT_TRUE(NavigateToURL(
      shell(), https_server()->GetURL(
                   kHostname, base::StrCat({kTargetPath, "foo&echo=foo"}))));
  EXPECT_EQ("[SyntheticResponse] foo", GetInnerText());

  // Start the second navigation that triggers the synthetic response path.
  // The navigation will be cancelled by the third navigation.
  GURL mismatch_url = https_server()->GetURL(
      kHostname,
      base::StrCat({kTargetPath, "foo&echo=bar&server_slow&header_mismatch"}));
  TestNavigationManager mismatch_manager(web_contents(), mismatch_url);
  shell()->LoadURL(mismatch_url);

  // 1. Wait for the navigation to commit headers.
  // The synthetic response starts immediately with cached headers.
  EXPECT_TRUE(mismatch_manager.WaitForResponse());
  mismatch_manager.ResumeNavigation();
  EXPECT_TRUE(mismatch_manager.WaitForNavigationFinished());

  // 2. Immediately navigate to another URL to cancel the previous navigation's
  // body load. This closes the consumer end of the data pipe in the renderer.
  // We use a cross-site URL to ensure a clean cancellation.
  GURL cancel_url("http://example.com");
  TestNavigationManager cancel_manager(web_contents(), cancel_url);
  shell()->LoadURL(cancel_url);
  EXPECT_TRUE(cancel_manager.WaitForNavigationFinished());

  // 3. The server delay (2s) will eventually expire, triggering the header
  // mismatch logic. NotifyReloading() will be called, and its write to the
  // data pipe will fail with MOJO_RESULT_FAILED_PRECONDITION because we
  // navigated away and the previous document was destroyed.
  // The test passes if it doesn't crash.
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest, Redirect) {
  // TODO(crbug.com/450598950): Test is flaky only on the dry-run mode. With the
  // dry-run mode, ServiceWorker doesn't handle actual network requests, so
  // perhaps this is the issue in the navigation code?
  if (IsDryRunMode()) {
    return;
  }

  SetUpMockContentBrowserClient();

  // 1. Initial navigation to a URL that redirects.
  // This verifies standard redirect handling when no synthetic response is
  // cached.
  GURL initial_url = https_server()->GetURL(
      kHostname, base::StrCat({kTargetPath, "foo&redirect"}));
  GURL redirected_url =
      https_server()->GetURL(kHostname, base::StrCat({kTargetPath, "bar"}));
  EXPECT_TRUE(NavigateToURL(shell(), initial_url, redirected_url));

  // 2. Prime the cache.
  GURL prime_url =
      https_server()->GetURL(kHostname, base::StrCat({kTargetPath, "foo"}));
  EXPECT_TRUE(NavigateToURL(shell(), prime_url));
  EXPECT_EQ("[SyntheticResponse] Response from the network", GetInnerText());
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.SyntheticResponse.IsHeaderStored", true, 1);

  // 3. Navigate to the redirecting URL again.
  // This triggers the synthetic response (due to cache match), detects the
  // redirect, falls back (reloads), and finally follows the redirect.
  //
  // We expect 2 navigations:
  // 1. The fallback reload (triggered by consistency check).
  // 2. The redirect to 'bar' (triggered by the network response of the reload).
  NavigateToURLBlockUntilNavigationsComplete(
      web_contents(), initial_url,
      /*number_of_navigations=*/2,
      /*ignore_uncommitted_navigations=*/false);
  EXPECT_EQ(redirected_url, web_contents()->GetLastCommittedURL());
  EXPECT_EQ(std::string("[SyntheticResponse] Response from the network"),
            GetInnerText());

  // Metrics checks:
  // After all navigations, we expect the following counts.
  // NotEligible:
  //   1. The initial redirect navigation to "foo&redirect".
  //   2. The priming navigation to "foo".
  //   Note: The reload navigation records kNotEligibleByReload (bucket 1), not
  //   kNotEligibleByNoHeaderStored (bucket 2).
  // Eligible:
  //   1. The second navigation to "foo&redirect" which triggers fallback.
  //   2. The navigation to "bar" which follows the redirect after fallback.
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.SyntheticResponse.Eligibility",
      static_cast<int>(ServiceWorkerMetrics::SyntheticResponseEligibility::
                           kNotEligibleByNoHeaderStored),
      2);
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.SyntheticResponse.Eligibility",
      static_cast<int>(
          ServiceWorkerMetrics::SyntheticResponseEligibility::kEligible),
      2);

  // A reload happened.
  switch (GetProcessingMode()) {
    case blink::features::ServiceWorkerSyntheticResponseProcessingMode::
        kNetworkService:
      histogram_tester().ExpectBucketCount(
          "ServiceWorker.SyntheticResponse.ReloadReason",
          1 /* SyntheticResponseReloadReason::kHeaderInconsistent */, 1);
      break;
    case blink::features::ServiceWorkerSyntheticResponseProcessingMode::
        kDefault:
    case blink::features::ServiceWorkerSyntheticResponseProcessingMode::
        kBackgroundThread:
      histogram_tester().ExpectBucketCount(
          "ServiceWorker.SyntheticResponse.ReloadReason",
          2 /* SyntheticResponseReloadReason::kRedirect */, 1);
      break;
  }
}

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       IncognitoDryRun) {
  if (!IsDryRunMode()) {
    return;
  }

  SetUpMockContentBrowserClient();
  Shell* incognito_shell = CreateOffTheRecordBrowser();
  // For the fist navigation, it sends a network request. In the dry-run mode,
  // the synthetic response in the incognito mode.
  GURL url =
      https_server()->GetURL(kHostname, base::StrCat({kTargetPath, "foo"}));
  EXPECT_TRUE(NavigateToURL(incognito_shell, url));
  EXPECT_EQ("[SyntheticResponse] Response from the network",
            EvalJs(incognito_shell->web_contents()->GetPrimaryMainFrame(),
                   "document.body.innerText;"));

  // The second navigation. The browser should have stored the response header
  // from the previous navigation, and receive the response header locally.
  GURL second_url = https_server()->GetURL(
      kHostname, base::StrCat({kTargetPath, "bar&inline_script_without_csp"}));
  EXPECT_TRUE(NavigateToURL(incognito_shell, second_url));
  histogram_tester().ExpectBucketCount(
      "ServiceWorker.SyntheticResponse.Eligibility",
      static_cast<int>(
          ServiceWorkerMetrics::SyntheticResponseEligibility::kEligible),
      1);
  // With the dry-run mode in Incognito mode, inline scripts are not blocked.
  EXPECT_EQ(true, EvalJs(incognito_shell->web_contents()->GetPrimaryMainFrame(),
                         "window.is_inline_script_executed"));
}

class InterceptorURLLoader : public network::mojom::URLLoader {
 public:
  InterceptorURLLoader(
      mojo::PendingReceiver<network::mojom::URLLoader> receiver,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client)
      : receiver_(this, std::move(receiver)), client_(std::move(client)) {
    auto response = network::mojom::URLResponseHead::New();
    response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
        "HTTP/1.1 200 OK\r\n"
        "Service-Worker-Synthetic-Response: ?1\r\n"
        "Content-Security-Policy: script-src 'unsafe-inline'\r\n"
        "Content-Type: text/html\r\n\r\n");

    mojo::ScopedDataPipeProducerHandle producer;
    mojo::ScopedDataPipeConsumerHandle consumer;
    MojoCreateDataPipeOptions options;
    options.struct_size = sizeof(MojoCreateDataPipeOptions);
    options.flags = MOJO_CREATE_DATA_PIPE_FLAG_NONE;
    options.element_num_bytes = 1;
    options.capacity_num_bytes = 1024;
    mojo::CreateDataPipe(&options, producer, consumer);

    std::string body = "intercepted";
    size_t size = body.size();
    producer->WriteData(base::as_byte_span(body),
                        MOJO_WRITE_DATA_FLAG_ALL_OR_NONE, size);

    client_->OnReceiveResponse(std::move(response), std::move(consumer),
                               std::nullopt);
    network::URLLoaderCompletionStatus status(net::OK);
    status.decoded_body_length = base::ByteSize(body.size());
    client_->OnComplete(status);
  }

  void FollowRedirect(
      network::HttpRequestHeadersUpdateParams headers_update_params,
      const std::optional<GURL>&) override {}
  void SetPriority(net::RequestPriority, int32_t) override {}

 private:
  mojo::Receiver<network::mojom::URLLoader> receiver_;
  mojo::Remote<network::mojom::URLLoaderClient> client_;
};

class MockContentBrowserClientWithInterceptor
    : public MockContentBrowserClient {
 public:
  MockContentBrowserClientWithInterceptor() = default;
  ~MockContentBrowserClientWithInterceptor() override = default;

  void set_intercept(bool intercept) { intercept_ = intercept; }

  URLLoaderRequestHandler
  CreateURLLoaderHandlerForServiceWorkerInitiatedNavigationRequest(
      FrameTreeNodeId frame_tree_node_id,
      const network::ResourceRequest& resource_request,
      int64_t navigation_id,
      scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner)
      override {
    if (intercept_) {
      return base::BindOnce(
          &MockContentBrowserClientWithInterceptor::HandleRequest,
          base::Unretained(this));
    }
    return {};
  }

  void HandleRequest(
      const network::ResourceRequest& resource_request,
      mojo::PendingReceiver<network::mojom::URLLoader> receiver,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client) {
    loaders_.push_back(std::make_unique<InterceptorURLLoader>(
        std::move(receiver), std::move(client)));
  }

 private:
  bool intercept_ = false;
  std::vector<std::unique_ptr<InterceptorURLLoader>> loaders_;
};

IN_PROC_BROWSER_TEST_P(ServiceWorkerSyntheticResponseBrowserTest,
                       InterceptedByEmbedder) {
  if (IsDryRunMode()) {
    return;
  }
  SetUpMockContentBrowserClient();
  auto browser_client =
      std::make_unique<MockContentBrowserClientWithInterceptor>();
  browser_client->set_synthetic_response_enabled(true);
  GURL url =
      https_server()->GetURL(kHostname, base::StrCat({kTargetPath, "foo"}));

  // 1. Prime the Synthetic Response header cache
  EXPECT_TRUE(NavigateToURL(shell(), url));
  // 2. Enable interception
  browser_client->set_intercept(true);
  // 3. Second navigation triggers the interception.
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(NavigateToURL(shell(), url));
  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.SyntheticResponse.Eligibility",
      static_cast<int>(ServiceWorkerMetrics::SyntheticResponseEligibility::
                           kNotEligibleByIntercepted), 1);
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_FUCHSIA)
// `PRE_` browser tests are not supported on Android or Fuchsia
// (crbug.com/40200835).
//
// End-to-end test that a synthetic response header persisted in one browser
// session (`PRE_` test) produces a synthetic response on the first navigation
// of the next session (main test), without a header-mismatch fallback reload.
// It runs in the `network_service` processing mode, in which the persisted
// header is compared against a real HTTPS response in the network service; the
// browser-side comparison of the other modes is covered by
// `ServiceWorkerSyntheticResponseManagerTest`.
class ServiceWorkerSyntheticResponsePersistenceBrowserTest
    : public ServiceWorkerBrowserTest {
 public:
  static constexpr std::string_view kAllowedScope =
      "https://synthetic-response.test/service_worker/"
      "synthetic_response?query=";
  static constexpr std::string_view kInitialUrl =
      "https://synthetic-response.test/service_worker/"
      "synthetic_response?query=foo";
  static constexpr std::string_view kPostRestartUrl =
      "https://synthetic-response.test/service_worker/"
      "synthetic_response?query=foo&after_restart";

  ServiceWorkerSyntheticResponsePersistenceBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{blink::features::kServiceWorkerSyntheticResponse,
          {{blink::features::kServiceWorkerSyntheticResponseAllowedUrl.name,
            std::string(kAllowedScope)},
           {blink::features::kServiceWorkerSyntheticResponseOffMainThread.name,
            "network_service"},
           {blink::features::
                kServiceWorkerSyntheticResponsePersistHeadersAcrossSessions
                    .name,
            "true"}}},
         {network::features::kURLLoaderUseProvidedResponseBodyStream, {}},
         // `kNetworkService` mode compares cached headers (whose `Set-Cookie`
         // was stripped on the browser-bound Mojo IPC) against raw pre-IPC
         // `HttpResponseHeaders`. Include `set-cookie` in `ignored_headers` to
         // match field trial configurations.
         {network::features::kServiceWorkerSyntheticResponseHeaderCheck,
          {{network::features::kServiceWorkerSyntheticResponseIgnoredHeaders
                .name,
            "date,alt-svc,p3p,strict-transport-security,set-cookie"}}}},
        {});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ServiceWorkerBrowserTest::SetUpCommandLine(command_line);
    mock_cert_verifier_.SetUpCommandLine(command_line);
    https_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    ASSERT_TRUE(https_server_->InitializeAndListen());
    // Map the canonical port-free origin `synthetic-response.test` to this
    // process's ephemeral `EmbeddedTestServer` port so `PRE_` and main runs
    // share identical scope URLs without port collisions.
    command_line->AppendSwitchASCII(
        network::switches::kHostResolverRules,
        base::StrCat(
            {"MAP synthetic-response.test ",
             net::HostPortPair::FromURL(https_server_->base_url()).ToString(),
             ",EXCLUDE localhost"}));
  }

  void SetUpInProcessBrowserTestFixture() override {
    ServiceWorkerBrowserTest::SetUpInProcessBrowserTestFixture();
    mock_cert_verifier_.SetUpInProcessBrowserTestFixture();
  }

  void TearDownInProcessBrowserTestFixture() override {
    ServiceWorkerBrowserTest::TearDownInProcessBrowserTestFixture();
    mock_cert_verifier_.TearDownInProcessBrowserTestFixture();
    ASSERT_TRUE(https_server_->ShutdownAndWaitUntilComplete());
  }

  void SetUpOnMainThread() override {
    mock_cert_verifier_.mock_cert_verifier()->set_default_result(net::OK);
    https_server_->RegisterRequestHandler(base::BindRepeating(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (!request.GetURL().GetPath().contains(
                  "/service_worker/synthetic_response")) {
            return nullptr;
          }
          const bool after_restart =
              request.GetURL().GetQuery().contains("after_restart");
          // Rotate `Date` and `Set-Cookie` across restarts while keeping
          // end-to-end `Cache-Control` and `Content-Security-Policy` headers
          // consistent across `NetworkService` and `HttpResponseInfo` pickles.
          std::string headers = base::StrCat({
              "HTTP/1.1 200 OK\r\n"
              "Connection: close\r\n"
              "Content-Type: text/html\r\n"
              "Cache-Control: private, max-age=0\r\n"
              "Service-Worker-Synthetic-Response: ?1\r\n"
              "Content-Security-Policy: script-src 'unsafe-inline'\r\n",
              after_restart ? "Date: Sat, 28 Jun 2025 10:50:00 JST\r\n"
                              "Set-Cookie: sid=session2; Secure; HttpOnly\r\n"
                            : "Date: Fri, 27 Jun 2025 10:50:00 JST\r\n"
                              "Set-Cookie: sid=session1; Secure; HttpOnly\r\n",
          });
          return std::make_unique<net::test_server::RawHttpResponse>(
              headers, after_restart
                           ? "[SyntheticResponse] persisted across restart"
                           : "[SyntheticResponse] initial capture");
        }));
    https_server_->StartAcceptingConnections();
    ServiceWorkerBrowserTest::SetUpOnMainThread();
    mock_content_browser_client_ = std::make_unique<MockContentBrowserClient>();
    mock_content_browser_client_->set_synthetic_response_enabled(true);
  }

  void TearDownOnMainThread() override {
    mock_content_browser_client_.reset();
    ServiceWorkerBrowserTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  ContentMockCertVerifier mock_cert_verifier_;
  std::unique_ptr<net::EmbeddedTestServer> https_server_;
  std::unique_ptr<MockContentBrowserClient> mock_content_browser_client_;
};

IN_PROC_BROWSER_TEST_F(ServiceWorkerSyntheticResponsePersistenceBrowserTest,
                       PRE_PersistHeadersAcrossSessions) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(NavigateToURL(shell(), GURL(kInitialUrl)));
  EXPECT_EQ("[SyntheticResponse] initial capture",
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "document.body.innerText;"));
  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.SyntheticResponse.Eligibility",
      static_cast<int>(ServiceWorkerMetrics::SyntheticResponseEligibility::
                           kNotEligibleByNoHeaderStored),
      1);
  // Ensure the asynchronous LevelDB write commits before browser shutdown.
  wrapper()->context()->registry().GetRemoteStorageControl().FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerSyntheticResponsePersistenceBrowserTest,
                       PersistHeadersAcrossSessions) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(NavigateToURL(shell(), GURL(kPostRestartUrl)));
  FetchHistogramsFromChildProcesses();

  // Synthetic response fires on the first cold navigation after restart with
  // consistent headers and zero `<meta refresh>` fallback reloads.
  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.SyntheticResponse.Eligibility",
      static_cast<int>(
          ServiceWorkerMetrics::SyntheticResponseEligibility::kEligible),
      1);
  histogram_tester.ExpectUniqueSample(
      "Network.SyntheticResponse.IsHeaderConsistent", true, 1);
  histogram_tester.ExpectTotalCount(
      "ServiceWorker.SyntheticResponse.ReloadReason", 0);
  histogram_tester.ExpectTotalCount(
      "ServiceWorker.SyntheticResponse.WriteFallbackBodyResult", 0);
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));
  EXPECT_EQ("[SyntheticResponse] persisted across restart",
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "document.body.innerText;"));
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_FUCHSIA)

IN_PROC_BROWSER_TEST_F(ServiceWorkerBrowserTest,
                       StoppedServiceWorkerWakesUpOnSubresource) {
  StartServerAndNavigateToSetup();
  GURL initiator_url =
      embedded_test_server()->GetURL("/service_worker/empty.html");
  GURL target_url =
      embedded_test_server()->GetURL("/service_worker/empty2.html");

  EXPECT_TRUE(NavigateToURL(shell(), initiator_url));

  WorkerRunningStatusObserver observer(public_context());
  const std::string_view script = R"(
    (async () => {
      await navigator.serviceWorker.register(
            '/service_worker/fetch_event_pass_through.js',
            {scope: '/'});
      await navigator.serviceWorker.ready;
      return 'DONE';
    })();
  )";
  EXPECT_EQ("DONE", EvalJs(shell(), script));
  observer.WaitUntilRunning();
  scoped_refptr<ServiceWorkerVersion> version =
      wrapper()->GetLiveVersion(observer.version_id());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kRunning, version->running_status());

  test::TestPrefetchWatcher test_prefetch_watcher;
  auto* browser_context = shell()->web_contents()->GetBrowserContext();
  std::unique_ptr<PrefetchHandle> prefetch_handle =
      browser_context->StartBrowserPrefetchRequest(
          target_url, "TestMetrics", /*javascript_enabled=*/true, std::nullopt,
          std::nullopt,
          content::PreloadPipelineInfo::Create(
              content::PreloadingType::kPrefetch),
          net::HttpRequestHeaders(), nullptr, base::Days(1), false, false,
          false);

  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(std::nullopt,
                                                           target_url);

  StopServiceWorker(version.get());
  EXPECT_EQ(blink::EmbeddedWorkerStatus::kStopped, version->running_status());

  EXPECT_TRUE(NavigateToURL(shell(), target_url));

  EXPECT_TRUE(test_prefetch_watcher.PrefetchUsedInLastNavigation());

  // Create a subresource request. If the Service Worker is stalled, this will
  // times out.
  const std::string_view validation_script =
      R"(
            new Promise(resolve => {
              setTimeout(() => resolve('timeout'), 3000);
              let s = document.createElement('script');
              s.src = '/service_worker/empty.js';
              s.onload = () => resolve('success');
              s.onerror = () => resolve('error');
              document.head.appendChild(s);
            })
    )";
  EXPECT_EQ("success", EvalJs(shell(), validation_script));
}

class ServiceWorkerUpdateCheckIsolationBrowserTest
    : public ServiceWorkerBrowserTest {
 public:
  ServiceWorkerUpdateCheckIsolationBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {kServiceWorkerUpdateCheckClientSecurityState,
         network::features::kDocumentIsolationPolicy,
         features::kDocumentIsolationPolicyWithoutSiteIsolation,
         network::features::kConnectionAllowlists},
        {});
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    https_server_->SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_->RegisterRequestHandler(base::BindRepeating(
        &ServiceWorkerUpdateCheckIsolationBrowserTest::HandleRequest,
        base::Unretained(this)));
    https_server_->ServeFilesFromSourceDirectory(GetTestDataFilePath());
    ASSERT_TRUE(https_server_->Start());
    ServiceWorkerBrowserTest::SetUpOnMainThread();
  }

  void TearDownOnMainThread() override {
    if (https_server_ && https_server_->Started()) {
      EXPECT_TRUE(https_server_->ShutdownAndWaitUntilComplete());
    }
    ServiceWorkerBrowserTest::TearDownOnMainThread();
  }

  net::EmbeddedTestServer* https_server() { return https_server_.get(); }

  void SetWorkerConfig(std::string coep_header,
                       std::string dip_header,
                       std::string allowlist_header,
                       std::string body) {
    base::AutoLock auto_lock(lock_);
    sw_coep_header_ = std::move(coep_header);
    sw_dip_header_ = std::move(dip_header);
    sw_allowlist_header_ = std::move(allowlist_header);
    sw_body_ = std::move(body);
  }

  void SetWorkerHeaders(std::string coep_header,
                        std::string dip_header,
                        std::string allowlist_header = "") {
    base::AutoLock auto_lock(lock_);
    sw_coep_header_ = std::move(coep_header);
    sw_dip_header_ = std::move(dip_header);
    sw_allowlist_header_ = std::move(allowlist_header);
  }

  void SetStaticCrossImportCorp(std::string corp_header) {
    base::AutoLock auto_lock(lock_);
    static_cross_corp_header_ = std::move(corp_header);
  }

  void SetChangingCrossImportState(std::string corp_header, int version) {
    base::AutoLock auto_lock(lock_);
    changing_cross_corp_header_ = std::move(corp_header);
    changing_cross_version_ = version;
  }

  void SetSameOriginImportState(std::string value,
                                std::string allowlist_header = "") {
    base::AutoLock auto_lock(lock_);
    same_origin_value_ = std::move(value);
    same_origin_allowlist_header_ = std::move(allowlist_header);
  }

  std::vector<std::string> TakeObservedCrossOriginCookies() {
    base::AutoLock auto_lock(lock_);
    return std::exchange(observed_cross_origin_cookies_, {});
  }

 private:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    const std::string path = request.GetURL().GetPath();
    base::AutoLock auto_lock(lock_);

    if (path == "/sw_test/sw.js") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      response->AddCustomHeader("Cache-Control", "no-store");
      if (!sw_coep_header_.empty()) {
        response->AddCustomHeader("Cross-Origin-Embedder-Policy",
                                  sw_coep_header_);
      }
      if (!sw_dip_header_.empty()) {
        response->AddCustomHeader("Document-Isolation-Policy", sw_dip_header_);
      }
      if (!sw_allowlist_header_.empty()) {
        response->AddCustomHeader("Connection-Allowlist", sw_allowlist_header_);
      }
      response->set_content(sw_body_);
      return response;
    }

    if (path == "/sw_test/a_static_import.js") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      response->AddCustomHeader("Cache-Control", "no-store");
      if (!static_cross_corp_header_.empty()) {
        response->AddCustomHeader("Cross-Origin-Resource-Policy",
                                  static_cross_corp_header_);
      }
      response->set_content("self.staticMarker = 's1';\n");
      return response;
    }

    if (path == "/sw_test/same_import.js") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      response->AddCustomHeader("Cache-Control", "no-store");
      if (!same_origin_allowlist_header_.empty()) {
        response->AddCustomHeader("Connection-Allowlist",
                                  same_origin_allowlist_header_);
      }
      auto cookie_it = request.headers.find("Cookie");
      const bool has_same_cookie =
          cookie_it != request.headers.end() &&
          cookie_it->second.find("same_cookie=1") != std::string::npos;
      response->set_content(base::StringPrintf(
          "self.sameValue = '%s'; self.sameCookie = %s;\n",
          same_origin_value_.c_str(), has_same_cookie ? "true" : "false"));
      return response;
    }

    if (path == "/sw_test/z_changing_import.js") {
      auto cookie_it = request.headers.find("Cookie");
      const std::string cookie =
          cookie_it != request.headers.end() ? cookie_it->second : "";
      observed_cross_origin_cookies_.push_back(cookie);
      const bool has_cross_cookie =
          cookie.find("cross_cookie=1") != std::string::npos;

      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/javascript");
      response->AddCustomHeader("Cache-Control", "no-store");
      if (!changing_cross_corp_header_.empty()) {
        response->AddCustomHeader("Cross-Origin-Resource-Policy",
                                  changing_cross_corp_header_);
      }
      response->set_content(base::StringPrintf(
          "self.changingState = '%s:v%d';\n",
          has_cross_cookie ? "with-cookie" : "without-cookie",
          changing_cross_version_));
      return response;
    }

    return nullptr;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<net::EmbeddedTestServer> https_server_;

  base::Lock lock_;
  std::string sw_coep_header_ GUARDED_BY(lock_);
  std::string sw_dip_header_ GUARDED_BY(lock_);
  std::string sw_allowlist_header_ GUARDED_BY(lock_);
  std::string sw_body_ GUARDED_BY(lock_);
  std::string static_cross_corp_header_ GUARDED_BY(lock_);
  std::string changing_cross_corp_header_ GUARDED_BY(lock_);
  int changing_cross_version_ GUARDED_BY(lock_) = 1;
  std::string same_origin_value_ GUARDED_BY(lock_) = "v1";
  std::string same_origin_allowlist_header_ GUARDED_BY(lock_);
  std::vector<std::string> observed_cross_origin_cookies_ GUARDED_BY(lock_);
};

IN_PROC_BROWSER_TEST_F(ServiceWorkerUpdateCheckIsolationBrowserTest,
                       UpdateEnforcesCoepRequireCorpOnImportedScripts) {
  const GURL static_cross_url =
      https_server()->GetURL("b.test", "/sw_test/a_static_import.js");
  const GURL changing_cross_url =
      https_server()->GetURL("b.test", "/sw_test/z_changing_import.js");

  const std::string sw_body = base::StringPrintf(
      R"(
        importScripts('%s', '%s');
        self.addEventListener('install', e => e.waitUntil(self.skipWaiting()));
        self.addEventListener('message', e => {
          let sabAvailable = false;
          try {
            sabAvailable = new SharedArrayBuffer(16).byteLength === 16;
          } catch (err) {}
          e.ports[0].postMessage({
            crossOriginIsolated: self.crossOriginIsolated,
            sabAvailable: sabAvailable,
            staticMarker: self.staticMarker,
            changingState: self.changingState,
          });
        });
      )",
      static_cross_url.spec().c_str(), changing_cross_url.spec().c_str());

  SetWorkerConfig(/*coep_header=*/"", /*dip_header=*/"",
                  /*allowlist_header=*/"", sw_body);
  SetStaticCrossImportCorp("");
  SetChangingCrossImportState(/*corp_header=*/"", /*version=*/1);

  ASSERT_TRUE(NavigateToURL(
      shell(), https_server()->GetURL("a.test", "/service_worker/empty.html")));
  ASSERT_EQ(false, EvalJs(shell(), "window.crossOriginIsolated"));

  constexpr std::string_view kSetupAndRegister = R"(
    (async () => {
      window.waitForActive = sw => new Promise((resolve, reject) => {
        const check = () => {
          if (sw.state === 'activated') resolve();
          if (sw.state === 'redundant') reject(new Error('redundant'));
        };
        sw.addEventListener('statechange', check);
        check();
      });
      window.askWorker = sw => new Promise(resolve => {
        const mc = new MessageChannel();
        mc.port1.onmessage = e => resolve(e.data);
        sw.postMessage('ping', [mc.port2]);
      });
      window.reg = await navigator.serviceWorker.register('/sw_test/sw.js', {
        scope: '/sw_test/scope_rc/',
        updateViaCache: 'none',
      });
      const sw =
          window.reg.installing || window.reg.waiting || window.reg.active;
      await window.waitForActive(sw);
      window.initialSw = sw;
      return await window.askWorker(window.reg.active);
    })()
  )";

  EvalJsResult init_res = EvalJs(shell(), kSetupAndRegister);
  ASSERT_TRUE(init_res.is_ok()) << init_res.ExtractError();
  const base::DictValue& init_dict = init_res.ExtractDict();
  EXPECT_EQ(false, init_dict.FindBool("crossOriginIsolated"));
  EXPECT_EQ(false, init_dict.FindBool("sabAvailable"));
  EXPECT_THAT(init_dict.FindStr("staticMarker"),
              testing::Optional(testing::Eq("s1")));
  EXPECT_THAT(init_dict.FindStr("changingState"),
              testing::Optional(testing::Eq("without-cookie:v1")));

  constexpr std::string_view kRunUpdate = R"(
    (async () => {
      try {
        await window.reg.update();
      } catch (e) {
        return {error: e.name};
      }
      const candidate = window.reg.installing || window.reg.waiting;
      if (candidate) {
        await window.waitForActive(candidate);
      }
      return await window.askWorker(window.reg.active);
    })()
  )";

  // Add COEP: require-corp to the byte-identical main script while changing
  // `z_changing_import.js` without CORP. Both cross-origin imports fail CORP
  // during the update check, so no isolated worker version is installed.
  SetWorkerHeaders(/*coep_header=*/"require-corp", /*dip_header=*/"");
  SetChangingCrossImportState(/*corp_header=*/"", /*version=*/2);

  EvalJsResult blocked_res = EvalJs(shell(), kRunUpdate);
  ASSERT_TRUE(blocked_res.is_ok()) << blocked_res.ExtractError();
  const base::DictValue& blocked_dict = blocked_res.ExtractDict();
  EXPECT_EQ(false, blocked_dict.FindBool("crossOriginIsolated"));
  EXPECT_THAT(blocked_dict.FindStr("changingState"),
              testing::Optional(testing::Eq("without-cookie:v1")));

  // `z_changing_import.js` opts in via `CORP: cross-origin` and updates to
  // v3, while the earlier unchanged `a_static_import.js` still lacks CORP.
  // Installation must reject (`TypeError`) rather than copying the CORP-less
  // `a_static_import.js` from storage into a cross-origin-isolated worker.
  SetChangingCrossImportState(/*corp_header=*/"cross-origin", /*version=*/3);
  EvalJsResult partial_res = EvalJs(shell(), kRunUpdate);
  ASSERT_TRUE(partial_res.is_ok()) << partial_res.ExtractError();
  const base::DictValue& partial_dict = partial_res.ExtractDict();
  EXPECT_THAT(partial_dict.FindStr("error"),
              testing::Optional(testing::Eq("TypeError")));

  // Positive path: once both cross-origin imports serve
  // `Cross-Origin-Resource-Policy: cross-origin`, the update succeeds and runs
  // in a cross-origin-isolated worker process with SharedArrayBuffer enabled.
  SetStaticCrossImportCorp("cross-origin");
  SetChangingCrossImportState(/*corp_header=*/"cross-origin", /*version=*/4);
  WorkerRunningStatusObserver observer(public_context());
  EvalJsResult allowed_res = EvalJs(shell(), kRunUpdate);
  ASSERT_TRUE(allowed_res.is_ok()) << allowed_res.ExtractError();
  const base::DictValue& allowed_dict = allowed_res.ExtractDict();
  EXPECT_EQ(true, allowed_dict.FindBool("crossOriginIsolated"));
  EXPECT_EQ(true, allowed_dict.FindBool("sabAvailable"));
  EXPECT_THAT(allowed_dict.FindStr("staticMarker"),
              testing::Optional(testing::Eq("s1")));
  EXPECT_THAT(allowed_dict.FindStr("changingState"),
              testing::Optional(testing::Eq("without-cookie:v4")));

  observer.WaitUntilRunning();
  scoped_refptr<ServiceWorkerVersion> updated_version =
      wrapper()->GetLiveVersion(observer.version_id());
  ASSERT_TRUE(updated_version);
  ProcessLock process_lock =
      ChildProcessSecurityPolicyImpl::GetInstance()->GetProcessLock(
          updated_version->embedded_worker()->process_id());
  EXPECT_TRUE(process_lock.GetWebExposedIsolationInfo().is_isolated());

  // Reverse transition: removing `COEP: require-corp` on the byte-identical
  // main script allows updating to CORP-less cross-origin imports and runs in a
  // non-isolated context rather than applying stale incumbent COEP.
  SetWorkerHeaders(/*coep_header=*/"", /*dip_header=*/"");
  SetStaticCrossImportCorp("");
  SetChangingCrossImportState(/*corp_header=*/"", /*version=*/5);
  EvalJsResult relaxed_res = EvalJs(shell(), kRunUpdate);
  ASSERT_TRUE(relaxed_res.is_ok()) << relaxed_res.ExtractError();
  const base::DictValue& relaxed_dict = relaxed_res.ExtractDict();
  EXPECT_EQ(false, relaxed_dict.FindBool("crossOriginIsolated"));
  EXPECT_EQ(false, relaxed_dict.FindBool("sabAvailable"));
  EXPECT_THAT(relaxed_dict.FindStr("changingState"),
              testing::Optional(testing::Eq("without-cookie:v5")));
}

IN_PROC_BROWSER_TEST_F(ServiceWorkerUpdateCheckIsolationBrowserTest,
                       UpdateEnforcesCoepCredentiallessOnImportedScripts) {
  BrowserContext* browser_context =
      shell()->web_contents()->GetBrowserContext();
  ASSERT_TRUE(SetCookie(browser_context, https_server()->GetURL("a.test", "/"),
                        "same_cookie=1; SameSite=Lax; Secure"));
  ASSERT_TRUE(SetCookie(browser_context, https_server()->GetURL("b.test", "/"),
                        "cross_cookie=1; SameSite=None; Secure"));

  const GURL same_import_url =
      https_server()->GetURL("a.test", "/sw_test/same_import.js");
  const GURL cross_import_url =
      https_server()->GetURL("b.test", "/sw_test/z_changing_import.js");

  const std::string sw_body = base::StringPrintf(
      R"(
        importScripts('%s', '%s');
        self.addEventListener('install', e => e.waitUntil(self.skipWaiting()));
        self.addEventListener('message', e => {
          let sabAvailable = false;
          try {
            sabAvailable = new SharedArrayBuffer(16).byteLength === 16;
          } catch (err) {}
          e.ports[0].postMessage({
            crossOriginIsolated: self.crossOriginIsolated,
            sabAvailable: sabAvailable,
            sameCookie: self.sameCookie,
            changingState: self.changingState,
          });
        });
      )",
      same_import_url.spec().c_str(), cross_import_url.spec().c_str());

  SetWorkerConfig(/*coep_header=*/"credentialless", /*dip_header=*/"",
                  /*allowlist_header=*/"", sw_body);
  SetChangingCrossImportState(/*corp_header=*/"", /*version=*/1);
  SetSameOriginImportState("v1");

  ASSERT_TRUE(NavigateToURL(
      shell(), https_server()->GetURL("a.test", "/service_worker/empty.html")));
  ASSERT_EQ(false, EvalJs(shell(), "window.crossOriginIsolated"));

  constexpr std::string_view kRegisterCredentialless = R"(
    (async () => {
      window.waitForActive = sw => new Promise((resolve, reject) => {
        const check = () => {
          if (sw.state === 'activated') resolve();
          if (sw.state === 'redundant') reject(new Error('redundant'));
        };
        sw.addEventListener('statechange', check);
        check();
      });
      window.askWorker = sw => new Promise(resolve => {
        const mc = new MessageChannel();
        mc.port1.onmessage = e => resolve(e.data);
        sw.postMessage('ping', [mc.port2]);
      });
      window.reg = await navigator.serviceWorker.register('/sw_test/sw.js', {
        scope: '/sw_test/scope_cl/',
        updateViaCache: 'imports',
      });
      const sw =
          window.reg.installing || window.reg.waiting || window.reg.active;
      await window.waitForActive(sw);
      window.initialSw = sw;
      return await window.askWorker(window.reg.active);
    })()
  )";

  EvalJsResult init_res = EvalJs(shell(), kRegisterCredentialless);
  ASSERT_TRUE(init_res.is_ok()) << init_res.ExtractError();
  const base::DictValue& init_dict = init_res.ExtractDict();
  EXPECT_EQ(true, init_dict.FindBool("crossOriginIsolated"));
  EXPECT_EQ(true, init_dict.FindBool("sabAvailable"));
  EXPECT_EQ(true, init_dict.FindBool("sameCookie"));
  EXPECT_THAT(init_dict.FindStr("changingState"),
              testing::Optional(testing::Eq("without-cookie:v1")));
  EXPECT_THAT(TakeObservedCrossOriginCookies(), testing::ElementsAre(""));

  // Re-register from the non-isolated (`COEP: none`) page with a changed
  // `updateViaCache` option. The byte-for-byte update check must strip
  // cross-origin cookies under the worker's `COEP: credentialless` rather than
  // inheriting the page's `COEP: none`, finding no byte difference.
  constexpr std::string_view kReRegisterChangedUpdateViaCache = R"(
    (async () => {
      window.reg = await navigator.serviceWorker.register('/sw_test/sw.js', {
        scope: '/sw_test/scope_cl/',
        updateViaCache: 'none',
      });
      const candidate =
          [window.reg.installing, window.reg.waiting, window.reg.active]
              .find(w => w && w !== window.initialSw);
      if (candidate) {
        await window.waitForActive(candidate);
        return {installedNewVersion: true};
      }
      return await window.askWorker(window.reg.active);
    })()
  )";

  EvalJsResult rereg_res = EvalJs(shell(), kReRegisterChangedUpdateViaCache);
  ASSERT_TRUE(rereg_res.is_ok()) << rereg_res.ExtractError();
  const base::DictValue& rereg_dict = rereg_res.ExtractDict();
  EXPECT_EQ(std::nullopt, rereg_dict.FindBool("installedNewVersion"));
  EXPECT_EQ(true, rereg_dict.FindBool("crossOriginIsolated"));
  EXPECT_EQ(true, rereg_dict.FindBool("sameCookie"));
  EXPECT_THAT(rereg_dict.FindStr("changingState"),
              testing::Optional(testing::Eq("without-cookie:v1")));
  EXPECT_THAT(TakeObservedCrossOriginCookies(), testing::ElementsAre(""));

  // Positive path: when the cross-origin imported script genuinely updates,
  // `update()` installs the new version while omitting cross-origin cookies and
  // preserving same-origin cookies.
  SetChangingCrossImportState(/*corp_header=*/"", /*version=*/2);
  constexpr std::string_view kUpdateCredentialless = R"(
    (async () => {
      await window.reg.update();
      const candidate = window.reg.installing || window.reg.waiting;
      if (candidate) {
        await window.waitForActive(candidate);
      }
      return await window.askWorker(window.reg.active);
    })()
  )";

  EvalJsResult update_res = EvalJs(shell(), kUpdateCredentialless);
  ASSERT_TRUE(update_res.is_ok()) << update_res.ExtractError();
  const base::DictValue& update_dict = update_res.ExtractDict();
  EXPECT_EQ(true, update_dict.FindBool("crossOriginIsolated"));
  EXPECT_EQ(true, update_dict.FindBool("sabAvailable"));
  EXPECT_EQ(true, update_dict.FindBool("sameCookie"));
  EXPECT_THAT(update_dict.FindStr("changingState"),
              testing::Optional(testing::Eq("without-cookie:v2")));
  EXPECT_THAT(TakeObservedCrossOriginCookies(), testing::ElementsAre(""));
}

IN_PROC_BROWSER_TEST_F(
    ServiceWorkerUpdateCheckIsolationBrowserTest,
    UpdateEnforcesDipAndConnectionAllowlistWithHeaderClient) {
  HeaderClientServiceWorkerBrowserClient browser_client;

  const GURL same_import_url =
      https_server()->GetURL("a.test", "/sw_test/same_import.js");
  const GURL cross_import_url =
      https_server()->GetURL("b.test", "/sw_test/z_changing_import.js");

  const std::string sw_body = base::StringPrintf(
      R"(
        importScripts('%s', '%s');
        self.addEventListener('install', e => e.waitUntil(self.skipWaiting()));
        self.addEventListener('message', e => {
          e.ports[0].postMessage({
            changingState: self.changingState,
          });
        });
      )",
      same_import_url.spec().c_str(), cross_import_url.spec().c_str());

  SetWorkerConfig(/*coep_header=*/"", /*dip_header=*/"",
                  /*allowlist_header=*/"", sw_body);
  SetSameOriginImportState("v1", /*allowlist_header=*/"(*)");
  SetChangingCrossImportState(/*corp_header=*/"", /*version=*/1);

  ASSERT_TRUE(NavigateToURL(
      shell(), https_server()->GetURL("a.test", "/service_worker/empty.html")));

  constexpr std::string_view kRegisterInitial = R"(
    (async () => {
      window.waitForActive = sw => new Promise((resolve, reject) => {
        const check = () => {
          if (sw.state === 'activated') resolve();
          if (sw.state === 'redundant') reject(new Error('redundant'));
        };
        sw.addEventListener('statechange', check);
        check();
      });
      window.askWorker = sw => new Promise(resolve => {
        const mc = new MessageChannel();
        mc.port1.onmessage = e => resolve(e.data);
        sw.postMessage('ping', [mc.port2]);
      });
      window.reg = await navigator.serviceWorker.register('/sw_test/sw.js', {
        scope: '/sw_test/scope_dip/',
        updateViaCache: 'none',
      });
      const sw =
          window.reg.installing || window.reg.waiting || window.reg.active;
      await window.waitForActive(sw);
      return (await window.askWorker(window.reg.active)).changingState;
    })()
  )";
  EXPECT_EQ("without-cookie:v1", EvalJs(shell(), kRegisterInitial));
  EXPECT_GT(browser_client.bound_count(), 0u);

  constexpr std::string_view kAttemptUpdate = R"(
    (async () => {
      await window.reg.update();
      const candidate = window.reg.installing || window.reg.waiting;
      if (candidate) {
        await window.waitForActive(candidate);
      }
      return (await window.askWorker(window.reg.active)).changingState;
    })()
  )";

  // Add `Document-Isolation-Policy: isolate-and-require-corp` to the
  // byte-identical main script while modifying the CORP-less cross-origin
  // import. Even with `header_client` bound, CORP must block the update.
  SetWorkerHeaders(/*coep_header=*/"",
                   /*dip_header=*/"isolate-and-require-corp");
  SetChangingCrossImportState(/*corp_header=*/"", /*version=*/2);
  EXPECT_EQ("without-cookie:v1", EvalJs(shell(), kAttemptUpdate));

  // Adding `Cross-Origin-Resource-Policy: cross-origin` allows the update.
  SetChangingCrossImportState(/*corp_header=*/"cross-origin", /*version=*/3);
  EXPECT_EQ("without-cookie:v3", EvalJs(shell(), kAttemptUpdate));

  // Add `Connection-Allowlist: (response-origin)` to the byte-identical main
  // script. Even though the earlier `a.test/same_import.js` serves
  // `Connection-Allowlist: (*)`, imported script checks must not overwrite the
  // worker's allowlist and must block the `b.test` import update.
  SetWorkerHeaders(/*coep_header=*/"",
                   /*dip_header=*/"isolate-and-require-corp",
                   /*allowlist_header=*/"(response-origin)");
  SetChangingCrossImportState(/*corp_header=*/"cross-origin", /*version=*/4);
  EXPECT_EQ("without-cookie:v3", EvalJs(shell(), kAttemptUpdate));

  // Removing `Connection-Allowlist` allows the `b.test` import update again.
  SetWorkerHeaders(/*coep_header=*/"",
                   /*dip_header=*/"isolate-and-require-corp",
                   /*allowlist_header=*/"");
  SetChangingCrossImportState(/*corp_header=*/"cross-origin", /*version=*/5);
  EXPECT_EQ("without-cookie:v5", EvalJs(shell(), kAttemptUpdate));
}

}  // namespace content
