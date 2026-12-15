// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/prefetch/prefetch_service.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/containers/linear_find.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_waitable_event.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "content/browser/browser_context_impl.h"
#include "content/browser/preloading/prefetch/mock_prefetch_service_delegate.h"
#include "content/browser/preloading/prefetch/no_vary_search_helper.h"
#include "content/browser/preloading/prefetch/pre_prefetch_handle_impl.h"
#include "content/browser/preloading/prefetch/pre_prefetch_service_impl.h"
#include "content/browser/preloading/prefetch/prefetch_container.h"
#include "content/browser/preloading/prefetch/prefetch_document_manager.h"
#include "content/browser/preloading/prefetch/prefetch_features.h"
#include "content/browser/preloading/prefetch/prefetch_handle_impl.h"
#include "content/browser/preloading/prefetch/prefetch_match_resolver.h"
#include "content/browser/preloading/prefetch/prefetch_params.h"
#include "content/browser/preloading/prefetch/prefetch_request.h"
#include "content/browser/preloading/prefetch/prefetch_response_reader.h"
#include "content/browser/preloading/prefetch/prefetch_scheduler.h"
#include "content/browser/preloading/prefetch/prefetch_servable_state.h"
#include "content/browser/preloading/prefetch/prefetch_serving_handle.h"
#include "content/browser/preloading/prefetch/prefetch_streaming_url_loader.h"
#include "content/browser/preloading/prefetch/prefetch_test_util_internal.h"
#include "content/browser/preloading/prefetch/prefetch_type.h"
#include "content/browser/preloading/prefetch/prefetch_url_loader_factory_utils.h"
#include "content/browser/preloading/preload_pipeline_info_impl.h"
#include "content/browser/preloading/preloading.h"
#include "content/browser/preloading/preloading_attempt_impl.h"
#include "content/browser/preloading/preloading_data_impl.h"
#include "content/browser/preloading/prerender/prerender_attributes.h"
#include "content/browser/preloading/prerender/prerender_final_status.h"
#include "content/browser/preloading/prerender/prerender_host.h"
#include "content/browser/preloading/prerender/prerender_host_registry.h"
#include "content/browser/preloading/speculation_rules/speculation_rules_tags.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_registration.h"
#include "content/browser/service_worker/service_worker_registry.h"
#include "content/browser/service_worker/service_worker_test_utils.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/frame_accept_header.h"
#include "content/public/browser/prefetch_handle.h"
#include "content/public/browser/prefetch_priority.h"
#include "content/public/browser/prefetch_request_status_listener.h"
#include "content/public/browser/preload_pipeline_info.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/test/fake_service_worker_context.h"
#include "content/public/test/mock_client_hints_controller_delegate.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/preloading_test_util.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/test/test_web_contents.h"
#include "net/base/load_timing_internal_info.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/base/request_priority.h"
#include "net/http/http_no_vary_search_data.h"
#include "net/http/http_request_headers.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/cpp/parsed_headers.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/proxy_lookup_client.mojom.h"
#include "services/network/test/test_network_context.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/navigation/preloading_headers.h"
#include "third_party/blink/public/common/service_worker/service_worker_status_code.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {
namespace {

// Represents the duration between prefetch is added and its URLRequest is
// started (`URLResponseHead.LoadTimingInfo.request_start`).
constexpr int kAddedToURLRequestStartLatency = 123;
// Represents the duration between the URLRequest is started
// (`URLResponseHead.LoadTimingInfo.request_start`) and the header is received
// (`URLResponseHead.LoadTimingInfo.receive_headers_end`).
constexpr int kHeaderLatency = 456;

// TODO(taiyo): Convert const to constexper.
const char kHTMLMimeType[] = "text/html";

const char kHTMLBody[] = R"(
      <!DOCTYPE HTML>
      <html>
        <head></head>
        <body></body>
      </html>)";

const char kHTMLBodyServerError[] = R"(
    <!DOCTYPE HTML>
<html lang="en">
<head>
  <title>500 Internal Server Error</title>
</head>
<body>
</body>
</html>
)";

class ScopedPrefetchServiceContentBrowserClient
    : public TestContentBrowserClient {
 public:
  explicit ScopedPrefetchServiceContentBrowserClient(
      std::unique_ptr<MockPrefetchServiceDelegate>
          mock_prefetch_service_delegate)
      : mock_prefetch_service_delegate_(
            std::move(mock_prefetch_service_delegate)) {
    old_browser_client_ = SetBrowserClientForTesting(this);
    off_the_record_context_ = std::make_unique<TestBrowserContext>();
    off_the_record_context_->set_is_off_the_record(true);
  }

  ~ScopedPrefetchServiceContentBrowserClient() override {
    EXPECT_EQ(this, SetBrowserClientForTesting(old_browser_client_));
  }

  // ContentBrowserClient.
  std::unique_ptr<PrefetchServiceDelegate> CreatePrefetchServiceDelegate(
      BrowserContext*) override {
    return std::move(mock_prefetch_service_delegate_);
  }

  void UseOffTheRecordContextForStoragePartition(bool use) {
    use_off_the_record_context_for_storage_paritition_ = use;
  }
  // `BrowserContext::GetStoragePartitionForUrl` eventually calls this method
  // on the browser client to get the config. Overwrite it so the prefetch can
  // be rejected due to a non-default storage partition.
  StoragePartitionConfig GetStoragePartitionConfigForSite(
      BrowserContext* browser_context,
      const GURL& site) override {
    if (use_off_the_record_context_for_storage_paritition_) {
      return StoragePartitionConfig::CreateDefault(
          off_the_record_context_.get());
    }
    return TestContentBrowserClient::GetStoragePartitionConfigForSite(
        browser_context, site);
  }

  bool ShouldAllowPrefetchRedirection(
      content::BrowserContext& browser_context,
      const GURL& url,
      const std::string& histogram_suffix) override {
    // Block any URL with "blocked" in it to simulate the behavior.
    return url.spec().find("blocked") == std::string::npos;
  }

 private:
  raw_ptr<ContentBrowserClient> old_browser_client_;
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate_;
  // This browser context is used to generate a different storage partition if
  // `use_off_the_record_context_for_storage_paritition_` is set to true.
  std::unique_ptr<TestBrowserContext> off_the_record_context_;
  bool use_off_the_record_context_for_storage_paritition_{false};
};

// This is only used to test the proxy lookup.
class TestNetworkContext : public network::TestNetworkContext {
 public:
  explicit TestNetworkContext(std::optional<net::ProxyInfo> proxy_info,
                              bool manually_unblock_proxy_lookup = false)
      : proxy_info_(proxy_info),
        manually_unblock_proxy_lookup_(manually_unblock_proxy_lookup) {}

  void LookUpProxyForURL(
      const GURL& url,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      mojo::PendingRemote<network::mojom::ProxyLookupClient>
          pending_proxy_lookup_client) override {
    pending_proxy_lookup_client_ = std::move(pending_proxy_lookup_client);
    if (!manually_unblock_proxy_lookup_) {
      UnblockProxyLookup();
    }
  }

  void UnblockProxyLookup() {
    CHECK(pending_proxy_lookup_client_);
    mojo::Remote<network::mojom::ProxyLookupClient> proxy_lookup_client(
        std::move(pending_proxy_lookup_client_));
    proxy_lookup_client->OnProxyLookupComplete(net::OK, proxy_info_);
  }

 private:
  const std::optional<net::ProxyInfo> proxy_info_;
  const bool manually_unblock_proxy_lookup_;
  mojo::PendingRemote<network::mojom::ProxyLookupClient>
      pending_proxy_lookup_client_;
};

net::RequestPriority ExpectedPriorityForEagerness(
    blink::mojom::SpeculationEagerness eagerness) {
  switch (eagerness) {
    case blink::mojom::SpeculationEagerness::kConservative:
      return net::RequestPriority::MEDIUM;
    case blink::mojom::SpeculationEagerness::kModerate:
      return net::RequestPriority::LOW;
    default:
      return net::RequestPriority::IDLE;
  }
}

class PrefetchFakeServiceWorkerContext : public FakeServiceWorkerContext {
 public:
  explicit PrefetchFakeServiceWorkerContext(
      BrowserTaskEnvironment& task_environment)
      : task_environment_(task_environment) {}

  PrefetchFakeServiceWorkerContext(const PrefetchFakeServiceWorkerContext&) =
      delete;
  PrefetchFakeServiceWorkerContext& operator=(
      const PrefetchFakeServiceWorkerContext&) = delete;

  ~PrefetchFakeServiceWorkerContext() override = default;

  void CheckHasServiceWorker(const GURL& url,
                             const blink::StorageKey& key,
                             CheckHasServiceWorkerCallback callback) override {
    if (long_service_worker_check_duration_.is_positive()) {
      task_environment()->FastForwardBy(long_service_worker_check_duration_);
    }
    if (!MaybeHasRegistrationForStorageKey(key)) {
      std::move(callback).Run(ServiceWorkerCapability::NO_SERVICE_WORKER);
      return;
    }
    auto service_worker_info = std::ranges::find_if(
        service_worker_scopes_,
        [url](const std::pair<GURL, ServiceWorkerCapability>&
                  service_worker_info) {
          return base::StartsWith(url.spec(), service_worker_info.first.spec());
        });
    if (service_worker_info != service_worker_scopes_.end()) {
      std::move(callback).Run(service_worker_info->second);
      return;
    }
    std::move(callback).Run(ServiceWorkerCapability::NO_SERVICE_WORKER);
  }

  void AddServiceWorkerScope(const GURL& scope,
                             ServiceWorkerCapability capability) {
    ASSERT_NE(capability, ServiceWorkerCapability::NO_SERVICE_WORKER);
    service_worker_scopes_[scope] = capability;
  }

  void SetServiceWorkerCheckDuration(base::TimeDelta duration) {
    long_service_worker_check_duration_ = duration;
  }

 private:
  BrowserTaskEnvironment* task_environment() {
    return &task_environment_.get();
  }

  base::TimeDelta long_service_worker_check_duration_;
  std::map<GURL, ServiceWorkerCapability> service_worker_scopes_;
  const base::raw_ref<BrowserTaskEnvironment> task_environment_;
};

struct NavigationResult {
  std::unique_ptr<testing::NiceMock<MockNavigationHandle>> navigation_handle;
  base::test::TestFuture<PrefetchServingHandle> serving_handle_future;
};

// A `content::PrefetchRequestStatusListener` that tracks when the callbacks
// have been called.
class ProbePrefetchRequestStatusListener
    : public content::PrefetchRequestStatusListener {
 public:
  ~ProbePrefetchRequestStatusListener() override = default;

  void OnPrefetchStartFailedGeneric() override {
    prefetch_start_failed_called_ = true;
  }

  void OnPrefetchStartFailedDuplicate() override {
    prefetch_start_failed_duplicate_called_ = true;
  }

  void OnPrefetchResponseCompleted() override {
    prefetch_response_completed_called_ = true;
  }

  void OnPrefetchResponseError() override {
    prefetch_response_error_called_ = true;
  }

  void OnPrefetchResponseServerError(int response_code) override {
    prefetch_response_server_error_called_ = true;
    server_response_code_ = response_code;
  }

  bool GetPrefetchStartFailedCalled() { return prefetch_start_failed_called_; }

  bool GetPrefetchResponseCompletedCalled() {
    return prefetch_response_completed_called_;
  }

  bool GetPrefetchResponseErrorCalled() {
    return prefetch_response_error_called_;
  }

  bool GetPrefetchResponseServerErrorCalled() {
    return prefetch_response_server_error_called_;
  }

  base::WeakPtr<ProbePrefetchRequestStatusListener> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  bool prefetch_start_failed_called_ = false;
  bool prefetch_start_failed_duplicate_called_ = false;
  bool prefetch_response_completed_called_ = false;
  bool prefetch_response_error_called_ = false;
  bool prefetch_response_server_error_called_ = false;

  std::optional<int> server_response_code_;

  base::WeakPtrFactory<ProbePrefetchRequestStatusListener> weak_factory_{this};
};

// A |content::PrefetchRequestStatusListener| that forwards the callback
// resolution to a `ProbePrefetchRequestStatusListener` for testability.
//
// The `ProbePrefetchRequestStatusListener` is needed because the
// `TestablePrefetchRequestStatusListener` is eventually owned by the browser
// context, whereas the `ProbePrefetchRequestStatusListener` is owned by the
// test.
class TestablePrefetchRequestStatusListener
    : public content::PrefetchRequestStatusListener {
 public:
  explicit TestablePrefetchRequestStatusListener(
      base::WeakPtr<ProbePrefetchRequestStatusListener> probe_listener)
      : probe_listener_(probe_listener) {}

  ~TestablePrefetchRequestStatusListener() override = default;

  void OnPrefetchStartFailedGeneric() override {
    probe_listener_->OnPrefetchStartFailedGeneric();
  }

  void OnPrefetchStartFailedDuplicate() override {
    probe_listener_->OnPrefetchStartFailedDuplicate();
  }

  void OnPrefetchResponseCompleted() override {
    probe_listener_->OnPrefetchResponseCompleted();
  }

  void OnPrefetchResponseError() override {
    probe_listener_->OnPrefetchResponseError();
  }

  void OnPrefetchResponseServerError(int response_code) override {
    probe_listener_->OnPrefetchResponseServerError(response_code);
  }

 private:
  base::WeakPtr<ProbePrefetchRequestStatusListener> probe_listener_ = nullptr;
};

class PrefetchServiceTestBase : public PrefetchingMetricsTestBase {
 public:
  const int kServiceWorkerCheckDuration = 1000;
  PrefetchServiceTestBase()
      : test_url_loader_factory_(/*observe_loader_requests=*/true),
        test_shared_url_loader_factory_(
            base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
                &test_url_loader_factory_)) {
    service_worker_context_ =
        std::make_unique<PrefetchFakeServiceWorkerContext>(*task_environment());
  }

  void SetUp() override {
    PrefetchingMetricsTestBase::SetUp();

    InitScopedFeatureList();

    SetTerminalPrefetchURLLoaderFactoryForTesting(
        test_shared_url_loader_factory_.get());

    PrefetchService::SetHostNonUniqueFilterForTesting(
        [](std::string_view) { return false; });
    PrefetchService::SetServiceWorkerContextForTesting(
        service_worker_context_.get());
  }

  void TearDown() override {
    if (PrefetchDocumentManager::GetForCurrentDocument(main_rfh())) {
      PrefetchDocumentManager::DeleteForCurrentDocument(main_rfh());
    }
    mock_navigation_handle_.reset();

    SetTerminalPrefetchURLLoaderFactoryForTesting(nullptr);

    PrefetchService::SetHostNonUniqueFilterForTesting(nullptr);
    PrefetchService::SetServiceWorkerContextForTesting(nullptr);
    test_content_browser_client_.reset();
    request_handler_keep_alive_.clear();
    service_worker_context_.reset();
    PrefetchingMetricsTestBase::TearDown();
  }

  virtual void InitScopedFeatureList() = 0;

  void InitBaseParams() {
    scoped_feature_list_base_params_.InitWithFeaturesAndParameters(
        {
            {
                features::kPrefetchUseContentRefactor,
                {
                    {"ineligible_decoy_request_probability", "0"},
                    {"prefetch_container_lifetime_s", "-1"},
                },
            },
            // We have a feature flag
            // `kPrefetchMultipleActiveSetSizeLimitForBase` to allow concurrent
            // prefetch, but we'll keep using active set size 1 for tests.
            // Override the params to test the behavior of concurrent cases.
            {
                features::kPrefetchSchedulerTesting,
                {
                    {"kPrefetchSchedulerTestingActiveSetSizeLimitForBase", "1"},
                    {"kPrefetchSchedulerTestingActiveSetSizeLimitForBurst",
                     "1"},
                },
            },
        },
        {});
  }

  void MakePrefetchService(std::unique_ptr<MockPrefetchServiceDelegate>
                               mock_prefetch_service_delegate) {
    test_content_browser_client_ =
        std::make_unique<ScopedPrefetchServiceContentBrowserClient>(
            std::move(mock_prefetch_service_delegate));

    BrowserContextImpl::From(browser_context())
        ->SetPrefetchServiceForTesting(
            std::make_unique<PrefetchService>(browser_context()));
  }

  PrefetchService& prefetch_service() {
    return *BrowserContextImpl::From(browser_context())->GetPrefetchService();
  }

  // Creates a prefetch request for |url| on the current main frame.
  void MakePrefetchOnMainFrame(
      const GURL& prefetch_url,
      const PrefetchType& prefetch_type =
          PrefetchType(PreloadingTriggerType::kSpeculationRule,
                       /*use_prefetch_proxy=*/true,
                       blink::mojom::SpeculationEagerness::kImmediate),
      const blink::mojom::Referrer& referrer = blink::mojom::Referrer(),
      network::mojom::NoVarySearchPtr&& no_vary_search_hint =
          network::mojom::NoVarySearchPtr(),
      PreloadingType planned_max_preloading_type = PreloadingType::kPrefetch) {
    CHECK(prefetch_type.IsRendererInitiated());
    PrefetchDocumentManager* prefetch_document_manager =
        PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());
    prefetch_document_manager->PrefetchUrl(
        prefetch_url, prefetch_type,
        GetPredictorForPreloadingTriggerType(prefetch_type.trigger_type()),
        referrer, SpeculationRulesTags(), no_vary_search_hint,
        PreloadPipelineInfo::Create(planned_max_preloading_type));
    task_environment()->RunUntilIdle();
  }

  [[nodiscard]] std::unique_ptr<PrefetchHandle> MakePrefetchFromEmbedder(
      const GURL& prefetch_url,
      const PrefetchType& prefetch_type,
      const blink::mojom::Referrer& referrer = blink::mojom::Referrer(),
      const std::optional<url::Origin> referring_origin = std::nullopt,
      bool is_ahead_of_imminent_navigation = false,
      std::optional<net::HttpNoVarySearchData> no_vary_search_hint =
          std::nullopt) {
    CHECK(!prefetch_type.IsRendererInitiated());

    auto prefetch_request = PrefetchRequest::CreateBrowserInitiated(
        *web_contents(), prefetch_url, prefetch_type,
        test::kPreloadingEmbedderHistogramSuffixForTesting, referrer,
        std::move(referring_origin), std::move(no_vary_search_hint),
        /*priority=*/std::nullopt,
        PreloadPipelineInfo::Create(
            /*planned_max_preloading_type=*/PreloadingType::kPrefetch),
        /*attempt=*/nullptr,
        /*holdback_status_override=*/PreloadingHoldbackStatus::kUnspecified,
        /*ttl=*/std::nullopt,
        /*should_ignore_saver_modes=*/false, is_ahead_of_imminent_navigation);
    return prefetch_service().AddPrefetchRequestWithHandle(
        std::move(prefetch_request));
  }

  // Starts browser-initiated prefetch request.
  //
  // Note: The default `priority` is `PrefetchPriority::kHighest` for backward
  // compatibility with existing tests, which means it will be treated as burst
  // priority (`kBurstForPrefetchPriority`) by default. When testing normal
  // (non-burst) scheduling behavior, explicitly pass
  // `PrefetchPriority::kMedium` (or another non-burst priority).
  [[nodiscard]] std::unique_ptr<content::PrefetchHandle>
  MakePrefetchFromBrowserContext(
      const GURL& url,
      std::optional<net::HttpNoVarySearchData> no_vary_search_data,
      const net::HttpRequestHeaders& additional_headers,
      std::unique_ptr<PrefetchRequestStatusListener> request_status_listener,
      base::TimeDelta ttl = base::Seconds(/* 10 minutes */ 60 * 10),
      bool should_disable_block_until_head_timeout = false,
      PrefetchPriority priority = PrefetchPriority::kHighest) {
    return browser_context()->StartBrowserPrefetchRequest(
        url, test::kPreloadingEmbedderHistogramSuffixForTesting, true,
        no_vary_search_data, priority,
        PreloadPipelineInfo::Create(
            /*planned_max_preloading_type=*/PreloadingType::kPrefetch),
        additional_headers, std::move(request_status_listener), ttl,
        /*should_append_variations_header=*/true,
        should_disable_block_until_head_timeout,
        /*should_bypass_http_cache=*/false);
  }

  int RequestCount() { return test_url_loader_factory_.NumPending(); }

  void ClearCompletedRequests() {
    std::vector<network::TestURLLoaderFactory::PendingRequest>* requests =
        test_url_loader_factory_.pending_requests();

    std::erase_if(
        *requests,
        [](const network::TestURLLoaderFactory::PendingRequest& request) {
          return !request.client.is_connected();
        });
  }

  void VerifyCommonRequestState(const GURL& url) {
    VerifyCommonRequestState(url, {});
  }

  void VerifyCommonRequestStateForWebContentsPrefetch(
      const GURL& url,
      const VerifyCommonRequestStateOptions& options) {
    VerifyCommonRequestStateOptions options_override = options;
    options_override.expected_priority =
        base::FeatureList::IsEnabled(
            features::kPrefetchNetworkPriorityForEmbedders)
            ? net::RequestPriority::MEDIUM
            : net::RequestPriority::IDLE;
    VerifyCommonRequestState(url, options_override);
  }

  void VerifyCommonRequestStateForBrowserContextPrefetch(
      const GURL& url,
      const VerifyCommonRequestStateOptions& options) {
    VerifyCommonRequestStateOptions options_override = options;
    options_override.expected_priority = net::RequestPriority::HIGHEST;
    VerifyCommonRequestState(url, options_override);
  }

  void VerifyCommonRequestState(
      const GURL& url,
      const VerifyCommonRequestStateOptions& options) {
    SCOPED_TRACE(url.spec());
    EXPECT_EQ(RequestCount(), 1);

    network::TestURLLoaderFactory::PendingRequest* request =
        test_url_loader_factory_.GetPendingRequest(0);

    VerifyCommonRequestState(url, options, request);
  }

  void VerifyCommonRequestStateByUrl(const GURL& url) {
    VerifyCommonRequestStateByUrl(url, {});
  }

  void VerifyCommonRequestStateByUrl(
      const GURL& url,
      const VerifyCommonRequestStateOptions& options) {
    SCOPED_TRACE(url.spec());
    auto* pending_request = GetPendingRequestByUrl(url);
    ASSERT_TRUE(pending_request);

    VerifyCommonRequestState(url, options, pending_request);
  }

  // Verify a prefetch attempt is pending (eligible but not started yet, to
  // ensure prefetches are sequential);
  void VerifyPrefetchAttemptIsPending(const GURL& url) {
    PrefetchKey prefetch_key(MainDocumentToken(), url);
    base::WeakPtr<PrefetchContainer> prefetch_container =
        prefetch_service().MatchUrl(prefetch_key);
    ASSERT_TRUE(prefetch_container);
    ASSERT_FALSE(prefetch_container->GetResourceRequest());
    ASSERT_EQ(prefetch_container->GetLoadState(),
              PrefetchContainer::LoadState::kEligible);
  }

  network::mojom::URLResponseHeadPtr CreateURLResponseHeadForPrefetch(
      net::HttpStatusCode http_status,
      const std::string mime_type,
      bool use_prefetch_proxy,
      const std::vector<std::pair<std::string, std::string>>& headers,
      const GURL& request_url) {
    auto head = network::CreateURLResponseHead(http_status);

    head->response_time = base::Time::Now();
    head->request_time =
        head->response_time - base::Milliseconds(kTotalTimeDuration);

    head->load_timing.connect_timing.connect_end =
        base::TimeTicks::Now() - base::Minutes(2);
    head->load_timing.connect_timing.connect_start =
        head->load_timing.connect_timing.connect_end -
        base::Milliseconds(kConnectTimeDuration);

    head->load_timing.receive_headers_end = base::TimeTicks::Now();
    head->load_timing.request_start = head->load_timing.receive_headers_end -
                                      base::Milliseconds(kHeaderLatency);
    head->load_timing_internal_info = net::LoadTimingInternalInfo();

    head->proxy_chain =
        use_prefetch_proxy
            ? net::ProxyChain::FromSchemeHostAndPort(
                  net::ProxyServer::Scheme::SCHEME_HTTPS,
                  PrefetchProxyHost(
                      GURL(MockPrefetchServiceDelegate::kPrefetchProxyAddress))
                      .spec(),
                  std::nullopt)
            : net::ProxyChain::Direct();

    head->mime_type = mime_type;
    for (const auto& header : headers) {
      head->headers->AddHeader(header.first, header.second);
    }
    if (!head->parsed_headers) {
      head->parsed_headers =
          network::PopulateParsedHeaders(head->headers.get(), request_url);
    }

    return head;
  }

  void MakeSingleRedirectAndWait(
      const GURL& url,
      net::HttpStatusCode http_status = net::HTTP_PERMANENT_REDIRECT,
      net::ReferrerPolicy referrer_policy =
          net::ReferrerPolicy::REDUCE_GRANULARITY_ON_TRANSITION_CROSS_ORIGIN,
      bool use_prefetch_proxy = true) {
    network::TestURLLoaderFactory::PendingRequest* request =
        test_url_loader_factory_.GetPendingRequest(0);
    ASSERT_TRUE(request);
    ASSERT_TRUE(request->client);

    net::RedirectInfo redirect_info;
    redirect_info.new_method = "GET";
    redirect_info.new_referrer_policy = referrer_policy;
    redirect_info.new_url = url;
    request->client->OnReceiveRedirect(
        redirect_info,
        CreateURLResponseHeadForPrefetch(http_status, kHTMLMimeType,
                                         use_prefetch_proxy, {}, url));
    task_environment()->RunUntilIdle();
  }

  void Disconnect() {
    network::TestURLLoaderFactory::PendingRequest* request =
        test_url_loader_factory_.GetPendingRequest(0);
    ASSERT_TRUE(request);
    ASSERT_TRUE(request->client);
    request->client.reset();
  }

  void VerifyFollowRedirectParams(size_t expected_follow_redirect_params_size) {
    network::TestURLLoaderFactory::PendingRequest* request =
        test_url_loader_factory_.GetPendingRequest(0);
    ASSERT_TRUE(request);
    ASSERT_TRUE(request->test_url_loader);

    const auto& follow_redirect_params =
        request->test_url_loader->follow_redirect_params();
    EXPECT_EQ(follow_redirect_params.size(),
              expected_follow_redirect_params_size);

    for (const auto& follow_redirect_param : follow_redirect_params) {
      EXPECT_FALSE(follow_redirect_param.headers_update_params.modified_headers
                       .IsEmpty());
      EXPECT_TRUE(follow_redirect_param.headers_update_params
                      .modified_cors_exempt_headers.IsEmpty());
      EXPECT_FALSE(follow_redirect_param.new_url);
    }
  }

  void MakeResponseAndWait(
      net::HttpStatusCode http_status,
      net::Error net_error,
      const std::string mime_type,
      bool use_prefetch_proxy,
      std::vector<std::pair<std::string, std::string>> headers,
      const std::string& body) {
    network::TestURLLoaderFactory::PendingRequest* request =
        test_url_loader_factory_.GetPendingRequest(0);
    ASSERT_TRUE(request);

    auto head = CreateURLResponseHeadForPrefetch(http_status, mime_type,
                                                 use_prefetch_proxy, headers,
                                                 request->request.url);
    MakeResponseAndWait(request->request.url, net_error, std::move(head), body);
  }

  void MakeResponseAndWait(const GURL& url,
                           net::Error net_error,
                           network::mojom::URLResponseHeadPtr head,
                           const std::string& body) {
    network::URLLoaderCompletionStatus status(net_error);
    test_url_loader_factory_.AddResponse(url, std::move(head), body, status);
    task_environment()->RunUntilIdle();
    // Clear responses in the network service so we can inspect the next request
    // that comes in before it is responded to.
    test_url_loader_factory_.ClearResponses();
  }

  void SendHeadOfResponseAndWait(
      net::HttpStatusCode http_status,
      const std::string mime_type,
      bool use_prefetch_proxy,
      std::vector<std::pair<std::string, std::string>> headers,
      uint32_t expected_total_body_size) {
    network::TestURLLoaderFactory::PendingRequest* request =
        test_url_loader_factory_.GetPendingRequest(0);
    // Takes a copy of `url` because `request` can be cancelled during
    // `SendHeadOfResponseAndWait`.
    GURL url = request->request.url;
    ASSERT_FALSE(producer_handle_for_gurl_.count(url));
    ASSERT_TRUE(request);
    SendHeadOfResponseAndWait(http_status, mime_type, use_prefetch_proxy,
                              headers, expected_total_body_size, request);
    ASSERT_TRUE(producer_handle_for_gurl_.count(url));
  }

  void SendHeadOfResponseWithoutWaiting(
      net::HttpStatusCode http_status,
      const std::string mime_type,
      bool use_prefetch_proxy,
      std::vector<std::pair<std::string, std::string>> headers,
      uint32_t expected_total_body_size) {
    network::TestURLLoaderFactory::PendingRequest* request =
        test_url_loader_factory_.GetPendingRequest(0);
    GURL url = request->request.url;
    ASSERT_FALSE(producer_handle_for_gurl_.count(url));
    ASSERT_TRUE(request);
    SendHeadOfResponseWithoutWaiting(http_status, mime_type, use_prefetch_proxy,
                                     headers, expected_total_body_size,
                                     request);
    ASSERT_TRUE(producer_handle_for_gurl_.count(url));
  }

  void SendHeadOfResponseForUrlAndWait(
      const GURL& request_url,
      net::HttpStatusCode http_status,
      const std::string mime_type,
      bool use_prefetch_proxy,
      std::vector<std::pair<std::string, std::string>> headers,
      uint32_t expected_total_body_size) {
    auto* request = GetPendingRequestByUrl(request_url);

    ASSERT_TRUE(request);
    ASSERT_TRUE(request->client);
    GURL url = request->request.url;
    ASSERT_FALSE(producer_handle_for_gurl_.count(url));
    SendHeadOfResponseAndWait(http_status, mime_type, use_prefetch_proxy,
                              headers, expected_total_body_size, request);
    ASSERT_TRUE(producer_handle_for_gurl_.count(url));
  }

  void SendBodyContentOfResponseAndWait(const std::string& body) {
    network::TestURLLoaderFactory::PendingRequest* request =
        test_url_loader_factory_.GetPendingRequest(0);
    ASSERT_TRUE(request);
    SendBodyContentOfResponseAndWait(body, request);
  }

  void SendBodyContentOfResponseForUrlAndWait(const GURL& url,
                                              const std::string& body) {
    auto* request = GetPendingRequestByUrl(url);
    ASSERT_TRUE(request);
    SendBodyContentOfResponseAndWait(body, request);
  }

  void CompleteResponseAndWait(net::Error net_error,
                               uint32_t expected_total_body_size) {
    network::TestURLLoaderFactory::PendingRequest* request =
        test_url_loader_factory_.GetPendingRequest(0);
    ASSERT_TRUE(request);
    CompleteResponseAndWait(net_error, expected_total_body_size, request);
  }

  void CompleteResponseForUrlAndWait(const GURL& url,
                                     net::Error net_error,
                                     uint32_t expected_total_body_size) {
    auto* request = GetPendingRequestByUrl(url);
    ASSERT_TRUE(request);
    CompleteResponseAndWait(net_error, expected_total_body_size, request);
  }

  void Navigate(
      const GURL& url,
      ChildProcessId initiator_process_id,
      const std::optional<blink::LocalFrameToken>& initiator_local_frame_token,
      const std::optional<blink::DocumentToken>& initiator_document_token) {
    mock_navigation_handle_ =
        std::make_unique<testing::NiceMock<MockNavigationHandle>>(
            web_contents());
    mock_navigation_handle_->set_url(url);
    mock_navigation_handle_->set_initiator_process_id(initiator_process_id);
    mock_navigation_handle_->set_initiator_frame_token(
        base::OptionalToPtr(initiator_local_frame_token));
  }

  void NavigateInitiatedByRenderer(const GURL& url) {
    Navigate(url, main_rfh()->GetProcess()->GetID(),
             main_rfh()->GetFrameToken(), MainDocumentToken());
  }

  void NavigateInitiatedByBrowser(const GURL& url) {
    Navigate(url, ChildProcessId(), std::nullopt, std::nullopt);
  }

  void GetPrefetchToServe(
      base::test::TestFuture<PrefetchServingHandle>& future,
      const GURL& url,
      std::optional<blink::DocumentToken> initiator_document_token) {
    auto callback = base::BindOnce(
        [](base::test::TestFuture<PrefetchServingHandle>* future,
           std::vector<PrefetchRequestHandler>* request_handler_keep_alive,
           PrefetchServingHandle prefetch_to_serve) {
          if (prefetch_to_serve) {
            // When GetPrefetchToServe() is successful, also call
            // `CreateRequestHandler()` to simulate
            // `PrefetchURLLoaderInterceptor::OnGetPrefetchComplete()` behavior,
            // which is the primary non-test `GetPrefetchToServe()` code path.
            auto request_handler =
                prefetch_to_serve.CreateRequestHandler().first;
            CHECK(request_handler);
            // Keep-alive the PrefetchRequestHandler, because destructing
            // `request_handler` here can signal that the serving is finished,
            // and e.g. close body mojo pipe.
            request_handler_keep_alive->push_back(std::move(request_handler));
          }
          future->SetValue(std::move(prefetch_to_serve));
        },
        base::Unretained(&future),
        base::Unretained(&request_handler_keep_alive_));
    auto key = PrefetchKey(initiator_document_token, url);
    PrefetchMatchResolver::FindPrefetchForTesting(
        prefetch_service(), std::move(key),
        PrefetchServiceWorkerState::kDisallowed,
        /*is_nav_prerender=*/false, std::move(callback));
  }

  PrefetchServingHandle GetPrefetchToServe(
      const GURL& url,
      std::optional<blink::DocumentToken> initiator_document_token) {
    base::test::TestFuture<PrefetchServingHandle> future;
    GetPrefetchToServe(future, url, std::move(initiator_document_token));
    return future.Take();
  }

  PrefetchServingHandle GetPrefetchToServe(const GURL& url) {
    return GetPrefetchToServe(url, MainDocumentToken());
  }

  // Simulates part of navigation.
  //
  // - Creates MockNavigationHandle.
  // - Starts matching of prefetch `PrefetchMatchResolver::FindPrefetch()`.
  //
  // Note that these are very small part of navigation. For example,
  // post-matching process `OnGotPrefetchToServe()` and redirects are not
  // handled.
  std::unique_ptr<NavigationResult> SimulatePartOfNavigation(
      const GURL& url,
      bool is_renderer_initiated,
      bool is_nav_prerender) {
    return is_renderer_initiated
               ? SimulatePartOfNavigation(
                     url, is_nav_prerender, main_rfh()->GetProcess()->GetID(),
                     main_rfh()->GetFrameToken(), MainDocumentToken())
               : SimulatePartOfNavigation(url, is_nav_prerender,
                                          ChildProcessId(), std::nullopt,
                                          std::nullopt);
  }

  std::unique_ptr<NavigationResult> SimulatePartOfNavigation(
      const GURL& url,
      bool is_nav_prerender,
      ChildProcessId initiator_process_id,
      const std::optional<blink::LocalFrameToken>& initiator_local_frame_token,
      const std::optional<blink::DocumentToken>& initiator_document_token) {
    // Use std::unique_ptr as the below uses raw pointers and references.
    auto res = std::make_unique<NavigationResult>();

    res->navigation_handle =
        std::make_unique<testing::NiceMock<MockNavigationHandle>>(
            web_contents());
    res->navigation_handle->set_url(url);
    res->navigation_handle->set_initiator_process_id(initiator_process_id);
    res->navigation_handle->set_initiator_frame_token(
        base::OptionalToPtr(initiator_local_frame_token));

    auto callback = base::BindOnce(
        [](base::test::TestFuture<PrefetchServingHandle>& serving_handle_future,
           PrefetchServingHandle serving_handle) {
          serving_handle_future.SetValue(std::move(serving_handle));
        },
        std::ref(res->serving_handle_future));
    auto key = PrefetchKey(initiator_document_token, url);
    PrefetchMatchResolver::FindPrefetchForTesting(
        prefetch_service(), std::move(key),
        PrefetchServiceWorkerState::kDisallowed, is_nav_prerender,
        std::move(callback));

    return res;
  }

  ScopedPrefetchServiceContentBrowserClient* test_content_browser_client() {
    return test_content_browser_client_.get();
  }


  static void ExpectServingReaderSuccess(
      const PrefetchServingHandle& serving_handle) {
    ExpectServingReaderSuccess(FROM_HERE, serving_handle);
  }

  static void ExpectServingReaderSuccess(
      const base::Location& location,
      const PrefetchServingHandle& serving_handle) {
    SCOPED_TRACE(::testing::Message() << "callsite: " << location.ToString());

    ASSERT_TRUE(serving_handle);
    EXPECT_TRUE(serving_handle.HasPrefetchStatus());
    EXPECT_EQ(serving_handle.GetPrefetchStatus(),
              PrefetchStatus::kPrefetchSuccessful);
    EXPECT_EQ(serving_handle.GetMatchResolverAction().ToServableState(),
              PrefetchServableState::kServable);
    ASSERT_TRUE(serving_handle.GetPrefetchContainer()->GetNonRedirectHead());
    EXPECT_TRUE(serving_handle.GetPrefetchContainer()
                    ->GetNonRedirectHead()
                    ->was_in_prefetch_cache);
  }

 protected:
  network::TestURLLoaderFactory::PendingRequest* GetPendingRequestByUrl(
      const GURL& url) {
    return base::LinearFind(*test_url_loader_factory_.pending_requests(), url,
                            [](const auto& pending_request) {
                              return pending_request.request.url;
                            });
  }

  void VerifyCommonRequestState(
      const GURL& url,
      const VerifyCommonRequestStateOptions& options,
      const network::TestURLLoaderFactory::PendingRequest* request) {
    ASSERT_TRUE(request);
    content::VerifyCommonRequestState(url, options, request->request,
                                      browser_context());
  }

  void SendHeadOfResponseWithoutWaiting(
      net::HttpStatusCode http_status,
      const std::string mime_type,
      bool use_prefetch_proxy,
      std::vector<std::pair<std::string, std::string>> headers,
      uint32_t expected_total_body_size,
      network::TestURLLoaderFactory::PendingRequest* request) {
    ASSERT_FALSE(producer_handle_for_gurl_.count(request->request.url));
    ASSERT_TRUE(request);
    ASSERT_TRUE(request->client);

    auto head = CreateURLResponseHeadForPrefetch(http_status, mime_type,
                                                 use_prefetch_proxy, headers,
                                                 request->request.url);

    mojo::ScopedDataPipeConsumerHandle body;
    EXPECT_EQ(mojo::CreateDataPipe(
                  expected_total_body_size,
                  producer_handle_for_gurl_[request->request.url], body),
              MOJO_RESULT_OK);

    request->client->OnReceiveResponse(std::move(head), std::move(body),
                                       std::nullopt);
  }

  void SendHeadOfResponseAndWait(
      net::HttpStatusCode http_status,
      const std::string mime_type,
      bool use_prefetch_proxy,
      std::vector<std::pair<std::string, std::string>> headers,
      uint32_t expected_total_body_size,
      network::TestURLLoaderFactory::PendingRequest* request) {
    SendHeadOfResponseWithoutWaiting(http_status, mime_type, use_prefetch_proxy,
                                     headers, expected_total_body_size,
                                     request);
    task_environment()->RunUntilIdle();
  }

  void SendBodyContentOfResponseAndWait(
      const std::string& body,
      network::TestURLLoaderFactory::PendingRequest* request) {
    ASSERT_TRUE(producer_handle_for_gurl_.count(request->request.url));
    ASSERT_TRUE(producer_handle_for_gurl_[request->request.url]);

    EXPECT_EQ(producer_handle_for_gurl_[request->request.url]->WriteAllData(
                  base::as_byte_span(body)),
              MOJO_RESULT_OK);
    // Ok to ignore `actually_written_bytes` because of `...ALL_OR_NONE`.
    task_environment()->RunUntilIdle();
  }

  void CompleteResponseWithoutWaiting(net::Error net_error,
                                      uint32_t expected_total_body_size) {
    network::TestURLLoaderFactory::PendingRequest* request =
        test_url_loader_factory_.GetPendingRequest(0);
    ASSERT_TRUE(request);
    CompleteResponseWithoutWaiting(net_error, expected_total_body_size,
                                   request);
  }

  void CompleteResponseWithoutWaiting(
      net::Error net_error,
      uint32_t expected_total_body_size,
      network::TestURLLoaderFactory::PendingRequest* request) {
    ASSERT_TRUE(request);
    ASSERT_TRUE(request->client);
    if (producer_handle_for_gurl_.count(request->request.url)) {
      producer_handle_for_gurl_[request->request.url].reset();
      producer_handle_for_gurl_.erase(request->request.url);
    }

    network::URLLoaderCompletionStatus completion_status(net_error);
    completion_status.decoded_body_length =
        base::ByteSize(expected_total_body_size);
    request->client->OnComplete(completion_status);

    test_url_loader_factory_.ClearResponses();
  }

  void CompleteResponseAndWait(
      net::Error net_error,
      uint32_t expected_total_body_size,
      network::TestURLLoaderFactory::PendingRequest* request) {
    CompleteResponseWithoutWaiting(net_error, expected_total_body_size,
                                   request);
    task_environment()->RunUntilIdle();
  }

  base::ScopedMockElapsedTimersForTest scoped_test_timer_;

  std::unique_ptr<PrefetchFakeServiceWorkerContext> service_worker_context_;

  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory>
      test_shared_url_loader_factory_;

  base::test::ScopedFeatureList scoped_feature_list_base_params_;
  // Disable sampling of UKM preloading logs.
  content::test::PreloadingConfigOverride preloading_config_override_;

  std::unique_ptr<testing::NiceMock<MockNavigationHandle>>
      mock_navigation_handle_;

  std::unique_ptr<ScopedPrefetchServiceContentBrowserClient>
      test_content_browser_client_;

  std::map<GURL, mojo::ScopedDataPipeProducerHandle> producer_handle_for_gurl_;

  std::vector<PrefetchRequestHandler> request_handler_keep_alive_;
  std::vector<std::unique_ptr<PrefetchHandle>> test_prefetch_handles_;
};

class PrefetchServiceTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<PrefetchRearchParam> {
 public:
  PrefetchServiceTest() : WithPrefetchRearchParam(GetParam()) {}

  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
  }
};

INSTANTIATE_TEST_SUITE_P(ParametrizedTests,
                         PrefetchServiceTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

class PrefetchServicePrePrefetchTest : public PrefetchServiceTest {
 public:
  void SetUp() override {
    PrefetchServiceTest::SetUp();
    // Skip the `force_off_the_main_thread` params, which would just duplicate
    // the others here:
    // - The tests here start prefetches only via `PrePrefetchService`, which
    //   `features::kPrefetchOffTheMainThreadForceForTesting` doesn't affect.
    // - `InitScopedFeatureList()` overrides the parameters of
    //   `features::kPrefetchOffTheMainThread` set by `InitRearchFeatures()`.
    if (rearch_param().force_off_the_main_thread) {
      GTEST_SKIP() << "PrefetchServicePrePrefetchTest doesn't use "
                      "force_off_the_main_thread.";
    }
    pre_prefetch_service_ = PrePrefetchService::Create(
        browser_context(),
        /*embedder_non_ui_thread_update_headers_callbacks=*/{},
        url::Origin::Create(GURL("https://example.com")),
        /*initial_javascript_enabled_hint=*/true,
        /*initial_should_append_variations_header_hint=*/false);
  }

  void TearDown() override {
    pre_prefetch_service_.reset();
    PrefetchServiceTest::TearDown();
  }

  void InitScopedFeatureList() override {
    PrefetchServiceTest::InitScopedFeatureList();
    preprefetch_feature_list_.InitAndEnableFeature(
        features::kPrefetchOffTheMainThread);
  }

  PrePrefetchService* pre_prefetch_service() {
    return pre_prefetch_service_.get();
  }

  [[nodiscard]] std::unique_ptr<PrePrefetchHandle> PostMakePrePrefetchAndWait(
      const GURL& prefetch_url) {
    CHECK(pre_prefetch_service());
    return PostStartPrePrefetchRequestAndWaitForTesting(*pre_prefetch_service(),
                                                        prefetch_url);
  }
  [[nodiscard]] std::unique_ptr<PrefetchHandle> AddPrefetchFromPrePrefetch(
      std::unique_ptr<PrePrefetchHandle> pre_prefetch_handle) {
    return prefetch_service().AddPrefetchRequestFromPrePrefetch(
        std::move(pre_prefetch_handle));
  }

 private:
  std::unique_ptr<PrePrefetchService> pre_prefetch_service_;
  base::test::ScopedFeatureList preprefetch_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(ParametrizedTests,
                         PrefetchServicePrePrefetchTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

TEST_P(PrefetchServiceTest, SuccessCase) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/true,
                   blink::mojom::SpeculationEagerness::kImmediate);
  MakePrefetchOnMainFrame(GURL("https://example.com"), prefetch_type);

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));

  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 1, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           GetMetricsSuffixTriggerTypeAndEagerness(
               prefetch_type, /*histogram_suffix=*/std::nullopt)}),
      false, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchPotentialCandidateServingResult."
                    "PerMatchingCandidate.",
                    GetMetricsSuffixTriggerTypeAndEagerness(
                        prefetch_type, /*histogram_suffix=*/std::nullopt)}),
      PrefetchPotentialCandidateServingResult::kServed, 1);
}

TEST_P(PrefetchServiceTest, SuccessCase_Browser) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  net::HttpRequestHeaders request_additional_headers = {};
  request_additional_headers.SetHeader("foo", "bar");
  request_additional_headers.SetHeader("foo1", "bar1");

  std::unique_ptr<ProbePrefetchRequestStatusListener> probe_listener =
      std::make_unique<ProbePrefetchRequestStatusListener>();

  std::unique_ptr<content::PrefetchRequestStatusListener>
      request_status_listener =
          std::make_unique<TestablePrefetchRequestStatusListener>(
              probe_listener->GetWeakPtr());

  std::unique_ptr<content::PrefetchHandle> handle =
      MakePrefetchFromBrowserContext(GURL("https://example.com?b=1"),
                                     std::nullopt, request_additional_headers,
                                     std::move(request_status_listener));
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForBrowserContextPrefetch(
      GURL("https://example.com?b=1"),
      {.use_prefetch_proxy = false,
       .additional_headers = request_additional_headers});

  EXPECT_FALSE(probe_listener->GetPrefetchStartFailedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseCompletedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseErrorCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseServerErrorCalled());

  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteRecorded(std::size(kHTMLBody));

  EXPECT_FALSE(probe_listener->GetPrefetchStartFailedCalled());
  EXPECT_TRUE(probe_listener->GetPrefetchResponseCompletedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseErrorCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseServerErrorCalled());

  NavigateInitiatedByBrowser(GURL("https://example.com?b=1"));

  PrefetchServingHandle serving_handle =
      GetPrefetchToServe(GURL("https://example.com?b=1"), std::nullopt);
  ExpectServingReaderSuccess(serving_handle);
  EXPECT_EQ(serving_handle.GetPrefetchContainer()->GetURL(),
            GURL("https://example.com/?b=1"));

  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           GetMetricsSuffixTriggerTypeAndEagerness(
               PrefetchType(PreloadingTriggerType::kEmbedder,
                            /*use_prefetch_proxy=*/false),
               test::kPreloadingEmbedderHistogramSuffixForTesting)}),
      false, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchPotentialCandidateServingResult."
                    "PerMatchingCandidate.",
                    GetMetricsSuffixTriggerTypeAndEagerness(
                        PrefetchType(PreloadingTriggerType::kEmbedder,
                                     /*use_prefetch_proxy=*/false),
                        test::kPreloadingEmbedderHistogramSuffixForTesting)}),
      PrefetchPotentialCandidateServingResult::kServed, 1);
}

TEST_P(PrefetchServiceTest, SuccessCase_Browser_NoVarySearch) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  net::HttpRequestHeaders request_additional_headers = {};
  request_additional_headers.SetHeader("foo", "bar");
  request_additional_headers.SetHeader("foo1", "bar1");

  std::unique_ptr<ProbePrefetchRequestStatusListener> probe_listener =
      std::make_unique<ProbePrefetchRequestStatusListener>();

  std::unique_ptr<content::PrefetchRequestStatusListener>
      request_status_listener =
          std::make_unique<TestablePrefetchRequestStatusListener>(
              probe_listener->GetWeakPtr());

  net::HttpNoVarySearchData nvs_data =
      net::HttpNoVarySearchData::CreateFromNoVaryParams({"a"}, false);
  std::unique_ptr<content::PrefetchHandle> handle =
      MakePrefetchFromBrowserContext(GURL("https://example.com?a=1"), nvs_data,
                                     request_additional_headers,
                                     std::move(request_status_listener));
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForBrowserContextPrefetch(
      GURL("https://example.com?a=1"),
      {.use_prefetch_proxy = false,
       .additional_headers = request_additional_headers});

  EXPECT_FALSE(probe_listener->GetPrefetchStartFailedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseCompletedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseErrorCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseServerErrorCalled());

  MakeResponseAndWait(
      net::HTTP_OK, net::OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", R"(params=("a"))"}},
      kHTMLBody);

  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteRecorded(std::size(kHTMLBody));

  EXPECT_FALSE(probe_listener->GetPrefetchStartFailedCalled());
  EXPECT_TRUE(probe_listener->GetPrefetchResponseCompletedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseErrorCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseServerErrorCalled());

  NavigateInitiatedByBrowser(GURL("https://example.com"));

  PrefetchServingHandle serving_handle =
      GetPrefetchToServe(GURL("https://example.com"), std::nullopt);
  ExpectServingReaderSuccess(serving_handle);
  EXPECT_EQ(serving_handle.GetPrefetchContainer()->GetURL(),
            GURL("https://example.com/?a=1"));
}

TEST_P(PrefetchServiceTest, FailureCase_Browser_ServerErrorResponseCode) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::unique_ptr<ProbePrefetchRequestStatusListener> probe_listener =
      std::make_unique<ProbePrefetchRequestStatusListener>();

  std::unique_ptr<content::PrefetchRequestStatusListener>
      request_status_listener =
          std::make_unique<TestablePrefetchRequestStatusListener>(
              probe_listener->GetWeakPtr());

  std::unique_ptr<content::PrefetchHandle> handle =
      MakePrefetchFromBrowserContext(GURL("https://example.com?b=1"),
                                     std::nullopt, {},
                                     std::move(request_status_listener));
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForBrowserContextPrefetch(
      GURL("https://example.com?b=1"), {.use_prefetch_proxy = false});

  EXPECT_FALSE(probe_listener->GetPrefetchStartFailedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseCompletedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseErrorCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseServerErrorCalled());

  MakeResponseAndWait(net::HTTP_INTERNAL_SERVER_ERROR, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false, {}, kHTMLBodyServerError);

  ExpectPrefetchResponseReceivedRecorded(net::HTTP_INTERNAL_SERVER_ERROR);
  ExpectPrefetchCompleteRecorded(std::size(kHTMLBodyServerError));

  EXPECT_FALSE(probe_listener->GetPrefetchStartFailedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseCompletedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseErrorCalled());
  EXPECT_TRUE(probe_listener->GetPrefetchResponseServerErrorCalled());

  NavigateInitiatedByBrowser(GURL("https://example.com?b=1"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com?b=1")));
}

TEST_P(PrefetchServiceTest, FailureCase_Browser_NetError) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::unique_ptr<ProbePrefetchRequestStatusListener> probe_listener =
      std::make_unique<ProbePrefetchRequestStatusListener>();

  std::unique_ptr<content::PrefetchRequestStatusListener>
      request_status_listener =
          std::make_unique<TestablePrefetchRequestStatusListener>(
              probe_listener->GetWeakPtr());

  EXPECT_FALSE(probe_listener->GetPrefetchStartFailedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseCompletedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseErrorCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseServerErrorCalled());

  std::unique_ptr<content::PrefetchHandle> handle =
      MakePrefetchFromBrowserContext(GURL("https://example.com?c=1"),
                                     std::nullopt, {},
                                     std::move(request_status_listener));
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForBrowserContextPrefetch(
      GURL("https://example.com?c=1"), {.use_prefetch_proxy = false});
  MakeResponseAndWait(net::HTTP_OK, net::ERR_FAILED, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  EXPECT_FALSE(probe_listener->GetPrefetchStartFailedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseCompletedCalled());
  EXPECT_TRUE(probe_listener->GetPrefetchResponseErrorCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseServerErrorCalled());

  ExpectPrefetchFailedNetError(net::ERR_FAILED,
                               blink::mojom::SpeculationEagerness::kImmediate,
                               /*is_accurate_triggering=*/false,
                               /*browser_initiated_prefetch=*/true);

  NavigateInitiatedByBrowser(GURL("https://example.com?c=1"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com?c=1")));
}

TEST_P(PrefetchServiceTest, FailureCase_Browser_NotEligibleNonHttps) {
  if (base::FeatureList::IsEnabled(
          features::kPrefetchOffTheMainThreadForceForTesting)) {
    // HTTPS eligibility check is currently implemented in `AwPrefetchManager`
    // (Java side), so it is still checked in non-test code but is outside of
    // `kPrefetchOffTheMainThreadForceForTesting` test path, so skipping this
    // test for now.
    // TODO(crbug.com/452389538): Add HTTPS eligibility check also to
    // `//content/browser` side.
    GTEST_SKIP();
  }

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::unique_ptr<ProbePrefetchRequestStatusListener> probe_listener =
      std::make_unique<ProbePrefetchRequestStatusListener>();

  std::unique_ptr<content::PrefetchRequestStatusListener>
      request_status_listener =
          std::make_unique<TestablePrefetchRequestStatusListener>(
              probe_listener->GetWeakPtr());

  EXPECT_FALSE(probe_listener->GetPrefetchStartFailedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseCompletedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseErrorCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseServerErrorCalled());

  std::unique_ptr<content::PrefetchHandle> handle =
      MakePrefetchFromBrowserContext(GURL("http://example.com"), std::nullopt,
                                     {}, std::move(request_status_listener));
  task_environment()->RunUntilIdle();

  EXPECT_TRUE(probe_listener->GetPrefetchStartFailedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseCompletedCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseErrorCalled());
  EXPECT_FALSE(probe_listener->GetPrefetchResponseServerErrorCalled());

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligibleSchemeIsNotHttps, 1);
  ExpectPrefetchNotEligible(PreloadingEligibility::kSchemeIsNotHttps,
                            /*is_accurate=*/false,
                            /*browser_initiated_prefetch=*/true);

  NavigateInitiatedByBrowser(GURL("http://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("http://example.com")));
}

TEST_P(PrefetchServiceTest, BrowserContextPrefetchRespectsTTL) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  net::HttpRequestHeaders request_additional_headers = {};
  request_additional_headers.SetHeader("foo", "bar");
  request_additional_headers.SetHeader("foo1", "bar1");

  std::unique_ptr<ProbePrefetchRequestStatusListener> probe_listener =
      std::make_unique<ProbePrefetchRequestStatusListener>();

  std::unique_ptr<content::PrefetchRequestStatusListener>
      request_status_listener =
          std::make_unique<TestablePrefetchRequestStatusListener>(
              probe_listener->GetWeakPtr());

  std::unique_ptr<content::PrefetchHandle> handle =
      MakePrefetchFromBrowserContext(GURL("https://example.com?b=1"),
                                     std::nullopt, request_additional_headers,
                                     std::move(request_status_listener),
                                     base::Minutes(5));
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForBrowserContextPrefetch(
      GURL("https://example.com?b=1"),
      {.use_prefetch_proxy = false,
       .additional_headers = request_additional_headers});

  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);
  NavigateInitiatedByBrowser(GURL("https://example.com?b=1"));

  PrefetchServingHandle serving_handle =
      GetPrefetchToServe(GURL("https://example.com?b=1"), std::nullopt);
  EXPECT_EQ(serving_handle.GetPrefetchContainer()->GetURL(),
            GURL("https://example.com?b=1"));

  task_environment()->FastForwardBy(base::Minutes(5));
  EXPECT_FALSE(serving_handle);
}

TEST_P(PrefetchServiceTest,
       BrowserContextPrefetchAdditionalHeadersRemovedOnCrossOriginRedirect) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  net::HttpRequestHeaders request_additional_headers = {};
  request_additional_headers.SetHeader("foo", "bar");
  request_additional_headers.SetHeader("foo1", "bar1");

  std::unique_ptr<content::PrefetchHandle> handle =
      MakePrefetchFromBrowserContext(GURL("https://example.com"), std::nullopt,
                                     request_additional_headers,
                                     /*request_status_listener=*/nullptr);
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForBrowserContextPrefetch(
      GURL("https://example.com"),
      {.use_prefetch_proxy = false,
       .additional_headers = request_additional_headers});
  VerifyFollowRedirectParams(0);

  MakeSingleRedirectAndWait(GURL("https://other.example/redirect"));
  VerifyFollowRedirectParams(1);

  // The additional headers supplied for the originally-requested URL should be
  // removed when following a redirect to a different origin, matching the
  // behaviour of `NavigationRequest::OnRedirectChecksComplete()`.
  network::TestURLLoaderFactory::PendingRequest* request =
      test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(request);
  ASSERT_TRUE(request->test_url_loader);
  const auto& follow_redirect_params =
      request->test_url_loader->follow_redirect_params();
  ASSERT_EQ(follow_redirect_params.size(), 1u);
  EXPECT_THAT(follow_redirect_params[0].headers_update_params.removed_headers,
              testing::IsSupersetOf({"foo", "foo1"}));

  base::WeakPtr<PrefetchContainer> prefetch_container =
      prefetch_service().MatchUrl(
          PrefetchKey(std::nullopt, GURL("https://example.com")));
  ASSERT_TRUE(prefetch_container);
  ASSERT_TRUE(prefetch_container->GetResourceRequest());
  EXPECT_EQ(prefetch_container->GetResourceRequest()->url,
            GURL("https://other.example/redirect"));
  EXPECT_FALSE(
      prefetch_container->GetResourceRequest()->headers.HasHeader("foo"));
  EXPECT_FALSE(
      prefetch_container->GetResourceRequest()->headers.HasHeader("foo1"));
}

TEST_P(PrefetchServiceTest,
       BrowserContextPrefetchAdditionalHeadersKeptOnSameOriginRedirect) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  net::HttpRequestHeaders request_additional_headers = {};
  request_additional_headers.SetHeader("foo", "bar");
  request_additional_headers.SetHeader("foo1", "bar1");

  std::unique_ptr<content::PrefetchHandle> handle =
      MakePrefetchFromBrowserContext(GURL("https://example.com"), std::nullopt,
                                     request_additional_headers,
                                     /*request_status_listener=*/nullptr);
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForBrowserContextPrefetch(
      GURL("https://example.com"),
      {.use_prefetch_proxy = false,
       .additional_headers = request_additional_headers});
  VerifyFollowRedirectParams(0);

  MakeSingleRedirectAndWait(GURL("https://example.com/redirect"));
  VerifyFollowRedirectParams(1);

  // The additional headers should be kept when following a same-origin
  // redirect.
  network::TestURLLoaderFactory::PendingRequest* request =
      test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(request);
  ASSERT_TRUE(request->test_url_loader);
  const auto& follow_redirect_params =
      request->test_url_loader->follow_redirect_params();
  ASSERT_EQ(follow_redirect_params.size(), 1u);
  EXPECT_THAT(follow_redirect_params[0].headers_update_params.removed_headers,
              testing::Not(testing::Contains(testing::AnyOf("foo", "foo1"))));

  base::WeakPtr<PrefetchContainer> prefetch_container =
      prefetch_service().MatchUrl(
          PrefetchKey(std::nullopt, GURL("https://example.com")));
  ASSERT_TRUE(prefetch_container);
  ASSERT_TRUE(prefetch_container->GetResourceRequest());
  EXPECT_EQ(prefetch_container->GetResourceRequest()->url,
            GURL("https://example.com/redirect"));
  EXPECT_EQ(prefetch_container->GetResourceRequest()->headers.GetHeader("foo"),
            "bar");
  EXPECT_EQ(prefetch_container->GetResourceRequest()->headers.GetHeader("foo1"),
            "bar1");
}

TEST_P(PrefetchServiceTest, PrefetchDoesNotMatchIfDocumentTokenDoesNotMatch) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));

  // No servable PrefetchContainer is returned for different DocumentToken.
  blink::DocumentToken different_document_token;
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com"),
                                  different_document_token));
}

TEST_P(PrefetchServiceTest, SuccessCase_Embedder) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  const PrefetchType prefetch_type = PrefetchType(
      PreloadingTriggerType::kEmbedder, /*use_prefetch_proxy=*/false);
  auto handle =
      MakePrefetchFromEmbedder(GURL("https://example.com"), prefetch_type);
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForWebContentsPrefetch(GURL("https://example.com"),
                                                 {.use_prefetch_proxy = false});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  // Verify that the prefetch request was successful.
  // TODO(crbug.com/40269462): Revise current helper functions (ExpectPrefetch*)
  // for browser-initiated prefetch.
  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteRecorded(std::size(kHTMLBody));

  NavigateInitiatedByBrowser(GURL("https://example.com"));

  ExpectServingReaderSuccess(
      GetPrefetchToServe(GURL("https://example.com"), std::nullopt));

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 1, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           GetMetricsSuffixTriggerTypeAndEagerness(
               prefetch_type,
               test::kPreloadingEmbedderHistogramSuffixForTesting)}),
      false, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchPotentialCandidateServingResult."
                    "PerMatchingCandidate.",
                    GetMetricsSuffixTriggerTypeAndEagerness(
                        prefetch_type,
                        test::kPreloadingEmbedderHistogramSuffixForTesting)}),
      PrefetchPotentialCandidateServingResult::kServed, 1);
}

TEST_P(PrefetchServiceTest,
       PrefetchDoesNotMatchIfDocumentTokenDoesNotMatch_Embedder) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  auto handle =
      MakePrefetchFromEmbedder(GURL("https://example.com"),
                               PrefetchType(PreloadingTriggerType::kEmbedder,
                                            /*use_prefetch_proxy=*/false));
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForWebContentsPrefetch(GURL("https://example.com"),
                                                 {.use_prefetch_proxy = false});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  // Verify that the prefetch request was successful.
  // TODO(crbug.com/40269462): Revise current helper functions (ExpectPrefetch*)
  // for browser-initiated prefetch.
  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteRecorded(std::size(kHTMLBody));

  NavigateInitiatedByBrowser(GURL("https://example.com"));

  // No servable PrefetchContainer is returned for different DocumentToken.
  EXPECT_FALSE(
      GetPrefetchToServe(GURL("https://example.com"), MainDocumentToken()));
}

// Test that Prefetch from PrePrefetch can be served successfully.
TEST_P(PrefetchServicePrePrefetchTest, SuccessCase_Embedder_PrePrefetch) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false);
  auto handle = AddPrefetchFromPrePrefetch(
      PostMakePrePrefetchAndWait(GURL("https://example.com")));

  VerifyCommonRequestState(
      GURL("https://example.com"),
      VerifyCommonRequestStateOptions{
          .use_prefetch_proxy = false,
          .expected_priority = net::RequestPriority::HIGHEST});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  // Verify that the prefetch request was successful.
  // TODO(crbug.com/40269462): Revise current helper functions (ExpectPrefetch*)
  // for browser-initiated prefetch.
  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteRecorded(std::size(kHTMLBody));

  NavigateInitiatedByBrowser(GURL("https://example.com"));

  PrefetchServingHandle serving_handle =
      GetPrefetchToServe(GURL("https://example.com"), std::nullopt);
  ExpectServingReaderSuccess(serving_handle);

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 1, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           GetMetricsSuffixTriggerTypeAndEagerness(
               prefetch_type,
               test::kPreloadingEmbedderHistogramSuffixForTesting)}),
      false, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchPotentialCandidateServingResult."
                    "PerMatchingCandidate.",
                    GetMetricsSuffixTriggerTypeAndEagerness(
                        prefetch_type,
                        test::kPreloadingEmbedderHistogramSuffixForTesting)}),
      PrefetchPotentialCandidateServingResult::kServed, 1);
}

TEST_P(PrefetchServiceTest, NoPrefetchingPreloadingDisabled) {
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();

  // When preloading is disabled, then |PrefetchService| doesn't take the
  // prefetch at all.
  EXPECT_CALL(*mock_prefetch_service_delegate, IsSomePreloadingEnabled)
      .Times(1)
      .WillOnce(testing::Return(PreloadingEligibility::kPreloadingDisabled));

  MakePrefetchService(std::move(mock_prefetch_service_delegate));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligiblePreloadingDisabled, 1);
  ExpectPrefetchNotEligible(PreloadingEligibility::kPreloadingDisabled);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, NoPrefetchingDomainNotInAllowList) {
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();

  // When referring page is not in allow list, then |PrefetchService| doesn't
  // take the prefetch at all.
  EXPECT_CALL(*mock_prefetch_service_delegate,
              IsDomainInPrefetchAllowList(testing::_))
      .Times(1)
      .WillOnce(testing::Return(false));

  MakePrefetchService(std::move(mock_prefetch_service_delegate));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  ExpectPrefetchNotEligible(PreloadingEligibility::kCrossOrigin);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));

}

class PrefetchServiceAllowAllDomainsTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<PrefetchRearchParam> {
 public:
  PrefetchServiceAllowAllDomainsTest() : WithPrefetchRearchParam(GetParam()) {}

  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
    // Override `kPrefetchUseContentRefactor`.
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kPrefetchUseContentRefactor,
          {{"ineligible_decoy_request_probability", "0"},
           {"prefetch_container_lifetime_s", "-1"},
           {"allow_all_domains", "true"}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(ParametrizedTests,
                         PrefetchServiceAllowAllDomainsTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

TEST_P(PrefetchServiceAllowAllDomainsTest, AllowAllDomains) {
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();

  // When "allow_all_domains" is set to true, then we can prefetch from all
  // domains, not just those in the allow list.
  EXPECT_CALL(*mock_prefetch_service_delegate,
              IsDomainInPrefetchAllowList(testing::_))
      .Times(0);

  MakePrefetchService(std::move(mock_prefetch_service_delegate));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));
}

class PrefetchServiceAllowAllDomainsForExtendedPreloadingTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<PrefetchRearchParam> {
 public:
  PrefetchServiceAllowAllDomainsForExtendedPreloadingTest()
      : WithPrefetchRearchParam(GetParam()) {}

  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
    // Override `kPrefetchUseContentRefactor`.
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kPrefetchUseContentRefactor,
          {{"ineligible_decoy_request_probability", "0"},
           {"prefetch_container_lifetime_s", "-1"},
           {"allow_all_domains_for_extended_preloading", "true"}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    ParametrizedTests,
    PrefetchServiceAllowAllDomainsForExtendedPreloadingTest,
    testing::ValuesIn(PrefetchRearchParam::Params()));

TEST_P(PrefetchServiceAllowAllDomainsForExtendedPreloadingTest,
       ExtendedPreloadingEnabled) {
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();

  // Allow all domains if and only if extended preloading is enabled.
  EXPECT_CALL(*mock_prefetch_service_delegate, IsExtendedPreloadingEnabled)
      .Times(1)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*mock_prefetch_service_delegate,
              IsDomainInPrefetchAllowList(testing::_))
      .Times(0);

  MakePrefetchService(std::move(mock_prefetch_service_delegate));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceAllowAllDomainsForExtendedPreloadingTest,
       ExtendedPreloadingDisabled) {
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();

  // If extended preloading is disabled, then we check the allow list.
  EXPECT_CALL(*mock_prefetch_service_delegate, IsExtendedPreloadingEnabled)
      .Times(1)
      .WillOnce(testing::Return(false));
  EXPECT_CALL(*mock_prefetch_service_delegate,
              IsDomainInPrefetchAllowList(testing::_))
      .Times(1)
      .WillOnce(testing::Return(false));

  MakePrefetchService(std::move(mock_prefetch_service_delegate));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  ExpectPrefetchNotEligible(PreloadingEligibility::kCrossOrigin);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));

}

TEST_P(PrefetchServiceTest, NonProxiedPrefetchDoesNotRequireAllowList) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/referrer"));

  // Assume we have a delegate which will not grant access to the proxy for this
  // domain. Nonetheless a non-proxied prefetch should work.
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();
  ON_CALL(*mock_prefetch_service_delegate, IsExtendedPreloadingEnabled)
      .WillByDefault(testing::Return(false));
  ON_CALL(*mock_prefetch_service_delegate,
          IsDomainInPrefetchAllowList(testing::_))
      .WillByDefault(testing::Return(false));

  MakePrefetchService(std::move(mock_prefetch_service_delegate));

  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = false});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, NotEligibleHostnameNonUnique) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  PrefetchService::SetHostNonUniqueFilterForTesting(
      [](std::string_view) { return true; });

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligibleHostIsNonUnique, 1);
  ExpectPrefetchNotEligible(PreloadingEligibility::kHostIsNonUnique);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, NotEligibleDataSaverEnabled) {
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();

  // When data saver is enabled, then |PrefetchService| doesn't start the
  // prefetch at all.
  EXPECT_CALL(*mock_prefetch_service_delegate, IsSomePreloadingEnabled)
      .Times(1)
      .WillOnce(testing::Return(PreloadingEligibility::kDataSaverEnabled));

  MakePrefetchService(std::move(mock_prefetch_service_delegate));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligibleDataSaverEnabled, 1);
  ExpectPrefetchNotEligible(PreloadingEligibility::kDataSaverEnabled);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, NotEligibleNonHttps) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("http://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligibleSchemeIsNotHttps, 1);
  ExpectPrefetchNotEligible(PreloadingEligibility::kSchemeIsNotHttps);

  NavigateInitiatedByRenderer(GURL("http://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("http://example.com")));
}

TEST_P(PrefetchServiceTest, NotEligiblePrefetchProxyNotAvailable) {
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();

  // If the prefetch proxy URL is invalid, then we can't make prefetches that
  // require the proxy. However, non-proxied prefetches are fine.
  EXPECT_CALL(*mock_prefetch_service_delegate, GetDefaultPrefetchProxyHost)
      .Times(1)
      .WillOnce(testing::Return(GURL("")));

  MakePrefetchService(std::move(mock_prefetch_service_delegate));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligiblePrefetchProxyNotAvailable, 1);
  ExpectPrefetchNotEligible(PreloadingEligibility::kPrefetchProxyNotAvailable);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest,
       EligiblePrefetchProxyNotAvailableNonProxiedPrefetch) {
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();

  // If the prefetch proxy URL is invalid, then we can't make prefetches that
  // require the proxy. However, non-proxied prefetches are fine.
  EXPECT_CALL(*mock_prefetch_service_delegate, GetDefaultPrefetchProxyHost)
      .Times(1)
      .WillOnce(testing::Return(GURL("")));

  MakePrefetchService(std::move(mock_prefetch_service_delegate));

  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  VerifyCommonRequestState(GURL("https://example.com"));
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, NotEligibleOriginWithinRetryAfterWindow) {
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();

  EXPECT_CALL(*mock_prefetch_service_delegate,
              IsOriginOutsideRetryAfterWindow(GURL("https://example.com")))
      .Times(1)
      .WillOnce(testing::Return(false));

  MakePrefetchService(std::move(mock_prefetch_service_delegate));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligibleRetryAfter, 1);
  ExpectPrefetchNotEligible(PreloadingEligibility::kRetryAfter);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, EligibleNonHttpsNonProxiedPotentiallyTrustworthy) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(
      GURL("https://localhost"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  VerifyCommonRequestState(GURL("https://localhost"));
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://localhost"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://localhost")));
}

TEST_P(PrefetchServiceTest, NotEligibleServiceWorkerRegistered) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  service_worker_context_->AddRegistrationToRegisteredStorageKeys(
      blink::StorageKey::CreateFromStringForTesting("https://example.com"));
  service_worker_context_->AddServiceWorkerScope(
      GURL("https://example.com"),
      ServiceWorkerCapability::SERVICE_WORKER_WITH_FETCH_HANDLER);

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligibleUserHasServiceWorker, 1);
  ExpectPrefetchNotEligible(PreloadingEligibility::kUserHasServiceWorker);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest,
       NotEligibleServiceWorkerRegisteredServiceWorkerCheckUKM) {
  // ukm::TestAutoSetUkmRecorder ukm_recorder;
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  service_worker_context_->AddRegistrationToRegisteredStorageKeys(
      blink::StorageKey::CreateFromStringForTesting("https://example.com"));
  service_worker_context_->AddServiceWorkerScope(
      GURL("https://example.com"),
      ServiceWorkerCapability::SERVICE_WORKER_WITH_FETCH_HANDLER);
  service_worker_context_->SetServiceWorkerCheckDuration(
      base::Microseconds(kServiceWorkerCheckDuration));

  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  EXPECT_EQ(RequestCount(), 0);

  NavigateInitiatedByRenderer(GURL("https://example.com"));

  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));

  ForceLogsUploadAndGetUkmId();
  // Now check the UKM records.
  using UkmEntry = ukm::builders::Preloading_Attempt;
  auto actual_attempts = test_ukm_recorder()->GetEntries(
      UkmEntry::kEntryName,
      {
          UkmEntry::kPrefetchServiceWorkerRegisteredCheckName,
          UkmEntry::kPrefetchServiceWorkerRegisteredForURLCheckDurationName,
      });
  EXPECT_EQ(actual_attempts.size(), 1u);
  ASSERT_TRUE(actual_attempts[0].metrics.count(
      UkmEntry::kPrefetchServiceWorkerRegisteredCheckName));
  EXPECT_EQ(actual_attempts[0]
                .metrics[UkmEntry::kPrefetchServiceWorkerRegisteredCheckName],
            static_cast<int64_t>(
                PreloadingAttemptImpl::ServiceWorkerRegisteredCheck::kPath));
  ASSERT_TRUE(actual_attempts[0].metrics.count(
      UkmEntry::kPrefetchServiceWorkerRegisteredForURLCheckDurationName));
  EXPECT_EQ(
      actual_attempts[0].metrics
          [UkmEntry::kPrefetchServiceWorkerRegisteredForURLCheckDurationName],
      ukm::GetExponentialBucketMin(
          kServiceWorkerCheckDuration,
          PreloadingAttemptImpl::
              kServiceWorkerRegisteredCheckDurationBucketSpacing));
}

TEST_P(PrefetchServiceTest, EligibleServiceWorkerNotRegistered) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  service_worker_context_->AddRegistrationToRegisteredStorageKeys(
      blink::StorageKey::CreateFromStringForTesting("https://other.com"));
  service_worker_context_->AddServiceWorkerScope(
      GURL("https://other.com"),
      ServiceWorkerCapability::SERVICE_WORKER_WITH_FETCH_HANDLER);

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest,
       EligibleServiceWorkerNotRegisteredServiceWorkerCheckUKM) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  service_worker_context_->AddRegistrationToRegisteredStorageKeys(
      blink::StorageKey::CreateFromStringForTesting("https://other.com"));
  service_worker_context_->AddServiceWorkerScope(
      GURL("https://other.com"),
      ServiceWorkerCapability::SERVICE_WORKER_WITH_FETCH_HANDLER);

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  NavigateInitiatedByRenderer(GURL("https://example.com"));

  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));

  ForceLogsUploadAndGetUkmId();
  // Now check the UKM records.
  using UkmEntry = ukm::builders::Preloading_Attempt;
  auto actual_attempts = test_ukm_recorder()->GetEntries(
      UkmEntry::kEntryName,
      {
          UkmEntry::kPrefetchServiceWorkerRegisteredCheckName,
          UkmEntry::kPrefetchServiceWorkerRegisteredForURLCheckDurationName,
      });
  EXPECT_EQ(actual_attempts.size(), 1u);

  ASSERT_TRUE(actual_attempts[0].metrics.count(
      UkmEntry::kPrefetchServiceWorkerRegisteredCheckName));
  EXPECT_EQ(
      actual_attempts[0]
          .metrics[UkmEntry::kPrefetchServiceWorkerRegisteredCheckName],
      static_cast<int64_t>(
          PreloadingAttemptImpl::ServiceWorkerRegisteredCheck::kOriginOnly));
  ASSERT_TRUE(actual_attempts[0].metrics.count(
      UkmEntry::kPrefetchServiceWorkerRegisteredForURLCheckDurationName));
  EXPECT_EQ(
      actual_attempts[0].metrics
          [UkmEntry::kPrefetchServiceWorkerRegisteredForURLCheckDurationName],
      ukm::GetExponentialBucketMin(
          0, PreloadingAttemptImpl::
                 kServiceWorkerRegisteredCheckDurationBucketSpacing));
}

TEST_P(PrefetchServiceTest, NotEligibleServiceWorkerNoFetchHandlerRegistered) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  service_worker_context_->AddRegistrationToRegisteredStorageKeys(
      blink::StorageKey::CreateFromStringForTesting("https://example.com"));
  service_worker_context_->AddServiceWorkerScope(
      GURL("https://example.com"),
      ServiceWorkerCapability::SERVICE_WORKER_NO_FETCH_HANDLER);

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligibleUserHasServiceWorkerNoFetchHandler, 1);
  ExpectPrefetchNotEligible(
      PreloadingEligibility::kUserHasServiceWorkerNoFetchHandler);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest,
       NotEligibleServiceWorkerNoFetchHandlerRegisteredServiceWorkerCheckUKM) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  service_worker_context_->AddRegistrationToRegisteredStorageKeys(
      blink::StorageKey::CreateFromStringForTesting("https://example.com"));
  service_worker_context_->AddServiceWorkerScope(
      GURL("https://example.com"),
      ServiceWorkerCapability::SERVICE_WORKER_NO_FETCH_HANDLER);
  service_worker_context_->SetServiceWorkerCheckDuration(
      base::Microseconds(kServiceWorkerCheckDuration));

  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  EXPECT_EQ(RequestCount(), 0);

  NavigateInitiatedByRenderer(GURL("https://example.com"));

  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));

  ForceLogsUploadAndGetUkmId();
  // Now check the UKM records.
  using UkmEntry = ukm::builders::Preloading_Attempt;
  auto actual_attempts = test_ukm_recorder()->GetEntries(
      UkmEntry::kEntryName,
      {
          UkmEntry::kPrefetchServiceWorkerRegisteredCheckName,
          UkmEntry::kPrefetchServiceWorkerRegisteredForURLCheckDurationName,
      });
  EXPECT_EQ(actual_attempts.size(), 1u);

  ASSERT_TRUE(actual_attempts[0].metrics.count(
      UkmEntry::kPrefetchServiceWorkerRegisteredCheckName));
  EXPECT_EQ(actual_attempts[0]
                .metrics[UkmEntry::kPrefetchServiceWorkerRegisteredCheckName],
            static_cast<int64_t>(
                PreloadingAttemptImpl::ServiceWorkerRegisteredCheck::kPath));
  ASSERT_TRUE(actual_attempts[0].metrics.count(
      UkmEntry::kPrefetchServiceWorkerRegisteredForURLCheckDurationName));
  EXPECT_EQ(
      actual_attempts[0].metrics
          [UkmEntry::kPrefetchServiceWorkerRegisteredForURLCheckDurationName],
      ukm::GetExponentialBucketMin(
          kServiceWorkerCheckDuration,
          PreloadingAttemptImpl::
              kServiceWorkerRegisteredCheckDurationBucketSpacing));
}

TEST_P(PrefetchServiceTest, EligibleServiceWorkerNotRegisteredAtThisPath) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  service_worker_context_->AddRegistrationToRegisteredStorageKeys(
      blink::StorageKey::CreateFromStringForTesting("https://example.com"));
  service_worker_context_->AddServiceWorkerScope(
      GURL("https://example.com/sw"),
      ServiceWorkerCapability::SERVICE_WORKER_WITH_FETCH_HANDLER);

  MakePrefetchOnMainFrame(GURL("https://example.com/non_sw/index.html"));

  VerifyCommonRequestState(GURL("https://example.com/non_sw/index.html"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com/non_sw/index.html"));
  ExpectServingReaderSuccess(
      GetPrefetchToServe(GURL("https://example.com/non_sw/index.html")));
}

TEST_P(PrefetchServiceTest, NotEligibleUserHasCookies) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligibleUserHasCookies, 1);
  ExpectPrefetchNotEligible(PreloadingEligibility::kUserHasCookies);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, EligibleUserHasCookiesForDifferentUrl) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  ASSERT_TRUE(SetCookie(GURL("https://other.com"), "testing"));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, EligibleSameOriginPrefetchCanHaveExistingCookies) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/referrer"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));

  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  VerifyCommonRequestState(GURL("https://example.com"));
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, FailedCookiesChangedAfterPrefetchStarted) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  // Adding a cookie after the prefetch has started will cause it to fail when
  // being served.
  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));
  task_environment()->RunUntilIdle();

  NavigateInitiatedByRenderer(GURL("https://example.com"));

  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteRecorded(std::size(kHTMLBody));


  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));

  // ReadyTime will be included in the UKM, because the prefetch was ready, and
  // then failed.
  ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kFailure,
                        .failure = ToPreloadingFailureReason(
                            PrefetchStatus::kPrefetchNotUsedCookiesChanged),
                        .is_accurate = true,
                        .expect_ready_time = true});
  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchNotUsedCookiesChanged, 1);
}

TEST_P(PrefetchServiceTest, SameOriginPrefetchIgnoresProxyRequirement) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/referrer"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  // Make a same-origin prefetch that requires the proxy. The proxy requirement
  // is only enforced for cross-origin requests.
  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"));
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  // serving_page_metrics->required_private_prefetch_proxy will be true if the
  // prefetch is marked as requiring the proxy when cross origin, even if only
  // prefetch request was same-origin.
  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest,
       NotEligibleSameSiteCrossOriginPrefetchRequiresProxy) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/referrer"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  // Make a same-site cross-origin prefetch that requires the proxy. These types
  // of prefetches are blocked.
  MakePrefetchOnMainFrame(GURL("https://other.example.com"));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::
          kPrefetchIneligibleSameSiteCrossOriginPrefetchRequiredProxy,
      1);
  ExpectPrefetchNotEligible(
      PreloadingEligibility::kSameSiteCrossOriginPrefetchRequiredProxy);

  NavigateInitiatedByRenderer(GURL("https://other.example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://other.example.com")));
}

TEST_P(PrefetchServiceTest, NotEligibleExistingConnectProxy) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  net::ProxyInfo proxy_info;
  proxy_info.UseNamedProxy("proxy.com");
  TestNetworkContext network_context_for_proxy_lookup(proxy_info);
  PrefetchService::SetNetworkContextForProxyLookupForTesting(
      &network_context_for_proxy_lookup);

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligibleExistingProxy, 1);
  ExpectPrefetchNotEligible(PreloadingEligibility::kExistingProxy);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));

  PrefetchService::SetNetworkContextForProxyLookupForTesting(nullptr);
}

TEST_P(PrefetchServiceTest, EligibleExistingConnectProxyButSameOriginPrefetch) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/referrer"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  net::ProxyInfo proxy_info;
  proxy_info.UseNamedProxy("proxy.com");
  TestNetworkContext network_context_for_proxy_lookup(proxy_info);
  PrefetchService::SetNetworkContextForProxyLookupForTesting(
      &network_context_for_proxy_lookup);

  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  VerifyCommonRequestState(GURL("https://example.com"));
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));

  PrefetchService::SetNetworkContextForProxyLookupForTesting(nullptr);
}

TEST_P(PrefetchServiceTest, FailedNon2XXResponseCode) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_NOT_FOUND, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchFailedAfterResponseReceived(
      net::HTTP_NOT_FOUND, std::size(kHTMLBody),
      PrefetchStatus::kPrefetchFailedNon2XX);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, FailedNetError) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::ERR_FAILED, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchFailedNetError(net::ERR_FAILED);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, HandleRetryAfterResponse) {
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();

  EXPECT_CALL(
      *mock_prefetch_service_delegate,
      ReportOriginRetryAfter(GURL("https://example.com"), base::Seconds(1234)))
      .Times(1);

  MakePrefetchService(std::move(mock_prefetch_service_delegate));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});

  // Simulate the origin responding with a "retry-after" header.
  MakeResponseAndWait(net::HTTP_SERVICE_UNAVAILABLE, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"Retry-After", "1234"}, {"X-Testing", "Hello World"}},
                      "");

  ExpectPrefetchFailedAfterResponseReceived(
      net::HTTP_SERVICE_UNAVAILABLE, 0, PrefetchStatus::kPrefetchFailedNon2XX);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, SuccessNonHTML) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});

  std::string body = "fake PDF";
  MakeResponseAndWait(net::HTTP_OK, net::OK, "application/pdf",
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, body);

  ExpectPrefetchSuccess(body.size());

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));
}

// Regression test for crbug.com/1491889. Completes a prefetch, and then changes
// the cookies for the prefetched URL. It then creates two NavigationRequests
// (to the same URL) and calls GetPrefetchToServe for each request. This can
// happen in practice when a user clicks on a link to a URL twice).
TEST_P(PrefetchServiceTest,
       MultipleNavigationRequestsCallGetPrefetchAfterCookieChange) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  // Adding a cookie after the prefetch has started will cause it to fail when
  // being served.
  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));
  task_environment()->RunUntilIdle();

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  base::test::TestFuture<PrefetchServingHandle> future_1;
  GetPrefetchToServe(future_1, GURL("https://example.com"),
                     MainDocumentToken());
  EXPECT_TRUE(future_1.Wait());
  // No prefetch should be returned (the example.com prefetch had its cookies
  // changed).
  EXPECT_FALSE(future_1.Get().GetPrefetchContainer());

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  base::test::TestFuture<PrefetchServingHandle> future_2;
  GetPrefetchToServe(future_2, GURL("https://example.com"),
                     MainDocumentToken());
  EXPECT_TRUE(future_2.Wait());
  EXPECT_FALSE(future_2.Get().GetPrefetchContainer());
}

TEST_P(PrefetchServiceTest, NotServeableNavigationInDifferentRenderFrameHost) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  // Since the navigation is occurring in a LocalFrameToken other than where the
  // prefetch was requested from, we cannot use it.
  blink::LocalFrameToken other_token(base::UnguessableToken::Create());
  ASSERT_NE(other_token, main_rfh()->GetFrameToken());
  blink::DocumentToken different_document_token;
  ASSERT_NE(different_document_token, MainDocumentToken());
  Navigate(GURL("https://example.com"), main_rfh()->GetProcess()->GetID(),
           other_token, different_document_token);

  ExpectPrefetchSuccess(std::size(kHTMLBody));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com"),
                                  different_document_token));
}

class PrefetchServiceWithHTMLOnlyTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<PrefetchRearchParam> {
 public:
  PrefetchServiceWithHTMLOnlyTest() : WithPrefetchRearchParam(GetParam()) {}

  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
    // Override `kPrefetchUseContentRefactor`.
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kPrefetchUseContentRefactor,
          {{"ineligible_decoy_request_probability", "0"},
           {"prefetch_container_lifetime_s", "-1"},
           {"html_only", "true"}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(ParametrizedTests,
                         PrefetchServiceWithHTMLOnlyTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

TEST_P(PrefetchServiceWithHTMLOnlyTest, FailedNonHTMLWithHTMLOnly) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});

  std::string body = "fake PDF";
  MakeResponseAndWait(net::HTTP_OK, net::OK, "application/pdf",
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, body);

  ExpectPrefetchFailedAfterResponseReceived(
      net::HTTP_OK, body.size(),
      PrefetchStatus::kPrefetchFailedMIMENotSupported);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

class PrefetchServiceAlwaysMakeDecoyRequestTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<PrefetchRearchParam> {
 public:
  PrefetchServiceAlwaysMakeDecoyRequestTest()
      : WithPrefetchRearchParam(GetParam()) {}

  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
    // Override `kPrefetchUseContentRefactor`.
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kPrefetchUseContentRefactor,
          {{"ineligible_decoy_request_probability", "1"},
           {"prefetch_container_lifetime_s", "-1"}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(ParametrizedTests,
                         PrefetchServiceAlwaysMakeDecoyRequestTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

TEST_P(PrefetchServiceAlwaysMakeDecoyRequestTest, DecoyRequest) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  // A decoy is considered a failure.
  ExpectPrefetchFailedBeforeResponseReceived(
      PrefetchStatus::kPrefetchIsPrivacyDecoy);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceAlwaysMakeDecoyRequestTest,
       NavigateBeforeDecoyResponseReceived) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));

  ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kUnspecified});
}

TEST_P(PrefetchServiceAlwaysMakeDecoyRequestTest,
       NoDecoyRequestDisableDecoysBasedOnUserSettings) {
  std::unique_ptr<MockPrefetchServiceDelegate> mock_prefetch_service_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();

  EXPECT_CALL(*mock_prefetch_service_delegate, DisableDecoysBasedOnUserSettings)
      .Times(1)
      .WillOnce(testing::Return(true));

  MakePrefetchService(std::move(mock_prefetch_service_delegate));

  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  EXPECT_EQ(RequestCount(), 0);

  ExpectPrefetchNotEligible(PreloadingEligibility::kUserHasCookies);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceAlwaysMakeDecoyRequestTest, RedirectDecoyRequest) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  service_worker_context_->AddRegistrationToRegisteredStorageKeys(
      blink::StorageKey::CreateFromStringForTesting("https://redirect.com"));
  service_worker_context_->AddServiceWorkerScope(
      GURL("https://redirect.com"),
      ServiceWorkerCapability::SERVICE_WORKER_WITH_FETCH_HANDLER);

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  // The redirect is ineligible, but will be followed since the prefetch is now
  // a decoy.
  MakeSingleRedirectAndWait(GURL("https://redirect.com"));
  VerifyFollowRedirectParams(1);

  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchFailedBeforeResponseReceived(
      PrefetchStatus::kPrefetchIsPrivacyDecoy);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceAlwaysMakeDecoyRequestTest,
       InitialDecoyStoppedOnNonUserStateIneligibleRedirect) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  // An ineligible redirect unrelated to user state stops even an initial decoy.
  MakeSingleRedirectAndWait(GURL("http://redirect.com"));
  VerifyFollowRedirectParams(0);

  ExpectPrefetchNoNetErrorOrResponseReceived(/*is_eligible=*/true);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
  ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kUnspecified});
}

TEST_P(PrefetchServiceAlwaysMakeDecoyRequestTest,
       RedirectDecoyStoppedOnNonUserStateIneligibleRedirect) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  service_worker_context_->AddRegistrationToRegisteredStorageKeys(
      blink::StorageKey::CreateFromStringForTesting("https://redirect.com"));
  service_worker_context_->AddServiceWorkerScope(
      GURL("https://redirect.com"),
      ServiceWorkerCapability::SERVICE_WORKER_WITH_FETCH_HANDLER);

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  // Hop 1 is ineligible due to a Service Worker, so the prefetch becomes a
  // decoy (with `PrefetchStatus::kPrefetchNotFinishedInTime` already set) and
  // follows the redirect.
  MakeSingleRedirectAndWait(GURL("https://redirect.com"));
  VerifyFollowRedirectParams(1);

  // Hop 2 is ineligible for a reason unrelated to user state, so the decoy must
  // stop without following the redirect.
  MakeSingleRedirectAndWait(GURL("http://non-https.com"));
  VerifyFollowRedirectParams(1);

  ExpectPrefetchNoNetErrorOrResponseReceived(/*is_eligible=*/true);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
  ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kRunning});
}

TEST_P(PrefetchServiceAlwaysMakeDecoyRequestTest,
       InitialDecoyContinuesOnUserStateIneligibleRedirect) {
  auto mock_delegate =
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>();
  // Decoy decision is made on the initial request; the subsequent user-state
  // ineligible redirect should continue via `IsDecoy()` without re-consulting
  // user settings.
  EXPECT_CALL(*mock_delegate, DisableDecoysBasedOnUserSettings)
      .Times(1)
      .WillOnce(testing::Return(false));
  MakePrefetchService(std::move(mock_delegate));

  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));
  service_worker_context_->AddRegistrationToRegisteredStorageKeys(
      blink::StorageKey::CreateFromStringForTesting("https://redirect.com"));
  service_worker_context_->AddServiceWorkerScope(
      GURL("https://redirect.com"),
      ServiceWorkerCapability::SERVICE_WORKER_WITH_FETCH_HANDLER);

  MakePrefetchOnMainFrame(GURL("https://example.com"));
  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});

  MakeSingleRedirectAndWait(GURL("https://redirect.com"));
  VerifyFollowRedirectParams(1);

  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);
  ExpectPrefetchFailedBeforeResponseReceived(
      PrefetchStatus::kPrefetchIsPrivacyDecoy);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceAlwaysMakeDecoyRequestTest,
       InitialDecoyContinuesAsDecoyOnEligibleRedirect) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));

  MakePrefetchOnMainFrame(GURL("https://example.com"));
  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});

  MakeSingleRedirectAndWait(GURL("https://redirect.com"));
  VerifyFollowRedirectParams(1);

  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);
  ExpectPrefetchFailedBeforeResponseReceived(
      PrefetchStatus::kPrefetchIsPrivacyDecoy);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceAlwaysMakeDecoyRequestTest,
       NoDecoyRequestWhenBlockedByConnectionAllowlist) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  PrefetchServiceInjectedEligibilityCheckFuture eligibility_check_future(
      prefetch_service());

  MakePrefetchOnMainFrame(GURL("https://example.com"));
  eligibility_check_future->Take().Run(
      PreloadingEligibility::kBlockedByConnectionAllowlist);
  task_environment()->RunUntilIdle();

  EXPECT_EQ(RequestCount(), 0);
  ExpectPrefetchNotEligible(
      PreloadingEligibility::kBlockedByConnectionAllowlist);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

// A non-decoy prefetch whose redirect is blocked by Connection-Allowlist stops
// without becoming a decoy (instead of hitting `NOTREACHED()`).
TEST_P(PrefetchServiceAlwaysMakeDecoyRequestTest,
       NoDecoyOnRedirectBlockedByConnectionAllowlist) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  // Inject the eligibility of the redirect only.
  PrefetchServiceInjectedEligibilityCheckFuture
      redirect_eligibility_check_callback_future(prefetch_service());
  MakeSingleRedirectAndWait(GURL("https://redirect.com"));
  redirect_eligibility_check_callback_future->Take().Run(
      PreloadingEligibility::kBlockedByConnectionAllowlist);
  task_environment()->RunUntilIdle();
  VerifyFollowRedirectParams(0);

  ExpectPrefetchFailedBeforeResponseReceived(
      PrefetchStatus::kPrefetchFailedIneligibleRedirect);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

// An initial decoy whose redirect is blocked by Connection-Allowlist stops
// instead of continuing as a decoy (or hitting `NOTREACHED()`).
TEST_P(PrefetchServiceAlwaysMakeDecoyRequestTest,
       InitialDecoyStoppedOnRedirectBlockedByConnectionAllowlist) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  // Inject the eligibility of the redirect only.
  PrefetchServiceInjectedEligibilityCheckFuture
      redirect_eligibility_check_callback_future(prefetch_service());
  MakeSingleRedirectAndWait(GURL("https://redirect.com"));
  redirect_eligibility_check_callback_future->Take().Run(
      PreloadingEligibility::kBlockedByConnectionAllowlist);
  task_environment()->RunUntilIdle();
  VerifyFollowRedirectParams(0);

  ExpectPrefetchNoNetErrorOrResponseReceived(/*is_eligible=*/true);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
  ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kUnspecified});
}

// When `kPrefetchStopDecoyOnNonUserStateIneligibleRedirect` is disabled, an
// initial decoy continues as a decoy even on a non-user-state ineligible
// redirect (matching the pre-fix behavior).
TEST_P(
    PrefetchServiceAlwaysMakeDecoyRequestTest,
    InitialDecoyContinuesOnNonUserStateIneligibleRedirectWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList disable_kill_switch;
  disable_kill_switch.InitAndDisableFeature(
      features::kPrefetchStopDecoyOnNonUserStateIneligibleRedirect);

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  MakeSingleRedirectAndWait(GURL("http://redirect.com"));
  VerifyFollowRedirectParams(1);

  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);
  ExpectPrefetchFailedBeforeResponseReceived(
      PrefetchStatus::kPrefetchIsPrivacyDecoy);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

// Even when `kPrefetchStopDecoyOnNonUserStateIneligibleRedirect` is disabled,
// a non-decoy prefetch whose redirect is blocked by Connection-Allowlist still
// stops without becoming a decoy or hitting `NOTREACHED()`.
TEST_P(PrefetchServiceAlwaysMakeDecoyRequestTest,
       NoDecoyOnRedirectBlockedByConnectionAllowlistWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList disable_kill_switch;
  disable_kill_switch.InitAndDisableFeature(
      features::kPrefetchStopDecoyOnNonUserStateIneligibleRedirect);

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  // Inject the eligibility of the redirect only.
  PrefetchServiceInjectedEligibilityCheckFuture
      redirect_eligibility_check_callback_future(prefetch_service());
  MakeSingleRedirectAndWait(GURL("https://redirect.com"));
  redirect_eligibility_check_callback_future->Take().Run(
      PreloadingEligibility::kBlockedByConnectionAllowlist);
  task_environment()->FastForwardBy(base::TimeDelta());
  VerifyFollowRedirectParams(0);

  ExpectPrefetchFailedBeforeResponseReceived(
      PrefetchStatus::kPrefetchFailedIneligibleRedirect);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

class PrefetchServiceIncognitoTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<PrefetchRearchParam> {
 public:
  PrefetchServiceIncognitoTest() : WithPrefetchRearchParam(GetParam()) {}

  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
  }

 protected:
  std::unique_ptr<BrowserContext> CreateBrowserContext() override {
    auto browser_context = std::make_unique<TestBrowserContext>();
    browser_context->set_is_off_the_record(true);
    return browser_context;
  }
};

INSTANTIATE_TEST_SUITE_P(ParametrizedTests,
                         PrefetchServiceIncognitoTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

TEST_P(PrefetchServiceIncognitoTest, OffTheRecordEligible) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(
      GURL("https://example.com/"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  VerifyCommonRequestState(GURL("https://example.com/"));
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false, {}, kHTMLBody);
  ExpectPrefetchSuccess(std::size(kHTMLBody));
}

TEST_P(PrefetchServiceTest, NonDefaultStoragePartition) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  test_content_browser_client_->UseOffTheRecordContextForStoragePartition(true);

  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligibleNonDefaultStoragePartition, 1);
  ExpectPrefetchNotEligible(PreloadingEligibility::kNonDefaultStoragePartition);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
}

TEST_P(PrefetchServiceTest, NonDefaultStoragePartitionReferringFrame) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const StoragePartitionConfig kGuestPartitionConfig =
      StoragePartitionConfig::Create(browser_context(), "someapp",
                                     "somepartition", /*in_memory=*/false);
  scoped_refptr<SiteInstance> guest_site_instance =
      SiteInstance::CreateForGuest(browser_context(), kGuestPartitionConfig);
  SetContents(TestWebContents::Create(browser_context(), guest_site_instance));

  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  EXPECT_EQ(RequestCount(), 0);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchIneligibleNonDefaultStoragePartition, 1);
  ExpectPrefetchNotEligible(PreloadingEligibility::kNonDefaultStoragePartition);
}

TEST_P(PrefetchServiceTest, StreamingURLLoaderSuccessCase) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});

  // Send the head of the navigation. The prefetch should be servable after this
  // point. The body of the response will be streaming to the serving URL loader
  // as its received.
  SendHeadOfResponseAndWait(net::HTTP_OK, kHTMLMimeType,
                            /*use_prefetch_proxy=*/true,
                            {{"X-Testing", "Hello World"}},
                            std::size(kHTMLBody));

  // Navigate to the URL before the prefetch response is complete.
  NavigateInitiatedByRenderer(GURL("https://example.com"));

  // Check the metrics while the prefetch is still in progress.
  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteNotRecorded();


  PrefetchServingHandle serving_handle =
      GetPrefetchToServe(GURL("https://example.com"));
  ASSERT_TRUE(serving_handle);
  EXPECT_TRUE(serving_handle.HasPrefetchStatus());
  EXPECT_EQ(serving_handle.GetPrefetchStatus(),
            PrefetchStatus::kPrefetchNotFinishedInTime);
  EXPECT_EQ(serving_handle.GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);
  EXPECT_TRUE(serving_handle.GetPrefetchContainer()->GetNonRedirectHead());
  EXPECT_TRUE(serving_handle.GetPrefetchContainer()
                  ->GetNonRedirectHead()
                  ->was_in_prefetch_cache);

  // Send the body and completion status of the request, then recheck all of the
  // metrics.
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  // Check the metrics now that the prefetch is complete.
  ExpectPrefetchSuccess(std::size(kHTMLBody),
                        blink::mojom::SpeculationEagerness::kImmediate,
                        /*is_accurate=*/true);
  ExpectServingReaderSuccess(serving_handle);
}

TEST_P(PrefetchServiceTest, NoVarySearchSuccessCase) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com/?a=1"));

  VerifyCommonRequestState(GURL("https://example.com/?a=1"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(
      net::HTTP_OK, net::OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/true,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", R"(params=("a"))"}},
      kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  PrefetchServingHandle serving_handle =
      GetPrefetchToServe(GURL("https://example.com"));
  ExpectServingReaderSuccess(serving_handle);
  EXPECT_EQ(serving_handle.GetPrefetchContainer()->GetURL(),
            GURL("https://example.com/?a=1"));
}

TEST_P(PrefetchServiceTest, NoVarySearchSuccessCase_Embedder) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  auto handle =
      MakePrefetchFromEmbedder(GURL("https://example.com?a=1"),
                               PrefetchType(PreloadingTriggerType::kEmbedder,
                                            /*use_prefetch_proxy=*/false));
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForWebContentsPrefetch(
      GURL("https://example.com?a=1"), {.use_prefetch_proxy = false});
  MakeResponseAndWait(
      net::HTTP_OK, net::OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", R"(params=("a"))"}},
      kHTMLBody);

  // TODO(crbug.com/40269462): Revise current helper functions (ExpectPrefetch*)
  // for browser-initiated prefetch.
  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteRecorded(std::size(kHTMLBody));

  NavigateInitiatedByBrowser(GURL("https://example.com"));

  PrefetchServingHandle serving_handle =
      GetPrefetchToServe(GURL("https://example.com"), std::nullopt);
  ExpectServingReaderSuccess(serving_handle);
  EXPECT_EQ(serving_handle.GetPrefetchContainer()->GetURL(),
            GURL("https://example.com/?a=1"));
}

// Test that Prefetch from PrePrefetch can be served via NVS matching.
TEST_P(PrefetchServicePrePrefetchTest,
       NoVarySearchSuccessCase_Embedder_PrePrefetch) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false);
  auto handle = AddPrefetchFromPrePrefetch(
      PostMakePrePrefetchAndWait(GURL("https://example.com/?a=1")));

  VerifyCommonRequestState(
      GURL("https://example.com/?a=1"),
      VerifyCommonRequestStateOptions{
          .use_prefetch_proxy = false,
          .expected_priority = net::RequestPriority::HIGHEST});
  MakeResponseAndWait(
      net::HTTP_OK, net::OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", R"(params=("a"))"}},
      kHTMLBody);

  // TODO(crbug.com/40269462): Revise current helper functions (ExpectPrefetch*)
  // for browser-initiated prefetch.
  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteRecorded(std::size(kHTMLBody));

  NavigateInitiatedByBrowser(GURL("https://example.com"));

  PrefetchServingHandle serving_handle =
      GetPrefetchToServe(GURL("https://example.com"), std::nullopt);
  ExpectServingReaderSuccess(serving_handle);
  EXPECT_EQ(serving_handle.GetPrefetchContainer()->GetURL(),
            GURL("https://example.com/?a=1"));
}

TEST_P(PrefetchServiceTest, PrefetchEligibleRedirect) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  MakeSingleRedirectAndWait(GURL("https://redirect.com"));
  VerifyFollowRedirectParams(1);

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Redirect.Result",
      PrefetchRedirectResult::kSuccessRedirectFollowed, 1);

  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 2, 1);
}

TEST_P(PrefetchServiceTest, IneligibleRedirectCookies) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  ASSERT_TRUE(SetCookie(GURL("https://redirect.com"), "testing"));

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL("https://example.com"), MainDocumentToken());

  // Since the redirect URL has cookies, it is ineligible for prefetching and
  // causes the prefetch to fail. Also since checking if the URL has cookies
  // requires mojo, the eligibility check will not complete immediately.
  MakeSingleRedirectAndWait(GURL("https://redirect.com"));
  VerifyFollowRedirectParams(0);

  // Falls back to normal navigation.
  EXPECT_FALSE(future.Take());

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Redirect.Result",
      PrefetchRedirectResult::kFailedIneligible, 1);

  ExpectPrefetchFailedBeforeResponseReceived(
      PrefetchStatus::kPrefetchFailedIneligibleRedirect,
      /*is_accurate=*/true);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));

  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.AfterClick.RedirectChainSize", 0);
}

TEST_P(PrefetchServiceTest, IneligibleRedirectServiceWorker) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  service_worker_context_->AddRegistrationToRegisteredStorageKeys(
      blink::StorageKey::CreateFromStringForTesting("https://redirect.com"));
  service_worker_context_->AddServiceWorkerScope(
      GURL("https://redirect.com"),
      ServiceWorkerCapability::SERVICE_WORKER_WITH_FETCH_HANDLER);

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  // Since the redirect URL has cookies, it is ineligible for prefetching and
  // causes the prefetch to fail. Also the eligibility check should fail
  // immediately.
  MakeSingleRedirectAndWait(GURL("https://redirect.com"));
  VerifyFollowRedirectParams(0);

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Redirect.Result",
      PrefetchRedirectResult::kFailedIneligible, 1);

  ExpectPrefetchFailedBeforeResponseReceived(
      PrefetchStatus::kPrefetchFailedIneligibleRedirect);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));

  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.AfterClick.RedirectChainSize", 0);
}

TEST_P(PrefetchServiceTest, InvalidRedirect) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  // The redirect is considered invalid because it has a non-3XX HTTP code.
  MakeSingleRedirectAndWait(GURL("https://redirect.com"), net::HTTP_OK);
  VerifyFollowRedirectParams(0);

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Redirect.Result",
      PrefetchRedirectResult::kFailedInvalidResponseCode, 1);

  ExpectPrefetchFailedBeforeResponseReceived(
      PrefetchStatus::kPrefetchFailedInvalidRedirect);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));

  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.AfterClick.RedirectChainSize", 0);
}

TEST_P(PrefetchServiceTest, PrefetchSameOriginEligibleRedirect) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/referrer"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  VerifyCommonRequestState(GURL("https://example.com"));
  VerifyFollowRedirectParams(0);

  MakeSingleRedirectAndWait(GURL("https://example.com/redirect"));
  VerifyFollowRedirectParams(1);

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Redirect.Result",
      PrefetchRedirectResult::kSuccessRedirectFollowed, 1);

  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 2, 1);
}

// TODO(crbug.com/40265797): This test is testing the current
// functionality, and should be removed while fixing this bug.
TEST_P(PrefetchServiceTest,
       IneligibleSameSiteCrossOriginRequiresProxyRedirect) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/referrer"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  // The request to the same-origin prefetch URL should ignore the proxy
  // requirement, since it only applies to cross-origin prefetches.
  VerifyCommonRequestState(GURL("https://example.com"));
  VerifyFollowRedirectParams(0);

  // Redirect to a same-site cross-origin URL. The proxy requirement should
  // apply to this URL, and result in the redirect being marked as ineligible,
  // because we cannot make same-site cross-origin requests that require the
  // proxy.
  MakeSingleRedirectAndWait(GURL("https://other.example.com/redirect"));
  VerifyFollowRedirectParams(0);

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Redirect.Result",
      PrefetchRedirectResult::kFailedIneligible, 1);

  ExpectPrefetchFailedBeforeResponseReceived(
      PrefetchStatus::kPrefetchFailedIneligibleRedirect);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));
  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.AfterClick.RedirectChainSize", 0);
}

TEST_P(PrefetchServiceTest, RedirectDefaultToIsolatedNetworkContextTransition) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/referrer"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  VerifyCommonRequestState(GURL("https://example.com"));
  VerifyFollowRedirectParams(0);

  MakeSingleRedirectAndWait(GURL("https://redirect.com"));

  // Since the redirect is cross-site compared to the referrer. A new request
  // will be started in an isolated network context, and the redirect will not
  // be followed directly.
  VerifyFollowRedirectParams(0);
  ClearCompletedRequests();
  VerifyCommonRequestState(GURL("https://redirect.com"));

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Redirect.Result",
      PrefetchRedirectResult::kSuccessRedirectFollowed, 1);

  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 2, 1);
}

TEST_P(PrefetchServiceTest,

       RedirectDefaultToIsolatedNetworkContextTransitionWithProxy) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/referrer"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  // The same-origin request should not use the proxy.
  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = false});
  VerifyFollowRedirectParams(0);

  MakeSingleRedirectAndWait(GURL("https://redirect.com"));

  // Since the redirect is cross-site compared to the referrer. A new request
  // will be started in an isolated network context, and the redirect will not
  // be followed directly. The new request should use the proxy.
  VerifyFollowRedirectParams(0);
  ClearCompletedRequests();
  VerifyCommonRequestState(GURL("https://redirect.com"),
                           {.use_prefetch_proxy = true});

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Redirect.Result",
      PrefetchRedirectResult::kSuccessRedirectFollowed, 1);

  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://example.com")));

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 2, 1);
}

TEST_P(PrefetchServiceTest, RedirectIsolatedToDefaultNetworkContextTransition) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/referrer"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(
      GURL("https://other.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  VerifyCommonRequestState(GURL("https://other.com"),
                           {.use_prefetch_proxy = false});
  VerifyFollowRedirectParams(0);

  MakeSingleRedirectAndWait(GURL("https://example.com/redirect"));

  // Since the redirect is same-site compared to the referrer. A new request
  // will be started in the default network context, and the redirect will not
  // be followed directly.
  VerifyFollowRedirectParams(0);
  ClearCompletedRequests();
  VerifyCommonRequestState(GURL("https://example.com/redirect"),
                           {.use_prefetch_proxy = false});

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Redirect.Result",
      PrefetchRedirectResult::kSuccessRedirectFollowed, 1);

  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  NavigateInitiatedByRenderer(GURL("https://other.com"));
  ExpectServingReaderSuccess(GetPrefetchToServe(GURL("https://other.com")));

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 2, 1);
}

TEST_P(PrefetchServiceTest, RedirectNetworkContextTransitionBlockUntilHead) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/referrer"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));

  VerifyCommonRequestState(GURL("https://example.com"));
  VerifyFollowRedirectParams(0);

  NavigateInitiatedByRenderer(GURL("https://example.com"));

  // Request the prefetch from the PrefetchService. The given callback shouldn't
  // be called until after the head is received.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL("https://example.com"), MainDocumentToken());
  EXPECT_FALSE(future.IsReady());

  MakeSingleRedirectAndWait(GURL("https://redirect.com"));

  // Since the redirect is cross-site compared to the referrer. A new request
  // will be started in an isolated network context, and the redirect will not
  // be followed directly.
  VerifyFollowRedirectParams(0);
  ClearCompletedRequests();
  VerifyCommonRequestState(GURL("https://redirect.com"));

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Redirect.Result",
      PrefetchRedirectResult::kSuccessRedirectFollowed, 1);

  // Once the final response to the prefetch is received, then callback given to
  // |GetPrefetchToServe| should be run.
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);
  PrefetchServingHandle serving_handle = future.Take();
  ASSERT_TRUE(serving_handle);

  ExpectPrefetchSuccess(std::size(kHTMLBody),
                        blink::mojom::SpeculationEagerness::kImmediate,
                        /*is_accurate=*/true);
  ExpectServingReaderSuccess(serving_handle);

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 2, 1);
}

TEST_P(PrefetchServiceTest, RedirectInsufficientReferrerPolicy) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://referrer.com"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  blink::mojom::Referrer referrer;
  referrer.url = GURL("https://referrer.com");
  referrer.policy = network::mojom::ReferrerPolicy::kDefault;
  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/true,
                   blink::mojom::SpeculationEagerness::kImmediate),
      /*referrer=*/referrer);

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  // Redirect to a different site. This will check the referrer policy, but
  // since it is not sufficiently strict, the redirect should fail.
  MakeSingleRedirectAndWait(GURL("https://redirect.com"),
                            net::HTTP_PERMANENT_REDIRECT,
                            net::ReferrerPolicy::NEVER_CLEAR);
  VerifyFollowRedirectParams(0);

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Redirect.Result",
      PrefetchRedirectResult::kFailedInsufficientReferrerPolicy, 1);

  ExpectPrefetchFailedBeforeResponseReceived(
      PrefetchStatus::kPrefetchFailedInvalidRedirect);

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com")));

  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.AfterClick.RedirectChainSize", 0);
}

class PrefetchServiceAlwaysBlockUntilHeadTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<
          std::tuple<PrefetchRearchParam, blink::mojom::SpeculationEagerness>> {
 public:
  PrefetchServiceAlwaysBlockUntilHeadTest()
      : WithPrefetchRearchParam(std::get<0>(GetParam())) {}

  const int kPrefetchTimeout = 10000;
  const int kBlockUntilHeadTimeout = 1000;
  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
    // Override `kPrefetchUseContentRefactor`.
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kPrefetchUseContentRefactor,
          {
              {"ineligible_decoy_request_probability", "0"},
              {"prefetch_container_lifetime_s", "-1"},
              {"prefetch_timeout_ms", "10000"},
              // Initialize timeouts > 0ms for testing purposes.
              {"block_until_head_timeout_immediate_prefetch", "1000"},
              {"block_until_head_timeout_eager_prefetch", "1000"},
              {"block_until_head_timeout_moderate_prefetch", "1000"},
              {"block_until_head_timeout_conservative_prefetch", "1000"},
          }}},
        {});
  }

  blink::mojom::SpeculationEagerness GetEagernessParam() {
    return std::get<1>(GetParam());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    ParametrizedTests,
    PrefetchServiceAlwaysBlockUntilHeadTest,
    testing::Combine(
        testing::ValuesIn(PrefetchRearchParam::Params()),
        testing::Values(blink::mojom::SpeculationEagerness::kModerate,
                        blink::mojom::SpeculationEagerness::kConservative)));

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest, BlockUntilHeadReceived) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/true, GetEagernessParam());
  MakePrefetchOnMainFrame(GURL("https://example.com"), prefetch_type);

  VerifyCommonRequestState(
      GURL("https://example.com"),
      {.use_prefetch_proxy = true,
       .expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});

  // Navigate to the URL before the head of the prefetch response is received
  NavigateInitiatedByRenderer(GURL("https://example.com"));

  // Request the prefetch from the PrefetchService. The given callback shouldn't
  // be called until after the head is received.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL("https://example.com"), MainDocumentToken());
  EXPECT_FALSE(future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(500));

  // Sends the head of the prefetch response. This should trigger the above
  // callback.
  SendHeadOfResponseAndWait(net::HTTP_OK, kHTMLMimeType,
                            /*use_prefetch_proxy=*/true,
                            {{"X-Testing", "Hello World"}},
                            std::size(kHTMLBody));
  PrefetchServingHandle serving_handle = future.Take();
  ASSERT_TRUE(serving_handle);

  // Send the body and completion status of the request,
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  // Check the metrics now that the prefetch is complete.
  ExpectPrefetchSuccess(std::size(kHTMLBody), GetEagernessParam(),
                        /*is_accurate=*/true);
  ExpectServingReaderSuccess(serving_handle);

  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      base::Milliseconds(500), 1);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 1);
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest, NVSBlockUntilHeadReceived) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  network::mojom::NoVarySearchPtr no_vary_search_hint =
      network::mojom::NoVarySearch::New();
  no_vary_search_hint->vary_on_key_order = true;
  no_vary_search_hint->search_variance =
      network::mojom::SearchParamsVariance::NewNoVaryParams(
          std::vector<std::string>({"a"}));
  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/true, GetEagernessParam());
  MakePrefetchOnMainFrame(
      GURL("https://example.com/index.html?a=5"), prefetch_type,
      /* referrer */ blink::mojom::Referrer(), std::move(no_vary_search_hint));

  VerifyCommonRequestState(
      GURL("https://example.com/index.html?a=5"),
      {.use_prefetch_proxy = true,
       .expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});

  // Navigate to the URL before the head of the prefetch response is received
  NavigateInitiatedByRenderer(GURL("https://example.com/index.html"));

  // Request the prefetch from the PrefetchService. The given callback shouldn't
  // be called until after the head is received.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL("https://example.com/index.html"),
                     MainDocumentToken());
  EXPECT_FALSE(future.IsReady());
  task_environment()->FastForwardBy(base::Milliseconds(600));

  // Sends the head of the prefetch response. This should trigger the above
  // callback.
  SendHeadOfResponseAndWait(
      net::HTTP_OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/true,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", "params=(\"a\")"}},
      std::size(kHTMLBody));
  PrefetchServingHandle serving_handle = future.Take();
  ASSERT_TRUE(serving_handle);

  // Send the body and completion status of the request,
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  // Check the metrics now that the prefetch is complete.
  ExpectPrefetchSuccess(std::size(kHTMLBody), GetEagernessParam(),
                        /* is_accurate=*/true);
  ExpectServingReaderSuccess(serving_handle);

  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      base::Milliseconds(600), 1);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchPotentialCandidateServingResult."
                    "PerMatchingCandidate.",
                    histogram_suffix}),
      PrefetchPotentialCandidateServingResult::kServed, 1);
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest,
       NVSBlockUntilHeadReceivedNoMatchNoNVSHeader) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  network::mojom::NoVarySearchPtr no_vary_search_hint =
      network::mojom::NoVarySearch::New();
  no_vary_search_hint->vary_on_key_order = true;
  no_vary_search_hint->search_variance =
      network::mojom::SearchParamsVariance::NewNoVaryParams(
          std::vector<std::string>({"a"}));
  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/true, GetEagernessParam());
  MakePrefetchOnMainFrame(
      GURL("https://example.com/index.html?a=5"), prefetch_type,
      /* referrer */ blink::mojom::Referrer(),
      /* no_vary_search_hint */ std::move(no_vary_search_hint));

  VerifyCommonRequestState(
      GURL("https://example.com/index.html?a=5"),
      {.use_prefetch_proxy = true,
       .expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});

  // Navigate to the URL before the head of the prefetch response is received
  NavigateInitiatedByRenderer(GURL("https://example.com/index.html"));

  // Request the prefetch from the PrefetchService. The given callback shouldn't
  // be called until after the head is received.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL("https://example.com/index.html"),
                     MainDocumentToken());
  EXPECT_FALSE(future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(700));

  // Sends the head of the prefetch response. This should trigger the above
  // callback with a nullptr argument.
  SendHeadOfResponseAndWait(net::HTTP_OK, kHTMLMimeType,
                            /*use_prefetch_proxy=*/true,
                            {{"X-Testing", "Hello World"}},
                            std::size(kHTMLBody));
  PrefetchServingHandle serving_handle = future.Take();
  ASSERT_FALSE(serving_handle);

  // Send the body and completion status of the request,
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  // Check the metrics now that the prefetch is complete.
  ExpectPrefetchSuccess(std::size(kHTMLBody), GetEagernessParam());

  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Milliseconds(700), 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchPotentialCandidateServingResult."
                    "PerMatchingCandidate.",
                    histogram_suffix}),
      PrefetchPotentialCandidateServingResult::
          kNotServedDeterminedNVSHeaderMismatch,
      1);
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest,
       NVSBlockUntilHeadReceivedNoMatchByNVSHeader) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  network::mojom::NoVarySearchPtr no_vary_search_hint =
      network::mojom::NoVarySearch::New();
  no_vary_search_hint->vary_on_key_order = true;
  no_vary_search_hint->search_variance =
      network::mojom::SearchParamsVariance::NewNoVaryParams(
          std::vector<std::string>({"a"}));
  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/true, GetEagernessParam());
  MakePrefetchOnMainFrame(
      GURL("https://example.com/index.html?a=5"), prefetch_type,
      /* referrer */ blink::mojom::Referrer(),
      /* no_vary_search_hint */ std::move(no_vary_search_hint));

  VerifyCommonRequestState(
      GURL("https://example.com/index.html?a=5"),
      {.use_prefetch_proxy = true,
       .expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});

  // Navigate to the URL before the head of the prefetch response is received
  NavigateInitiatedByRenderer(GURL("https://example.com/index.html"));

  // Request the prefetch from the PrefetchService. The given callback shouldn't
  // be called until after the head is received.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL("https://example.com/index.html"),
                     MainDocumentToken());
  EXPECT_FALSE(future.IsReady());

  task_environment()->FastForwardBy(
      base::Milliseconds(kAddedToURLRequestStartLatency + kHeaderLatency));

  // Sends the head of the prefetch response. This should trigger the above
  // callback with a nullptr argument.
  SendHeadOfResponseAndWait(
      net::HTTP_OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/true,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", "params=(\"b\")"}},
      std::size(kHTMLBody));
  PrefetchServingHandle serving_handle = future.Take();
  ASSERT_FALSE(serving_handle);

  // Send the body and completion status of the request,
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  // Check the metrics now that the prefetch is complete.
  ExpectPrefetchSuccess(std::size(kHTMLBody), GetEagernessParam());

  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Milliseconds(kAddedToURLRequestStartLatency + kHeaderLatency), 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchPotentialCandidateServingResult."
                    "PerMatchingCandidate.",
                    histogram_suffix}),
      PrefetchPotentialCandidateServingResult::
          kNotServedDeterminedNVSHeaderMismatch,
      1);
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest,
       FailedCookiesChangedWhileBlockUntilHead) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/true, GetEagernessParam());
  MakePrefetchOnMainFrame(GURL("https://example.com"), prefetch_type);

  VerifyCommonRequestState(
      GURL("https://example.com"),
      {.use_prefetch_proxy = true,
       .expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});

  // Navigate to the URL before the head of the prefetch response is received
  NavigateInitiatedByRenderer(GURL("https://example.com"));

  // Request the prefetch from the PrefetchService. The given callback shouldn't
  // be called until after the head is received.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL("https://example.com"), MainDocumentToken());
  EXPECT_FALSE(future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(800));

  // Adding a cookie after while blocking until the head is received will cause
  // it to fail.
  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));
  task_environment()->RunUntilIdle();

  // Sends the head of the prefetch response. This should trigger the above
  // callback.
  SendHeadOfResponseAndWait(net::HTTP_OK, kHTMLMimeType,
                            /*use_prefetch_proxy=*/true,
                            {{"X-Testing", "Hello World"}},
                            std::size(kHTMLBody));
  PrefetchServingHandle serving_handle = future.Take();
  EXPECT_FALSE(serving_handle);

  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteRecorded(/*body_length=*/std::nullopt,
                                 net::ERR_ABORTED);

  ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kFailure,
                        .failure = ToPreloadingFailureReason(
                            PrefetchStatus::kPrefetchNotUsedCookiesChanged),
                        .is_accurate = true,
                        .eagerness = GetEagernessParam()});

  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Milliseconds(800), 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchPotentialCandidateServingResult."
                    "PerMatchingCandidate.",
                    histogram_suffix}),
      PrefetchPotentialCandidateServingResult::kNotServedCookiesChanged, 1);
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest,
       FailedTimeoutWhileBlockUntilHead) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  PrefetchType prefetch_type(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true, GetEagernessParam());
  MakePrefetchOnMainFrame(GURL("https://example.com"), prefetch_type);

  VerifyCommonRequestState(
      GURL("https://example.com"),
      {.use_prefetch_proxy = true,
       .expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});

  // Navigate to the URL before the head of the prefetch response is received
  NavigateInitiatedByRenderer(GURL("https://example.com"));

  // Request the prefetch from the PrefetchService. The given callback shouldn't
  // be called until after the head is received.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL("https://example.com"), MainDocumentToken());
  EXPECT_FALSE(future.IsReady());

  // If the prefetch times out while PrefetchService is blocking until head,
  // then it should unblock without setting serving_handle.
  task_environment()->FastForwardBy(base::Milliseconds(kPrefetchTimeout));
  PrefetchServingHandle serving_handle = future.Take();
  EXPECT_FALSE(serving_handle);

  ExpectPrefetchFailedNetError(net::ERR_TIMED_OUT, GetEagernessParam(),
                               /*is_accurate_triggering=*/true);

  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Milliseconds(kBlockUntilHeadTimeout), 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchPotentialCandidateServingResult."
                    "PerMatchingCandidate.",
                    histogram_suffix}),
      PrefetchPotentialCandidateServingResult::kNotServedBlockUntilHeadTimeout,
      1);
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest,
       FailedTimeoutWhileBlockUntilHeadForOlderNavigation) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false, GetEagernessParam());
  MakePrefetchOnMainFrame(GURL("https://example.com"), prefetch_type);

  VerifyCommonRequestState(
      GURL("https://example.com"),
      {.expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});

  // The first navigation is started and then gone before the head of the
  // prefetch response is received. The given callback shouldn't be called (and
  // the metrics shouldn't be recorded) because the navigation is gone before
  // the request is unblocked.
  NavigateInitiatedByRenderer(GURL("https://example.com"));
  base::test::TestFuture<PrefetchServingHandle> first_future;
  GetPrefetchToServe(first_future, GURL("https://example.com"),
                     MainDocumentToken());
  EXPECT_FALSE(first_future.IsReady());

  // The second navigation is started before the head of the prefetch response
  // is received.
  NavigateInitiatedByRenderer(GURL("https://example.com"));
  base::test::TestFuture<PrefetchServingHandle> second_future;
  GetPrefetchToServe(second_future, GURL("https://example.com"),
                     MainDocumentToken());
  EXPECT_FALSE(second_future.IsReady());

  // The prefetch times out while PrefetchService is blocking until head.
  // This should unblock the request after `kBlockUntilHeadTimeout` msec without
  // setting serving_handle.
  task_environment()->FastForwardBy(base::Milliseconds(kPrefetchTimeout));

  EXPECT_TRUE(first_future.IsReady());
  EXPECT_TRUE(second_future.IsReady());
  PrefetchServingHandle serving_handle = second_future.Take();
  EXPECT_FALSE(serving_handle);
  ExpectPrefetchFailedNetError(net::ERR_TIMED_OUT, GetEagernessParam(),
                               /*is_accurate_triggering=*/true);

  // The metrics are recorded for the first and the second navigation, as the
  // PrefetchContainers were initially considered as a candidate at the time of
  // navigation start but decided not to be used later (after
  // `kBlockUntilHeadTimeout` msec) due to timeout.
  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Milliseconds(kBlockUntilHeadTimeout), 2);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 2);

  // The third navigation is started after the PrefetchContainer became not
  // servable.
  NavigateInitiatedByRenderer(GURL("https://example.com"));
  base::test::TestFuture<PrefetchServingHandle> third_future;
  GetPrefetchToServe(third_future, GURL("https://example.com"),
                     MainDocumentToken());
  serving_handle = third_future.Take();
  EXPECT_FALSE(serving_handle);

  // The metric should not be recorded for the third navigation, because the
  // PrefetchContainer was not servable when the third navigation starts and
  // thus shouldn't be considered as a candidate in the first place.
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Milliseconds(kBlockUntilHeadTimeout), 2);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 2);
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest,
       FailedNetErrorWhileBlockUntilHead) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false, GetEagernessParam());
  MakePrefetchOnMainFrame(GURL("https://example.com"), prefetch_type);

  VerifyCommonRequestState(
      GURL("https://example.com"),
      {.expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});

  // Navigate to the URL before the head of the prefetch response is received
  NavigateInitiatedByRenderer(GURL("https://example.com"));

  // Request the prefetch from the PrefetchService. The given callback shouldn't
  // be called until after the head is received.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL("https://example.com"), MainDocumentToken());
  EXPECT_FALSE(future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(300));

  // If the prefetch encounters a net error while PrefetchService is blocking
  // until head, then it should unblock without setting
  // serving_handle.
  CompleteResponseAndWait(net::ERR_ACCESS_DENIED, 0);
  PrefetchServingHandle serving_handle = future.Take();
  EXPECT_FALSE(serving_handle);

  ExpectPrefetchFailedNetError(net::ERR_ACCESS_DENIED, GetEagernessParam(),
                               /*is_accurate_triggering=*/true);

  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Milliseconds(300), 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchPotentialCandidateServingResult."
                    "PerMatchingCandidate.",
                    histogram_suffix}),
      PrefetchPotentialCandidateServingResult::kNotServedLoadFailed, 1);
}

// TODO(crbug.com/40064525): For NVSBlockUntilHeadReceivedOneMatchOneTimeout,
// FailedCookiesChangedAfterPrefetchStartedTimedoutNVSHintPrefetch,
// FailedCookiesChangedAfterPrefetchStartedNVSHintPrefetch and
// NVSBlockUntilHeadReceivedMultipleMatchesByNVSHint, consider only keeping one
// of them and removing the remaining, as they almost test the same logic.
TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest,
       NVSBlockUntilHeadReceivedOneMatchOneTimeout) {
  // The scenario is:
  // * Prefetch https://example.com/index.html?a=5 with NVS hint to
  //   ignore "a" and send request.
  // * Queue a prefetch for https://example.com/index.html?b=3 with NVS hint to
  //   match but send no request.
  // * Navigate to https://example.com/index.html.
  // * Receive a response for the first prefetch containing NVS header
  //   equivalent to the NVS hint.
  // * Expect https://example.com/index.html?a=5 to be served.
  const std::string kTestUrl = "https://example.com/index.html";

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false, GetEagernessParam());

  {
    network::mojom::NoVarySearchPtr no_vary_search_hint =
        network::mojom::NoVarySearch::New();
    no_vary_search_hint->vary_on_key_order = true;
    no_vary_search_hint->search_variance =
        network::mojom::SearchParamsVariance::NewNoVaryParams(
            std::vector<std::string>({"a"}));
    MakePrefetchOnMainFrame(
        GURL(kTestUrl + "?a=5"), prefetch_type,
        /* referrer */ blink::mojom::Referrer(),
        /* no_vary_search_hint */ std::move(no_vary_search_hint));

    VerifyCommonRequestState(GURL(kTestUrl + "?a=5"),
                             {.expected_priority = ExpectedPriorityForEagerness(
                                  GetEagernessParam())});
  }
  {
    network::mojom::NoVarySearchPtr no_vary_search_hint =
        network::mojom::NoVarySearch::New();
    no_vary_search_hint->vary_on_key_order = true;
    no_vary_search_hint->search_variance =
        network::mojom::SearchParamsVariance::NewNoVaryParams(
            std::vector<std::string>({"b"}));
    MakePrefetchOnMainFrame(
        GURL(kTestUrl + "?b=3"), prefetch_type,
        /* referrer */ blink::mojom::Referrer(),
        /* no_vary_search_hint */ std::move(no_vary_search_hint));

    VerifyPrefetchAttemptIsPending(GURL(kTestUrl + "?b=3"));
  }
  // Navigate to the URL before the head of the prefetch response is received
  NavigateInitiatedByRenderer(GURL(kTestUrl));

  // Request the prefetch from the PrefetchService. `future` should be blocked
  // until after the head is received.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL(kTestUrl), MainDocumentToken());

  task_environment()->FastForwardBy(
      base::Milliseconds(kAddedToURLRequestStartLatency + kHeaderLatency));
  EXPECT_FALSE(future.IsReady());

  // Sends the head of the prefetch response. This should unblock `future`.
  SendHeadOfResponseAndWait(
      net::HTTP_OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", "params=(\"a\")"}},
      std::size(kHTMLBody));

  PrefetchServingHandle serving_handle = future.Take();
  ASSERT_TRUE(serving_handle);
  EXPECT_EQ(serving_handle.GetPrefetchContainer()->GetURL(),
            GURL(kTestUrl + "?a=5"));

  // Send the body and completion status of the request,
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  // Check the metrics now that the prefetch is complete.
  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteRecorded(std::size(kHTMLBody));

  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      base::Milliseconds(kAddedToURLRequestStartLatency + kHeaderLatency), 1);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 1);
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest,

       FailedCookiesChangedAfterPrefetchStartedTimedoutNVSHintPrefetch) {
  // The scenario is:
  // * Prefetch https://example.com/index.html.
  // * Queue a prefetch for https://example.com/index.html?a=1 with NVS hint to
  //   match but send no head/body.
  // * Change the cookies.
  // * Navigate to https://example.com/index.html.
  // * Expect no prefetch to be served.
  const std::string kTestUrl = "https://example.com/index.html";

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(
      GURL(kTestUrl),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false, GetEagernessParam()));
  VerifyCommonRequestState(
      GURL(kTestUrl),
      {.expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  {
    network::mojom::NoVarySearchPtr no_vary_search_hint =
        network::mojom::NoVarySearch::New();
    no_vary_search_hint->vary_on_key_order = true;
    no_vary_search_hint->search_variance =
        network::mojom::SearchParamsVariance::NewNoVaryParams(
            std::vector<std::string>({"a"}));
    MakePrefetchOnMainFrame(
        GURL(kTestUrl + "?a=1"),
        PrefetchType(PreloadingTriggerType::kSpeculationRule,
                     /*use_prefetch_proxy=*/false, GetEagernessParam()),
        /* referrer */ blink::mojom::Referrer(),
        /* no_vary_search_hint */ std::move(no_vary_search_hint));
    VerifyCommonRequestStateByUrl(
        GURL(kTestUrl + "?a=1"),
        {.expected_priority =
             ExpectedPriorityForEagerness(GetEagernessParam())});
  }

  // Adding a cookie after the prefetch has started will cause it to fail when
  // being served.
  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));
  task_environment()->RunUntilIdle();

  NavigateInitiatedByRenderer(GURL(kTestUrl));

  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteRecorded(std::size(kHTMLBody));


  // Request the prefetch from the PrefetchService. Since both prefetch
  // candidates are not eligible serving_handle will be falsy.
  EXPECT_FALSE(GetPrefetchToServe(GURL("https://example.com/index.html")));
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest,

       FailedCookiesChangedAfterPrefetchStartedNVSHintPrefetch) {
  // The scenario is:
  // * Start prefetching https://example.com/index.html but send no head/body.
  // * Queue a prefetch for https://example.com/index.html?a=1 with NVS hint to
  //   match but send no head/body.
  // * Change the cookies.
  // * Navigate to https://example.com/index.html.
  // * Send head/body for https://example.com/index.html.
  // * Verify that the navigation is not waiting anymore on
  //   https://example.com/index.html?a=1 head.
  // * Expect no prefetch to be served.
  const std::string kTestUrl = "https://example.com/index.html";

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  MakePrefetchOnMainFrame(
      GURL(kTestUrl),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false, GetEagernessParam()));
  VerifyCommonRequestState(
      GURL(kTestUrl),
      {.expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});
  {
    network::mojom::NoVarySearchPtr no_vary_search_hint =
        network::mojom::NoVarySearch::New();
    no_vary_search_hint->vary_on_key_order = true;
    no_vary_search_hint->search_variance =
        network::mojom::SearchParamsVariance::NewNoVaryParams(
            std::vector<std::string>({"a"}));
    GURL url_2{kTestUrl + "?a=1"};
    MakePrefetchOnMainFrame(
        url_2,
        PrefetchType(PreloadingTriggerType::kSpeculationRule,
                     /*use_prefetch_proxy=*/false, GetEagernessParam()),
        /* referrer */ blink::mojom::Referrer(),
        /* no_vary_search_hint */ std::move(no_vary_search_hint));
    VerifyPrefetchAttemptIsPending(url_2);
  }

  // Adding a cookie after the prefetch has started will cause it to fail when
  // being served.
  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));
  task_environment()->RunUntilIdle();

  NavigateInitiatedByRenderer(GURL(kTestUrl));

  // Request the prefetch from the PrefetchService.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL(kTestUrl), MainDocumentToken());
  EXPECT_FALSE(future.IsReady());
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(future.IsReady());

  // Sends the head of the prefetch response. This should not trigger the above
  // callback.
  SendHeadOfResponseAndWait(
      net::HTTP_OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", "params=(\"e\")"}},
      std::size(kHTMLBody));

  EXPECT_TRUE(future.IsReady());
  PrefetchServingHandle serving_handle = future.Take();
  // Both prefetch candidates are not eligible.
  EXPECT_FALSE(serving_handle);

  // Send the body and completion status of the request,
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  ExpectPrefetchResponseReceivedRecorded();
  // We cancel the streaming of this prefetch because we know we cannot use it.
  ExpectPrefetchCompleteRecorded(/*body_length=*/std::nullopt,
                                 net::ERR_ABORTED);


  // Serving page metrics prefetch_header_latency is logged at response
  // complete. While we cancel streaming the response, `prefetch_header_latency`
  // is recorded because the cancellation is implemented as an aborted
  // completion.
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest,

       NVSBlockUntilHeadReceivedMultipleMatchesByNVSHint) {
  // The scenario is:
  // * Prefetch https://example.com/index.html?a=5 with NVS hint to ignore "a"
  //   but mismatched NVS header and send head/body.
  // * Queue a prefetch for https://example.com/index.html?b=3 with NVS hint/NVS
  //   header to ignore "b" and send head/body.
  // * Navigate to https://example.com/index.html.
  // * Make sure to receive ?a=5 prefetch before ?b=3.
  // * Expect https://example.com/index.html?b=3 not to be served, because it
  //   cannot improve the performance (even worse, it would block the real
  //   navigation).
  const std::string kTestUrl = "https://example.com/index.html";

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false, GetEagernessParam());

  {
    network::mojom::NoVarySearchPtr no_vary_search_hint =
        network::mojom::NoVarySearch::New();
    no_vary_search_hint->vary_on_key_order = true;
    no_vary_search_hint->search_variance =
        network::mojom::SearchParamsVariance::NewNoVaryParams(
            std::vector<std::string>({"a"}));
    GURL not_matched_url = GURL(kTestUrl + "?a=5");
    MakePrefetchOnMainFrame(
        not_matched_url, prefetch_type,
        /* referrer */ blink::mojom::Referrer(),
        /* no_vary_search_hint */ std::move(no_vary_search_hint));

    VerifyCommonRequestState(not_matched_url,
                             {.expected_priority = ExpectedPriorityForEagerness(
                                  GetEagernessParam())});
  }
  {
    network::mojom::NoVarySearchPtr no_vary_search_hint =
        network::mojom::NoVarySearch::New();
    no_vary_search_hint->vary_on_key_order = true;
    no_vary_search_hint->search_variance =
        network::mojom::SearchParamsVariance::NewNoVaryParams(
            std::vector<std::string>({"b"}));
    GURL matched_url = GURL(kTestUrl + "?b=3");
    MakePrefetchOnMainFrame(
        matched_url, prefetch_type,
        /* referrer */ blink::mojom::Referrer(),
        /* no_vary_search_hint */ std::move(no_vary_search_hint));
    VerifyPrefetchAttemptIsPending(matched_url);
  }
  // Navigate to the URL before the head of the prefetch response is received
  NavigateInitiatedByRenderer(GURL(kTestUrl));

  // Request the prefetch from the PrefetchService. The given callback shouldn't
  // be called until after the head is received.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL(kTestUrl), MainDocumentToken());
  EXPECT_FALSE(future.IsReady());
  task_environment()->RunUntilIdle();
  // Sends the head of the prefetch response. This should not trigger the above
  // callback.
  SendHeadOfResponseAndWait(
      net::HTTP_OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", "params=(\"e\")"}},
      std::size(kHTMLBody));

  // The second should not be used for a real navigation. The rationale is that:
  // if a prefetch request has not started before a real navigation starts, then
  // it cannot help improve the performance, and in the worst case it would
  // block the real navigation.
  EXPECT_TRUE(future.IsReady());
  PrefetchServingHandle serving_handle = future.Take();
  ASSERT_FALSE(serving_handle);

  // Send the body and completion status of the request,
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  SendHeadOfResponseForUrlAndWait(
      GURL(kTestUrl + "?b=3"), net::HTTP_OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", "params=(\"b\")"}},
      std::size(kHTMLBody));
  // Check the metrics now that the prefetch is complete.

  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Milliseconds(0), 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 1);
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest, BlockUntilHeadTimedout) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/true, GetEagernessParam());

  MakePrefetchOnMainFrame(GURL("https://example.com"), prefetch_type);

  VerifyCommonRequestState(
      GURL("https://example.com"),
      {.use_prefetch_proxy = true,
       .expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});

  // Navigate to the URL before the head of the prefetch response is received
  NavigateInitiatedByRenderer(GURL("https://example.com"));

  // Request the prefetch from the PrefetchService. The given callback should be
  // triggered once the timeout is exceeded.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL("https://example.com"), MainDocumentToken());
  EXPECT_FALSE(future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(1000));
  PrefetchServingHandle serving_handle = future.Take();
  EXPECT_FALSE(serving_handle);

  // If the prefetch is received after the block until head has timed out, it
  // will not be used.
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  // Check the metrics now that the prefetch is complete.
  ExpectPrefetchSuccess(std::size(kHTMLBody), GetEagernessParam(),
                        /*is_accurate=*/true);
  EXPECT_FALSE(serving_handle);

  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Milliseconds(1000), 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchPotentialCandidateServingResult."
                    "PerMatchingCandidate.",
                    histogram_suffix}),
      PrefetchPotentialCandidateServingResult::kNotServedBlockUntilHeadTimeout,
      1);
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest, HeadReceivedBeforeTimeout) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/true, GetEagernessParam());
  MakePrefetchOnMainFrame(GURL("https://example.com"), prefetch_type);

  VerifyCommonRequestState(
      GURL("https://example.com"),
      {.use_prefetch_proxy = true,
       .expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});

  // Navigate to the URL before the head of the prefetch response is received
  NavigateInitiatedByRenderer(GURL("https://example.com"));

  // Request the prefetch from the PrefetchService. The given callback should be
  // triggered once the timeout is exceeded.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL("https://example.com"), MainDocumentToken());
  EXPECT_FALSE(future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(1000));
  PrefetchServingHandle serving_handle = future.Take();
  EXPECT_FALSE(serving_handle);

  // If the prefetch is received after the block until head has timed out, it
  // will not be used.
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  // Check the metrics now that the prefetch is complete.
  ExpectPrefetchSuccess(std::size(kHTMLBody), GetEagernessParam(),
                        /*is_accurate=*/true);
  EXPECT_FALSE(serving_handle);

  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Milliseconds(1000), 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 1);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchPotentialCandidateServingResult."
                    "PerMatchingCandidate.",
                    histogram_suffix}),
      PrefetchPotentialCandidateServingResult::kNotServedBlockUntilHeadTimeout,
      1);
}

TEST_P(PrefetchServiceAlwaysBlockUntilHeadTest, MultipleGetPrefetchToServe) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type =
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/true, GetEagernessParam());
  MakePrefetchOnMainFrame(GURL("https://example.com"), prefetch_type);

  VerifyCommonRequestState(
      GURL("https://example.com"),
      {.use_prefetch_proxy = true,
       .expected_priority = ExpectedPriorityForEagerness(GetEagernessParam())});

  // Navigate to the URL before the head of the prefetch response is received
  NavigateInitiatedByRenderer(GURL("https://example.com"));
  // Request the prefetch from the PrefetchService. The same prefetch will be
  // requested again, so this callback will not be called.
  base::test::TestFuture<PrefetchServingHandle> first_future;
  GetPrefetchToServe(first_future, GURL("https://example.com"),
                     MainDocumentToken());

  NavigateInitiatedByRenderer(GURL("https://example.com"));
  // Request the prefetch from the PrefetchService a second time. This
  // callback should be triggered once the timeout is exceeded.
  base::test::TestFuture<PrefetchServingHandle> second_future;
  GetPrefetchToServe(second_future, GURL("https://example.com"),
                     MainDocumentToken());
  EXPECT_FALSE(second_future.IsReady());
  task_environment()->FastForwardBy(base::Milliseconds(1000));
  EXPECT_TRUE(first_future.IsReady());
  EXPECT_TRUE(second_future.IsReady());
  PrefetchServingHandle serving_handle = second_future.Take();
  EXPECT_FALSE(serving_handle);

  // If the prefetch is received after the block until head has timed out, it
  // will not be used.
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  // Check the metrics now that the prefetch is complete.
  ExpectPrefetchSuccess(std::size(kHTMLBody), GetEagernessParam(),
                        /*is_accurate=*/true);

  std::string histogram_suffix =
      GetMetricsSuffixTriggerTypeAndEagerness(prefetch_type, std::nullopt);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           histogram_suffix}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Milliseconds(1000), 2);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           histogram_suffix}),
      true, 2);
}

class PrefetchServiceDisableBlockUntilHeadTimeoutTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<PrefetchRearchParam> {
 public:
  PrefetchServiceDisableBlockUntilHeadTimeoutTest()
      : WithPrefetchRearchParam(GetParam()) {}

  static constexpr int kBlockUntilHeadTimeout = 1000;

  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
    // Override `kPrefetchUseContentRefactor`.
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kPrefetchUseContentRefactor,
          {
              {"ineligible_decoy_request_probability", "0"},
              {"prefetch_container_lifetime_s", "-1"},
              {"prefetch_timeout_ms", "10000"},
              // Initialize > 0ms timeouts for testing purposes.
              {"block_until_head_timeout_embedder_prefetch",
               base::NumberToString(kBlockUntilHeadTimeout)},
          }}},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(ParametrizedTests,
                         PrefetchServiceDisableBlockUntilHeadTimeoutTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

// Tests that the default `BlockUntilHeadTimeout` is used if
// `should_disable_block_until_head_timeout` is false.
TEST_P(PrefetchServiceDisableBlockUntilHeadTimeoutTest,
       DisableBlockUntilHeadTimeoutFalse) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  // Set `should_disable_block_until_head_timeout` to false.
  std::unique_ptr<content::PrefetchHandle> handle =
      MakePrefetchFromBrowserContext(
          GURL("https://example.com"),
          /*no_vary_search_data=*/std::nullopt, /*additional_headers=*/{},
          /*request_status_listener=*/nullptr,
          base::Seconds(/* 10 minutes */ 60 * 10),
          /*should_disable_block_until_head_timeout=*/false);
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForBrowserContextPrefetch(
      GURL("https://example.com"), {.use_prefetch_proxy = false});

  // Simulate a navigation. The prefetch should not be served after a timeout.
  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com"),
                               /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());
  task_environment()->FastForwardBy(base::Milliseconds(kBlockUntilHeadTimeout));
  EXPECT_TRUE(navigation_result->serving_handle_future.IsReady());
  EXPECT_FALSE(navigation_result->serving_handle_future.Take());

  auto metrics_suffix = GetMetricsSuffixTriggerTypeAndEagerness(
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      test::kPreloadingEmbedderHistogramSuffixForTesting);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           metrics_suffix}),
      true, 1);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           metrics_suffix}),
      base::Milliseconds(kBlockUntilHeadTimeout), 1);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           metrics_suffix}),
      0);
}

// Tests that the default `BlockUntilHeadTimeout` is ignored if
// `should_disable_block_until_head_timeout` is true.
TEST_P(PrefetchServiceDisableBlockUntilHeadTimeoutTest,
       DisableBlockUntilHeadTimeoutTrue) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  // Set `should_disable_block_until_head_timeout` to true.
  std::unique_ptr<content::PrefetchHandle> handle =
      MakePrefetchFromBrowserContext(
          GURL("https://example.com"),
          /*no_vary_search_data=*/std::nullopt, /*additional_headers=*/{},
          /*request_status_listener=*/nullptr,
          base::Seconds(/* 10 minutes */ 60 * 10),
          /*should_disable_block_until_head_timeout=*/true);
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForBrowserContextPrefetch(
      GURL("https://example.com"), {.use_prefetch_proxy = false});

  // Simulate a navigation. The prefetch still blocks the navigation, after the
  // default timeout/
  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com"),
                               /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());
  task_environment()->FastForwardBy(base::Milliseconds(kBlockUntilHeadTimeout));
  EXPECT_FALSE(navigation_result->serving_handle_future.IsReady());

  // It is eventually served after creating a response head.
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);
  EXPECT_TRUE(navigation_result->serving_handle_future.IsReady());
  EXPECT_TRUE(navigation_result->serving_handle_future.Take());

  auto metrics_suffix = GetMetricsSuffixTriggerTypeAndEagerness(
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      test::kPreloadingEmbedderHistogramSuffixForTesting);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate.",
           metrics_suffix}),
      true, 1);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served.",
           metrics_suffix}),
      base::Milliseconds(kBlockUntilHeadTimeout), 1);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           metrics_suffix}),
      0);
}

// Test suite for a prefetch ahead of an imminent navigation, i.e.
// `PrefetchRequest::is_ahead_of_imminent_navigation()`.
class PrefetchServiceAheadOfImminentNavigationTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<PrefetchRearchParam> {
 public:
  PrefetchServiceAheadOfImminentNavigationTest()
      : WithPrefetchRearchParam(GetParam()) {}

  static constexpr int kBlockUntilHeadTimeout = 1000;
  static constexpr int kPrefetchTimeout = 10000;

  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
    // Override `kPrefetchUseContentRefactor`.
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kPrefetchUseContentRefactor,
          {
              {"ineligible_decoy_request_probability", "0"},
              {"prefetch_container_lifetime_s", "-1"},
              {"prefetch_timeout_ms", base::NumberToString(kPrefetchTimeout)},
              // Initialize > 0ms timeouts for testing purposes.
              {"block_until_head_timeout_embedder_prefetch",
               base::NumberToString(kBlockUntilHeadTimeout)},
          }},
         {features::kPrefetchAheadOfImminentNavigation,
          {
              {"force_wait_no_vary_search_header_policy", "UseIfNoHint"},
          }}},
        {});
  }

  void EnableShouldBypassDataPipeTee() {
    bypass_feature_list_.InitAndEnableFeatureWithParameters(
        features::kPrefetchAheadOfImminentNavigation,
        {
            {"force_wait_no_vary_search_header_policy", "UseIfNoHint"},
            {"should_bypass_data_pipe_tee", "true"},
        });
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::ScopedFeatureList bypass_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(,
                         PrefetchServiceAheadOfImminentNavigationTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

// Tests that a prefetch ahead of an imminent navigation is matched by the
// No-Vary-Search header even if no hint is given, and that the navigation is
// blocked until the head is received without the block-until-head timeout.
//
// Scenario: An embedder starts a prefetch of "?a=1" without a No-Vary-Search
// hint. Then a navigation to the URL without the query starts before the head
// is received. It keeps blocked beyond the block-until-head timeout, and is
// eventually served once the head with the No-Vary-Search header arrives.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       ForceWaitNoVarySearchHeader) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      GURL("https://example.com/?a=1"),
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true);
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForWebContentsPrefetch(
      GURL("https://example.com/?a=1"), {.use_prefetch_proxy = false});

  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com/"),
                               /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(kBlockUntilHeadTimeout));
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  MakeResponseAndWait(
      net::HTTP_OK, net::OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", R"(params=("a"))"}},
      kHTMLBody);

  ASSERT_TRUE(navigation_result->serving_handle_future.IsReady());
  PrefetchServingHandle serving_handle =
      navigation_result->serving_handle_future.Take();
  ExpectServingReaderSuccess(serving_handle);
  EXPECT_EQ(serving_handle.GetPrefetchContainer()->GetURL(),
            GURL("https://example.com/?a=1"));
}

// Tests that a prefetch that is not ahead of an imminent navigation is not
// matched without a No-Vary-Search hint, i.e. the behavior is unchanged.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       NotAheadOfImminentNavigationIsNotAffected) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      GURL("https://example.com/?a=1"),
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/false);
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForWebContentsPrefetch(
      GURL("https://example.com/?a=1"), {.use_prefetch_proxy = false});

  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com/"),
                               /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();

  ASSERT_TRUE(navigation_result->serving_handle_future.IsReady());
  EXPECT_FALSE(navigation_result->serving_handle_future.Take());
}

// Tests that a blocked navigation unblocks and falls back to network when the
// response head arrives without a matching No-Vary-Search header.
//
// Scenario: An embedder starts a prefetch of "?a=1" with
// `is_ahead_of_imminent_navigation` true and without a No-Vary-Search hint. A
// navigation to the URL without the query starts and is blocked beyond the
// block-until-head timeout. When the response head arrives with a non-matching
// `No-Vary-Search: params=("b")` header, the navigation unblocks and falls back
// to network instead of hanging.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       ForceWaitNoVarySearchHeader_MismatchUnblocks) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      GURL("https://example.com/?a=1"),
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true);
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForWebContentsPrefetch(
      GURL("https://example.com/?a=1"), {.use_prefetch_proxy = false});

  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com/"),
                               /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(kBlockUntilHeadTimeout));
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  MakeResponseAndWait(
      net::HTTP_OK, net::OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", R"(params=("b"))"}},
      kHTMLBody);

  ASSERT_TRUE(navigation_result->serving_handle_future.IsReady());
  EXPECT_FALSE(navigation_result->serving_handle_future.Take());
}

// Tests that `UseIfNoHint` policy does not force-wait when a non-matching
// No-Vary-Search hint is present on the request.
//
// Scenario: Under the default `UseIfNoHint` policy, an embedder starts a
// prefetch of "?a=1" with a non-matching hint `params=("b")` and
// `is_ahead_of_imminent_navigation` true. A navigation to the URL without the
// query does not wait for the response head and immediately falls back to
// network.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       UseIfNoHintPolicy_NonMatchingHintDoesNotWait) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      GURL("https://example.com/?a=1"),
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true,
      net::HttpNoVarySearchData::CreateFromNoVaryParams({"b"}, false));
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForWebContentsPrefetch(
      GURL("https://example.com/?a=1"), {.use_prefetch_proxy = false});

  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com/"),
                               /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();

  ASSERT_TRUE(navigation_result->serving_handle_future.IsReady());
  EXPECT_FALSE(navigation_result->serving_handle_future.Take());
}

// Tests that `AlwaysUse` policy ignores a non-matching No-Vary-Search hint on
// the request and force-waits for the response head's No-Vary-Search header.
//
// Scenario: Under the `AlwaysUse` policy, an embedder starts a prefetch of
// "?a=1" with a non-matching hint `params=("b")` and
// `is_ahead_of_imminent_navigation` true. A navigation to the URL without the
// query ignores the hint and blocks beyond the block-until-head timeout. When
// the response head arrives with `No-Vary-Search: params=("a")`, the prefetch
// is served.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       AlwaysUsePolicy_IgnoresNonMatchingHintAndWaitsForHeader) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      features::kPrefetchAheadOfImminentNavigation,
      {{"force_wait_no_vary_search_header_policy", "AlwaysUse"}});

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      GURL("https://example.com/?a=1"),
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true,
      net::HttpNoVarySearchData::CreateFromNoVaryParams({"b"}, false));
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForWebContentsPrefetch(
      GURL("https://example.com/?a=1"), {.use_prefetch_proxy = false});

  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com/"),
                               /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(kBlockUntilHeadTimeout));
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  MakeResponseAndWait(
      net::HTTP_OK, net::OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", R"(params=("a"))"}},
      kHTMLBody);

  ASSERT_TRUE(navigation_result->serving_handle_future.IsReady());
  PrefetchServingHandle serving_handle =
      navigation_result->serving_handle_future.Take();
  ExpectServingReaderSuccess(serving_handle);
  EXPECT_EQ(serving_handle.GetPrefetchContainer()->GetURL(),
            GURL("https://example.com/?a=1"));
}

// Tests that setting `use_block_until_head_timeout` to true re-enables the
// block-until-head timeout for a prefetch ahead of an imminent navigation.
//
// Scenario: With `use_block_until_head_timeout` set to true, an embedder starts
// a prefetch of "?a=1" with `is_ahead_of_imminent_navigation` true. A
// navigation to the URL without the query starts and is blocked, then times out
// after `kBlockUntilHeadTimeout` and falls back to network.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       UseBlockUntilHeadTimeout_TimesOut) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      features::kPrefetchAheadOfImminentNavigation,
      {
          {"force_wait_no_vary_search_header_policy", "UseIfNoHint"},
          {"use_block_until_head_timeout", "true"},
      });

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      GURL("https://example.com/?a=1"),
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true);
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForWebContentsPrefetch(
      GURL("https://example.com/?a=1"), {.use_prefetch_proxy = false});

  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com/"),
                               /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(kBlockUntilHeadTimeout));
  ASSERT_TRUE(navigation_result->serving_handle_future.IsReady());
  EXPECT_FALSE(navigation_result->serving_handle_future.Take());
}

// Tests that the prefetch loader timeout is disabled for a prefetch ahead of an
// imminent navigation.
//
// Scenario: An embedder starts a prefetch of "?a=1" with
// `is_ahead_of_imminent_navigation` true. A navigation to the URL without the
// query starts and is blocked. It keeps blocked beyond the prefetch loader
// timeout, and is eventually served once the head arrives.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       PrefetchLoaderTimeoutIsDisabled) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      GURL("https://example.com/?a=1"),
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true);
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForWebContentsPrefetch(
      GURL("https://example.com/?a=1"), {.use_prefetch_proxy = false});

  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com/"),
                               /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(kPrefetchTimeout));
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  MakeResponseAndWait(
      net::HTTP_OK, net::OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", R"(params=("a"))"}},
      kHTMLBody);

  ASSERT_TRUE(navigation_result->serving_handle_future.IsReady());
  PrefetchServingHandle serving_handle =
      navigation_result->serving_handle_future.Take();
  ExpectServingReaderSuccess(serving_handle);
  EXPECT_EQ(serving_handle.GetPrefetchContainer()->GetURL(),
            GURL("https://example.com/?a=1"));
}

// Tests that setting `use_prefetch_loader_timeout` to true re-enables the
// prefetch loader timeout for a prefetch ahead of an imminent navigation.
//
// Scenario: With `use_prefetch_loader_timeout` set to true, an embedder starts
// a prefetch of "?a=1" with `is_ahead_of_imminent_navigation` true. A
// navigation to the URL without the query starts and is blocked beyond the
// block-until-head timeout (disabled). The prefetch fails with
// `ERR_TIMED_OUT` after `kPrefetchTimeout`, and the navigation falls back to
// network.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       UsePrefetchLoaderTimeout_TimesOut) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      features::kPrefetchAheadOfImminentNavigation,
      {
          {"force_wait_no_vary_search_header_policy", "UseIfNoHint"},
          {"use_prefetch_loader_timeout", "true"},
      });

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      GURL("https://example.com/?a=1"),
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true);
  task_environment()->RunUntilIdle();

  VerifyCommonRequestStateForWebContentsPrefetch(
      GURL("https://example.com/?a=1"), {.use_prefetch_proxy = false});

  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com/"),
                               /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(kBlockUntilHeadTimeout));
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  task_environment()->FastForwardBy(
      base::Milliseconds(kPrefetchTimeout - kBlockUntilHeadTimeout));
  ASSERT_TRUE(navigation_result->serving_handle_future.IsReady());
  EXPECT_FALSE(navigation_result->serving_handle_future.Take());
}

// Tests that explicit `prefetch_loader_timeout` bounds a hung prefetch ahead of
// an imminent navigation without enabling the default speculative timeout.
//
// Scenario:
//
// - Configure `prefetch_loader_timeout` to 5s (shorter than `kPrefetchTimeout`
//   = 10s) and leave `use_prefetch_loader_timeout` false.
// - Start an ahead-of-imminent-navigation prefetch and block navigation on it.
// - Verify the navigation stays blocked at 4s, unblocks when the loader times
//   out at 5s, and records 5s in `BlockUntilHeadDuration2`.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       PrefetchLoaderTimeout_TimesOut) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      features::kPrefetchAheadOfImminentNavigation,
      {
          {"force_wait_no_vary_search_header_policy", "UseIfNoHint"},
          {"prefetch_loader_timeout", "5s"},
      });

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type(PreloadingTriggerType::kEmbedder,
                                   /*use_prefetch_proxy=*/false);
  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      GURL("https://example.com/?a=1"), prefetch_type,
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true);
  task_environment()->RunUntilIdle();

  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com/"),
                               /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  task_environment()->FastForwardBy(base::Seconds(4));
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  task_environment()->FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(navigation_result->serving_handle_future.IsReady());
  EXPECT_FALSE(navigation_result->serving_handle_future.Take());

  const std::string histogram_suffix = GetMetricsSuffixTriggerTypeAndEagerness(
      prefetch_type, test::kPreloadingEmbedderHistogramSuffixForTesting);
  histogram_tester.ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Seconds(5), 1);
}

// Tests that a positive `prefetch_loader_timeout` takes precedence over
// `use_prefetch_loader_timeout`.
//
// Scenario:
//
// - Set both `use_prefetch_loader_timeout` to true (`kPrefetchTimeout` = 10s)
//   and `prefetch_loader_timeout` to 15s (longer than `kPrefetchTimeout`).
// - Start an ahead-of-imminent-navigation prefetch and block navigation on it.
// - Verify the navigation stays blocked at 10s and at `15s - 1ms`, then
//   unblocks when the loader times out at 15s and records 15s in
//   `BlockUntilHeadDuration2`.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       PrefetchLoaderTimeout_OverridesUsePrefetchLoaderTimeout) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      features::kPrefetchAheadOfImminentNavigation,
      {
          {"force_wait_no_vary_search_header_policy", "UseIfNoHint"},
          {"use_prefetch_loader_timeout", "true"},
          {"prefetch_loader_timeout", "15s"},
      });

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type(PreloadingTriggerType::kEmbedder,
                                   /*use_prefetch_proxy=*/false);
  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      GURL("https://example.com/?a=1"), prefetch_type,
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true);
  task_environment()->RunUntilIdle();

  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com/"),
                               /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(kPrefetchTimeout));
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  task_environment()->FastForwardBy(base::Seconds(15) -
                                    base::Milliseconds(kPrefetchTimeout) -
                                    base::Milliseconds(1));
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(1));
  ASSERT_TRUE(navigation_result->serving_handle_future.IsReady());
  EXPECT_FALSE(navigation_result->serving_handle_future.Take());

  const std::string histogram_suffix = GetMetricsSuffixTriggerTypeAndEagerness(
      prefetch_type, test::kPreloadingEmbedderHistogramSuffixForTesting);
  histogram_tester.ExpectUniqueTimeSample(
      base::StrCat(
          {"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed.",
           histogram_suffix}),
      base::Seconds(15), 1);
}

// Tests that a prefetch ahead of an imminent navigation gets burst scheduler
// priority (`kBurstAheadOfImminentNavigation`) with active set size limit
// `base + 1`.
//
// Scenario:
//
// - Base active set size limit is 1; burst limit for
//   ahead-of-imminent-navigation is 2.
// - `url_1` (normal) starts (active: 1).
// - `url_2` (normal) stays eligible because base limit (1) is reached.
// - `url_3` (ahead of imminent navigation) starts (active: 2), bypassing
//   `url_2`.
// - `url_4` (ahead of imminent navigation) stays eligible because burst limit
//   (2) is reached.
// - Resetting `handle_3` (active: 2 -> 1) starts `url_4` (active: 1 -> 2) while
//   `url_2` remains eligible.
// - Resetting `handle_1` (active: 2 -> 1): `pc_2` stays eligible because base
//   limit (1) is occupied by `pc_4`.
// - Resetting `handle_4` (active: 1 -> 0): `pc_2` starts.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       BurstAheadOfImminentNavigation) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kPrefetchAheadOfImminentNavigation},
      /*disabled_features=*/{
          features::kPrerender2FallbackPrefetchSpecRules,
          features::kPrefetchMultipleActiveSetSizeLimitForBase,
          features::kPrefetchSchedulerTesting,
      });

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type(PreloadingTriggerType::kEmbedder,
                                   /*use_prefetch_proxy=*/false);
  const auto url_1 = GURL("https://example.com/one");
  const auto url_2 = GURL("https://example.com/two");
  const auto url_3 = GURL("https://example.com/three");
  const auto url_4 = GURL("https://example.com/four");

  auto handle_1 = MakePrefetchFromEmbedder(
      url_1, prefetch_type, /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/false);
  auto handle_2 = MakePrefetchFromEmbedder(
      url_2, prefetch_type, /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/false);
  auto handle_3 = MakePrefetchFromEmbedder(
      url_3, prefetch_type, /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true);
  auto handle_4 = MakePrefetchFromEmbedder(
      url_4, prefetch_type, /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> pc_1, pc_2, pc_3, pc_4;
  std::tie(std::ignore, pc_1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_1))[0];
  std::tie(std::ignore, pc_2) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_2))[0];
  std::tie(std::ignore, pc_3) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_3))[0];
  std::tie(std::ignore, pc_4) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_4))[0];

  ASSERT_EQ(pc_1->GetLoadState(), PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(pc_2->GetLoadState(), PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(pc_3->GetLoadState(), PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(pc_4->GetLoadState(), PrefetchContainer::LoadState::kEligible);

  handle_3.reset();
  EXPECT_FALSE(pc_3);
  task_environment()->RunUntilIdle();

  ASSERT_EQ(pc_1->GetLoadState(), PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(pc_2->GetLoadState(), PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(pc_4->GetLoadState(), PrefetchContainer::LoadState::kStarted);

  handle_1.reset();
  EXPECT_FALSE(pc_1);
  task_environment()->RunUntilIdle();

  ASSERT_EQ(pc_2->GetLoadState(), PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(pc_4->GetLoadState(), PrefetchContainer::LoadState::kStarted);

  handle_4.reset();
  EXPECT_FALSE(pc_4);
  task_environment()->RunUntilIdle();

  ASSERT_EQ(pc_2->GetLoadState(), PrefetchContainer::LoadState::kStarted);
}

// Verifies `BlockUntilHead` serves an unbuffered body once and marks stale.
//
// Scenario:
//
// - Start an ahead-of-imminent-navigation prefetch for `?q=cat&pf=op` with NVS
//   hint `q`.
// - Start navigation #1 before response headers arrive (`BlockUntilHead`) and
//   consume `CreateRequestHandler()` synchronously inside the match callback
//   (while `PrefetchContainer::OnDeterminedHead` is iterating `observers_`).
// - Deliver response headers: verify `GetBodyTeeForTesting()` is `nullptr`,
//   `PrefetchResponseReaderBypassedDataPipeTee` records `true`, and both
//   `pc->IsPrefetchStale()` and `handle->IsPrefetchStale()` become `true`
//   immediately without observer reentrancy.
// - Reject navigation #2 while still streaming, finish streaming chunks, verify
//   full body delivery, and reject navigation #3 after completion.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       BypassDataPipeTee_BlockUntilHeadServesOnceAndMarksStale) {
  EnableShouldBypassDataPipeTee();
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const GURL prefetch_url("https://example.com/search?q=cat&pf=op");
  const GURL nav_url("https://example.com/search?q=cat");
  net::HttpNoVarySearchData nvs_hint =
      net::HttpNoVarySearchData::CreateFromVaryParams(
          {"q"}, /*vary_on_key_order=*/true);
  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      prefetch_url,
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true, nvs_hint);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(handle);

  base::WeakPtr<PrefetchContainer> pc =
      prefetch_service()
          .GetAllForUrlWithoutRefAndQueryForTesting(
              PrefetchKey(std::nullopt, GURL("https://example.com/search")))[0]
          .second;
  ASSERT_TRUE(pc);
  EXPECT_TRUE(pc->ShouldBypassDataPipeTee());

  PrefetchRequestHandler request_handler;
  PrefetchMatchResolver::FindPrefetchForTesting(
      prefetch_service(), PrefetchKey(std::nullopt, nav_url),
      PrefetchServiceWorkerState::kDisallowed, /*is_nav_prerender=*/false,
      base::BindOnce(
          [](PrefetchRequestHandler& out_handler,
             base::WeakPtr<PrefetchContainer> pc, PrefetchHandle& handle,
             PrefetchServingHandle serving_handle) {
            ASSERT_TRUE(serving_handle);
            ASSERT_TRUE(pc);
            EXPECT_FALSE(pc->IsPrefetchStale());
            EXPECT_FALSE(handle.IsPrefetchStale());
            // Calling `CreateRequestHandler()` synchronously inside the
            // `OnDeterminedHead` match callback exercises
            // `UpdateStalenessIfNeeded()` -> `OnStale()` while `observers_` is
            // actively iterating.
            std::tie(out_handler, std::ignore) =
                serving_handle.CreateRequestHandler();
            EXPECT_TRUE(pc->IsPrefetchStale());
            EXPECT_TRUE(handle.IsPrefetchStale());
          },
          std::ref(request_handler), pc, std::ref(*handle)));
  task_environment()->RunUntilIdle();
  ASSERT_FALSE(request_handler);

  const std::string chunk1(8192, 'A');
  const std::string chunk2(8192, 'B');
  const uint32_t total_size = chunk1.size() + chunk2.size();
  SendHeadOfResponseAndWait(
      net::HTTP_OK, kHTMLMimeType, /*use_prefetch_proxy=*/false,
      {{"No-Vary-Search", R"(key-order, params, except=("q"))"}}, total_size);
  ASSERT_TRUE(pc->GetNonRedirectResponseReader());
  EXPECT_EQ(pc->GetNonRedirectResponseReader()->GetBodyTeeForTesting(),
            nullptr);
  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchResponseReaderBypassedDataPipeTee", true, 1);
  ASSERT_TRUE(request_handler);
  EXPECT_TRUE(pc->IsPrefetchStale());
  EXPECT_TRUE(handle->IsPrefetchStale());

  PrefetchTestURLLoaderClient serving_client;
  network::ResourceRequest serving_request;
  serving_request.url = nav_url;
  std::move(request_handler)
      .Run(serving_request, serving_client.BindURLloaderAndGetReceiver(),
           serving_client.BindURLLoaderClientAndGetRemote());
  task_environment()->RunUntilIdle();

  // Navigation #2 while streaming in `kDeterminedHead` is rejected immediately.
  std::unique_ptr<NavigationResult> nav2 =
      SimulatePartOfNavigation(nav_url, /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(nav2->serving_handle_future.IsReady());
  EXPECT_FALSE(nav2->serving_handle_future.Take());

  SendBodyContentOfResponseAndWait(chunk1);
  SendBodyContentOfResponseAndWait(chunk2);
  CompleteResponseAndWait(net::OK, total_size);
  task_environment()->RunUntilIdle();

  EXPECT_TRUE(serving_client.body_finished());
  EXPECT_EQ(serving_client.body_content(), chunk1 + chunk2);
  ASSERT_TRUE(serving_client.completion_status().has_value());
  EXPECT_EQ(serving_client.completion_status()->error_code, net::OK);

  // Navigation #3 in `kCompleted` is also rejected.
  std::unique_ptr<NavigationResult> nav3 =
      SimulatePartOfNavigation(nav_url, /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(nav3->serving_handle_future.IsReady());
  EXPECT_FALSE(nav3->serving_handle_future.Take());

  histogram_tester().ExpectTotalCount(
      "Preloading.Prefetch."
      "PrefetchResponseReaderCreateRequestHandlerInvalidBody",
      0);
}

// Verifies mid-stream navigation (`t_head < t_nav < t_complete`) bypasses tee.
//
// Scenario:
//
// - Start an ahead-of-imminent-navigation prefetch; deliver headers and a 16
//   KiB early flush into the Mojo data pipe ring buffer before navigation
//   starts.
// - Verify `GetBodyTeeForTesting()` is `nullptr`.
// - Attach navigation #1, bind `PrefetchTestURLLoaderClient`, stream four
//   additional 8 KiB chunks, complete the response, and verify exact byte
//   ordering (`16 KiB + 32 KiB`).
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       BypassDataPipeTee_EarlyFlushBeforeNavAndRemainingStreamAfterNav) {
  EnableShouldBypassDataPipeTee();
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const GURL prefetch_url("https://example.com/search?q=early&pf=op");
  const GURL nav_url("https://example.com/search?q=early");
  net::HttpNoVarySearchData nvs_hint =
      net::HttpNoVarySearchData::CreateFromVaryParams(
          {"q"}, /*vary_on_key_order=*/true);
  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      prefetch_url,
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true, nvs_hint);
  task_environment()->RunUntilIdle();

  const std::string early_head_flush(16384, 'H');
  const std::string body_chunk(8192, 'D');
  const uint32_t total_size = early_head_flush.size() + 4 * body_chunk.size();

  // `t_head` + Flush 1 arrive before navigation starts.
  SendHeadOfResponseAndWait(
      net::HTTP_OK, kHTMLMimeType, /*use_prefetch_proxy=*/false,
      {{"No-Vary-Search", R"(key-order, params, except=("q"))"}}, total_size);
  SendBodyContentOfResponseAndWait(early_head_flush);

  base::WeakPtr<PrefetchContainer> pc =
      prefetch_service()
          .GetAllForUrlWithoutRefAndQueryForTesting(
              PrefetchKey(std::nullopt, GURL("https://example.com/search")))[0]
          .second;
  ASSERT_TRUE(pc);
  ASSERT_TRUE(pc->GetNonRedirectResponseReader());
  EXPECT_EQ(pc->GetNonRedirectResponseReader()->GetBodyTeeForTesting(),
            nullptr);
  EXPECT_FALSE(handle->IsPrefetchStale());

  // Navigation #1 attaches while the body is mid-stream (`t_head < t_nav`).
  std::unique_ptr<NavigationResult> nav1 =
      SimulatePartOfNavigation(nav_url, /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(nav1->serving_handle_future.IsReady());
  PrefetchServingHandle serving_handle = nav1->serving_handle_future.Take();
  ASSERT_TRUE(serving_handle);

  auto [request_handler, sw_client] = serving_handle.CreateRequestHandler();
  ASSERT_TRUE(request_handler);
  EXPECT_TRUE(handle->IsPrefetchStale());

  PrefetchTestURLLoaderClient serving_client;
  network::ResourceRequest serving_request;
  serving_request.url = nav_url;
  std::move(request_handler)
      .Run(serving_request, serving_client.BindURLloaderAndGetReceiver(),
           serving_client.BindURLLoaderClientAndGetRemote());
  task_environment()->RunUntilIdle();

  std::string expected_body = early_head_flush;
  for (int i = 0; i < 4; ++i) {
    SendBodyContentOfResponseAndWait(body_chunk);
    expected_body += body_chunk;
  }
  CompleteResponseAndWait(net::OK, total_size);
  task_environment()->RunUntilIdle();

  EXPECT_TRUE(serving_client.body_finished());
  EXPECT_EQ(serving_client.body_content(), expected_body);
  ASSERT_TRUE(serving_client.completion_status().has_value());
  EXPECT_EQ(serving_client.completion_status()->error_code, net::OK);
  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchResponseReaderBypassedDataPipeTee", true, 1);
}

// Verifies completed response (`t_complete < t_nav`) serves once without tee.
//
// Scenario:
//
// - Start an ahead-of-imminent-navigation prefetch and complete the entire
//   response in the Mojo data pipe before navigation starts.
// - Verify navigation #1 consumes the body cleanly and navigation #2 is
//   rejected without emitting `InvalidBody` UMA.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       BypassDataPipeTee_CompletedBeforeNavServesOnceAndRejectsSecondNav) {
  EnableShouldBypassDataPipeTee();
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const GURL prefetch_url("https://example.com/search?q=fast&pf=op");
  const GURL nav_url("https://example.com/search?q=fast");
  net::HttpNoVarySearchData nvs_hint =
      net::HttpNoVarySearchData::CreateFromVaryParams(
          {"q"}, /*vary_on_key_order=*/true);
  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
      prefetch_url,
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true, nvs_hint);
  task_environment()->RunUntilIdle();

  const std::string full_body(32768, 'Z');
  MakeResponseAndWait(
      net::HTTP_OK, net::OK, kHTMLMimeType, /*use_prefetch_proxy=*/false,
      {{"No-Vary-Search", R"(key-order, params, except=("q"))"}}, full_body);

  base::WeakPtr<PrefetchContainer> pc =
      prefetch_service()
          .GetAllForUrlWithoutRefAndQueryForTesting(
              PrefetchKey(std::nullopt, GURL("https://example.com/search")))[0]
          .second;
  ASSERT_TRUE(pc);
  ASSERT_EQ(pc->GetLoadState(), PrefetchContainer::LoadState::kCompleted);
  EXPECT_EQ(pc->GetNonRedirectResponseReader()->GetBodyTeeForTesting(),
            nullptr);
  EXPECT_FALSE(pc->IsPrefetchStale());

  // Navigation #1 consumes the completed unbuffered pipe cleanly.
  std::unique_ptr<NavigationResult> nav1 =
      SimulatePartOfNavigation(nav_url, /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(nav1->serving_handle_future.IsReady());
  PrefetchServingHandle serving_handle = nav1->serving_handle_future.Take();
  ASSERT_TRUE(serving_handle);

  auto [request_handler, sw_client] = serving_handle.CreateRequestHandler();
  ASSERT_TRUE(request_handler);
  EXPECT_TRUE(pc->IsPrefetchStale());
  EXPECT_TRUE(handle->IsPrefetchStale());

  PrefetchTestURLLoaderClient serving_client;
  network::ResourceRequest serving_request;
  serving_request.url = nav_url;
  std::move(request_handler)
      .Run(serving_request, serving_client.BindURLloaderAndGetReceiver(),
           serving_client.BindURLLoaderClientAndGetRemote());
  task_environment()->RunUntilIdle();

  EXPECT_TRUE(serving_client.body_finished());
  EXPECT_EQ(serving_client.body_content(), full_body);
  ASSERT_TRUE(serving_client.completion_status().has_value());
  EXPECT_EQ(serving_client.completion_status()->error_code, net::OK);

  // Navigation #2 is rejected cleanly without hitting invalid body UMA.
  std::unique_ptr<NavigationResult> nav2 =
      SimulatePartOfNavigation(nav_url, /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(nav2->serving_handle_future.IsReady());
  EXPECT_FALSE(nav2->serving_handle_future.Take());

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchResponseReaderBypassedDataPipeTee", true, 1);
  histogram_tester().ExpectTotalCount(
      "Preloading.Prefetch."
      "PrefetchResponseReaderCreateRequestHandlerInvalidBody",
      0);
}

// Verifies prerender navigations never steal a tee-bypassing prefetch.
//
// Scenario:
//
// - Start an ahead-of-imminent-navigation prefetch on `pipeline_info` and start
//   a `PrerenderHost` sharing `pipeline_info`.
// - Verify `PrefetchMatchResolver::FindPrefetch()` for the prerender rejects
//   the candidate immediately while in `kStarted`, recording
//   `kUnavailablePrefetchShouldBypassDataPipeTee` in
//   `ExistsPaopThen.PrefetchPotentialCandidateCollectResult`.
// - Complete the prefetch response, verify a completed prerender match also
//   fails, and verify the real primary-frame navigation consumes the prefetch.
TEST_P(
    PrefetchServiceAheadOfImminentNavigationTest,
    BypassDataPipeTee_PrerenderNavigationDoesNotStealImminentNavigationPrefetch) {
  EnableShouldBypassDataPipeTee();
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const GURL prefetch_url("https://example.com/search?q=keep&pf=op");
  const GURL nav_url("https://example.com/search?q=keep");
  net::HttpNoVarySearchData nvs_hint =
      net::HttpNoVarySearchData::CreateFromVaryParams(
          {"q"}, /*vary_on_key_order=*/true);
  auto pipeline_info = PreloadPipelineInfoImpl::Create(
      /*planned_max_preloading_type=*/PreloadingType::kPrerender);
  auto request = PrefetchRequest::CreateBrowserInitiated(
      *web_contents(), prefetch_url,
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      test::kPreloadingEmbedderHistogramSuffixForTesting,
      blink::mojom::Referrer(), /*referring_origin=*/std::nullopt, nvs_hint,
      /*priority=*/std::nullopt, pipeline_info, /*attempt=*/nullptr,
      PreloadingHoldbackStatus::kUnspecified, /*ttl=*/std::nullopt,
      /*should_ignore_saver_modes=*/false,
      /*is_ahead_of_imminent_navigation=*/true);
  std::unique_ptr<PrefetchHandle> handle =
      prefetch_service().AddPrefetchRequestWithHandle(std::move(request));
  task_environment()->RunUntilIdle();

  test::ScopedPrerenderWebContentsDelegate web_contents_delegate(
      *web_contents());
  PrerenderHostRegistry* prerender_registry =
      static_cast<WebContentsImpl*>(web_contents())->GetPrerenderHostRegistry();
  ASSERT_NE(prerender_registry, nullptr);
  PrerenderAttributes prerender_attributes(
      nav_url, PreloadingTriggerType::kEmbedder,
      test::kPreloadingEmbedderHistogramSuffixForTesting,
      /*speculation_rules_params=*/std::nullopt, Referrer(),
      /*no_vary_search_hint=*/std::nullopt,
      /*initiator_render_frame_host=*/nullptr, web_contents()->GetWeakPtr(),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_GENERATED |
                                ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
      /*should_warm_up_compositor=*/false,
      /*should_prepare_paint_tree=*/false,
      blink::mojom::SpeculationAction::kPrerender,
      /*url_match_predicate=*/{},
      /*prerender_navigation_handle_callback=*/{}, pipeline_info,
      /*allow_reuse=*/false,
      /*form_submission=*/false);
  const PrerenderHostId host_id =
      prerender_registry->CreateAndStartHost(prerender_attributes);
  ASSERT_TRUE(host_id);
  PrerenderHost* prerender_host =
      prerender_registry->FindNonReservedHostById(host_id);
  ASSERT_NE(prerender_host, nullptr);
  FrameTreeNode* prerender_ftn =
      FrameTreeNode::From(prerender_host->GetPrerenderedMainFrameHost());
  ASSERT_NE(prerender_ftn, nullptr);

  // Prerender navigation while in `kStarted` must not block on or steal the
  // ahead-of-imminent-navigation prefetch, and records
  // `kUnavailablePrefetchShouldBypassDataPipeTee` on the pipeline-sharing UMA.
  base::test::TestFuture<PrefetchServingHandle> prerender_in_flight_future;
  PrefetchMatchResolver::FindPrefetch(prerender_ftn->frame_tree_node_id(),
                                      prefetch_service(),
                                      PrefetchKey(std::nullopt, nav_url),
                                      PrefetchServiceWorkerState::kDisallowed,
                                      prerender_in_flight_future.GetCallback(),
                                      perfetto::Flow::ProcessScoped(0));
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(prerender_in_flight_future.IsReady());
  EXPECT_FALSE(prerender_in_flight_future.Take());
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchResolver.ExistsPaopThen."
      "PrefetchPotentialCandidateCollectResult",
      PrefetchPotentialCandidateCollectResult::
          kUnavailablePrefetchShouldBypassDataPipeTee,
      1);

  prerender_registry->CancelHost(host_id,
                                 PrerenderFinalStatus::kTriggerDestroyed);

  MakeResponseAndWait(
      net::HTTP_OK, net::OK, kHTMLMimeType, /*use_prefetch_proxy=*/false,
      {{"No-Vary-Search", R"(key-order, params, except=("q"))"}}, kHTMLBody);

  // Prerender navigation after completion must also be rejected.
  std::unique_ptr<NavigationResult> prerender_nav_completed =
      SimulatePartOfNavigation(nav_url, /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/true);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(prerender_nav_completed->serving_handle_future.IsReady());
  EXPECT_FALSE(prerender_nav_completed->serving_handle_future.Take());

  // The real primary-frame navigation (`is_nav_prerender == false`) still
  // matches and consumes the ahead-of-imminent-navigation prefetch cleanly.
  std::unique_ptr<NavigationResult> primary_nav =
      SimulatePartOfNavigation(nav_url, /*is_renderer_initiated=*/false,
                               /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(primary_nav->serving_handle_future.IsReady());
  PrefetchServingHandle serving_handle =
      primary_nav->serving_handle_future.Take();
  ExpectServingReaderSuccess(serving_handle);
  auto [request_handler, sw_client] = serving_handle.CreateRequestHandler();
  ASSERT_TRUE(request_handler);
  EXPECT_TRUE(handle->IsPrefetchStale());
}

// Verifies `PrefetchDataPipeTee` stays active unless both flags are enabled.
//
// Scenario:
//
// - With default `kPrefetchAheadOfImminentNavigation` params
//   (`should_bypass_data_pipe_tee == false`), start an
//   ahead-of-imminent-navigation prefetch and verify
//   `ShouldBypassDataPipeTee()` is `false`, `GetBodyTeeForTesting()` is
//   non-null, and `BypassedDataPipeTee` UMA records `false`.
// - Disable `kPrefetchAheadOfImminentNavigation` and verify an
//   ahead-of-imminent-navigation prefetch also keeps `PrefetchDataPipeTee`.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       BypassDataPipeTee_DisabledByDefaultAndWhenFeatureDisabled) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type(PreloadingTriggerType::kEmbedder,
                                   /*use_prefetch_proxy=*/false);
  const GURL url_default("https://example.com/default");
  std::unique_ptr<PrefetchHandle> handle_default =
      MakePrefetchFromEmbedder(url_default, prefetch_type, /*referrer=*/{},
                               /*referring_origin=*/std::nullopt,
                               /*is_ahead_of_imminent_navigation=*/true);
  task_environment()->RunUntilIdle();

  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false, /*headers=*/{}, kHTMLBody);

  base::WeakPtr<PrefetchContainer> pc_default =
      prefetch_service()
          .GetAllForUrlWithoutRefAndQueryForTesting(
              PrefetchKey(std::nullopt, url_default))[0]
          .second;
  ASSERT_TRUE(pc_default);
  EXPECT_FALSE(pc_default->ShouldBypassDataPipeTee());
  ASSERT_TRUE(pc_default->GetNonRedirectResponseReader());
  EXPECT_NE(pc_default->GetNonRedirectResponseReader()->GetBodyTeeForTesting(),
            nullptr);
  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchResponseReaderBypassedDataPipeTee", false,
      1);

  base::test::ScopedFeatureList disable_aoin;
  disable_aoin.InitAndDisableFeature(
      features::kPrefetchAheadOfImminentNavigation);

  const GURL url_disabled("https://example.com/disabled");
  std::unique_ptr<PrefetchHandle> handle_disabled =
      MakePrefetchFromEmbedder(url_disabled, prefetch_type, /*referrer=*/{},
                               /*referring_origin=*/std::nullopt,
                               /*is_ahead_of_imminent_navigation=*/true);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> pc_disabled =
      prefetch_service()
          .GetAllForUrlWithoutRefAndQueryForTesting(
              PrefetchKey(std::nullopt, url_disabled))[0]
          .second;
  ASSERT_TRUE(pc_disabled);
  EXPECT_FALSE(pc_disabled->ShouldBypassDataPipeTee());
}

// Verifies `OnDeterminedHead()` releases the scheduler active slot early.
//
// Scenario:
//
// - Configure active set base limit = 1 and ahead-of-imminent-navigation burst
//   limit = 2, with `should_bypass_data_pipe_tee = true`.
// - Start `pc_1` (base, `kStarted`), `pc_2` (ahead-of-imminent-navigation
//   bypassing tee, `kStarted`), and `pc_3` (ahead-of-imminent-navigation,
//   queued in `kEligible`).
// - Deliver only headers (`SendHeadOfResponseForUrlAndWait`) for `pc_2` without
//   completing its body (`kDeterminedHead`): verify `pc_3` immediately advances
//   to `kStarted`.
// - Complete `pc_2`'s body later and verify `OnPrefetchCompletedOrFailed()`
//   transitions `pc_2` to `kCompleted` cleanly.
TEST_P(PrefetchServiceAheadOfImminentNavigationTest,
       BypassDataPipeTee_ReleasesSchedulerActiveSlotOnDeterminedHead) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{features::kPrefetchAheadOfImminentNavigation,
        {
            {"force_wait_no_vary_search_header_policy", "UseIfNoHint"},
            {"should_bypass_data_pipe_tee", "true"},
        }}},
      /*disabled_features=*/{
          features::kPrerender2FallbackPrefetchSpecRules,
          features::kPrefetchMultipleActiveSetSizeLimitForBase,
          features::kPrefetchSchedulerTesting,
      });

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const PrefetchType prefetch_type(PreloadingTriggerType::kEmbedder,
                                   /*use_prefetch_proxy=*/false);
  const GURL url_1("https://example.com/one");
  const GURL url_2("https://example.com/two");
  const GURL url_3("https://example.com/three");

  auto handle_1 = MakePrefetchFromEmbedder(
      url_1, prefetch_type, /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/false);
  auto handle_2 = MakePrefetchFromEmbedder(
      url_2, prefetch_type, /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true);
  auto handle_3 = MakePrefetchFromEmbedder(
      url_3, prefetch_type, /*referrer=*/{}, /*referring_origin=*/std::nullopt,
      /*is_ahead_of_imminent_navigation=*/true);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> pc_1 =
      prefetch_service()
          .GetAllForUrlWithoutRefAndQueryForTesting(
              PrefetchKey(std::nullopt, url_1))[0]
          .second;
  base::WeakPtr<PrefetchContainer> pc_2 =
      prefetch_service()
          .GetAllForUrlWithoutRefAndQueryForTesting(
              PrefetchKey(std::nullopt, url_2))[0]
          .second;
  base::WeakPtr<PrefetchContainer> pc_3 =
      prefetch_service()
          .GetAllForUrlWithoutRefAndQueryForTesting(
              PrefetchKey(std::nullopt, url_3))[0]
          .second;
  ASSERT_TRUE(pc_1);
  ASSERT_TRUE(pc_2);
  ASSERT_TRUE(pc_3);
  ASSERT_EQ(pc_1->GetLoadState(), PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(pc_2->GetLoadState(), PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(pc_3->GetLoadState(), PrefetchContainer::LoadState::kEligible);
  EXPECT_TRUE(pc_2->ShouldBypassDataPipeTee());

  // Deliver only headers for `pc_2` (`kDeterminedHead`, body still open). Its
  // scheduler slot is released immediately so `pc_3` starts without waiting for
  // `pc_2` to complete.
  const std::string body = "streamed body";
  SendHeadOfResponseForUrlAndWait(url_2, net::HTTP_OK, kHTMLMimeType,
                                  /*use_prefetch_proxy=*/false,
                                  /*headers=*/{}, body.size());
  EXPECT_EQ(pc_2->GetLoadState(),
            PrefetchContainer::LoadState::kDeterminedHead);
  EXPECT_EQ(pc_3->GetLoadState(), PrefetchContainer::LoadState::kStarted);

  // Subsequent completion of `pc_2` succeeds cleanly even though `pc_2` was
  // already removed from `active_set_` in `OnDeterminedHead()`.
  SendBodyContentOfResponseForUrlAndWait(url_2, body);
  CompleteResponseForUrlAndWait(url_2, net::OK, body.size());
  EXPECT_EQ(pc_2->GetLoadState(), PrefetchContainer::LoadState::kCompleted);
}

// Tests that browsing data removal for prefetch is performed per 1) its
// `referring_origin` 2) if that is std::nullopt, then prefetch url.
TEST_P(PrefetchServiceTest, PrefetchEviction) {
  struct TestCase {
    const std::optional<url::Origin> referring_origin;
    const GURL prefetch_url;
  };
  const std::vector<TestCase> test_cases = {
      {url::Origin::Create(GURL("https://a.test")), GURL("https://a.test/0")},
      {url::Origin::Create(GURL("https://a.test")), GURL("https://b.test/1")},
      {url::Origin::Create(GURL("https://b.test")), GURL("https://a.test/2")},
      {url::Origin::Create(GURL("https://b.test")), GURL("https://b.test/3")},
      {std::nullopt, GURL("https://a.test/4")},
      {std::nullopt, GURL("https://b.test/5")},
  };

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::vector<std::unique_ptr<PrefetchHandle>> handles;
  for (const auto& test_case : test_cases) {
    handles.push_back(
        MakePrefetchFromEmbedder(test_case.prefetch_url,
                                 PrefetchType(PreloadingTriggerType::kEmbedder,
                                              /*use_prefetch_proxy=*/false),
                                 /*referrer=*/{}, test_case.referring_origin));
  }
  task_environment()->RunUntilIdle();

  // Evict prefetches from "a.test". The prefetch for "a.test" with no
  // `referring_origin` should also be removed.
  auto filter_builder = BrowsingDataFilterBuilder::Create(
      BrowsingDataFilterBuilder::Mode::kDelete);
  filter_builder->AddOrigin(url::Origin::Create(GURL("https://a.test")));
  auto filter = filter_builder->BuildStorageKeyFilter();
  prefetch_service().EvictPrefetchesForBrowsingDataRemoval(
      filter, PrefetchStatus::kPrefetchEvictedAfterBrowsingDataRemoved);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(handles[0]->IsAlive());
  EXPECT_FALSE(handles[1]->IsAlive());
  EXPECT_FALSE(handles[4]->IsAlive());
  EXPECT_TRUE(handles[2]->IsAlive());
  EXPECT_TRUE(handles[3]->IsAlive());
  EXPECT_TRUE(handles[5]->IsAlive());
  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchEvictedAfterBrowsingDataRemoved, 3);

  // Attempt to clear all the cache. The remaining prefetches are also removed.
  prefetch_service().EvictPrefetchesForBrowsingDataRemoval(
      BrowsingDataFilterBuilder::Create(
          BrowsingDataFilterBuilder::Mode::kPreserve)
          ->BuildStorageKeyFilter(),
      PrefetchStatus::kPrefetchEvictedAfterBrowsingDataRemoved);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(handles[2]->IsAlive());
  EXPECT_FALSE(handles[3]->IsAlive());
  EXPECT_FALSE(handles[5]->IsAlive());
  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchEvictedAfterBrowsingDataRemoved, 6);
}

// Staleness-related tests, accessed via the following interfaces:
// +-----------------------------+-----------------------------------------+
// | `HandleOrContainerType`     | `HandleOrContainerPtr`                  |
// +-----------------------------+-----------------------------------------+
// | `PrefetchHandle`            | `unique_ptr<PrefetchHandle>`            |
// | `CrossThreadPrefetchHandle` | `unique_ptr<CrossThreadPrefetchHandle>` |
// | `PrefetchContainer`         | `WeakPtr<PrefetchContainer>`            |
// +-----------------------------+-----------------------------------------+
template <typename HandleOrContainerType>
using HandleOrContainerPtr =
    std::conditional_t<std::is_same_v<HandleOrContainerType, PrefetchContainer>,
                       base::WeakPtr<PrefetchContainer>,
                       std::unique_ptr<HandleOrContainerType>>;

// Posts `task` to a non-UI (`base::ThreadPool`) thread and blocks the calling
// thread until it completes, without pumping the UI `RunLoop` (avoiding
// `MOCK_TIME` fast-forwarding and UI-thread reentrancy).
bool PostTaskToNonUIThreadAndWait(base::OnceCallback<bool()> task) {
  bool result = false;
  base::TestWaitableEvent done_event;
  CHECK(base::ThreadPool::PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::OnceCallback<bool()> task, bool* out_result,
                        base::TestWaitableEvent* done_event) {
                       *out_result = std::move(task).Run();
                       done_event->Signal();
                     },
                     std::move(task), base::Unretained(&result),
                     base::Unretained(&done_event))));
  done_event.Wait();
  return result;
}

// Posts a task to call `PrefetchContainer::GetStalenessAtomicState()` and read
// `IsStale()` on a non-UI (`base::ThreadPool`) thread while `container` remains
// alive on the UI thread, verifying identity against `expected_state`.
bool PostReadContainerStalenessAtomicStateToNonUIThreadAndWait(
    const PrefetchContainer& container,
    scoped_refptr<const PrefetchStalenessAtomicState> expected_state) {
  return PostTaskToNonUIThreadAndWait(base::BindOnce(
      [](const PrefetchContainer* container,
         scoped_refptr<const PrefetchStalenessAtomicState> expected) {
        scoped_refptr<const PrefetchStalenessAtomicState> state =
            container->GetStalenessAtomicState();
        EXPECT_EQ(state, expected);
        return state->IsStale();
      },
      base::Unretained(&container), std::move(expected_state)));
}

// Verifies `handle_or_container.IsPrefetchStale()` (and
// `PrefetchContainer::GetStalenessAtomicState()` when `HandleOrContainerType`
// is `PrefetchContainer`) matches `expected_is_stale` (on the UI thread and,
// for `CrossThreadPrefetchHandle` and `PrefetchContainer`, on a non-UI thread).
template <typename HandleOrContainerType>
void CheckIsStale(const HandleOrContainerType& handle_or_container,
                  bool expected_is_stale,
                  const base::Location& location = base::Location::Current()) {
  SCOPED_TRACE(location.ToString());
  EXPECT_EQ(handle_or_container.IsPrefetchStale(), expected_is_stale);

  if constexpr (std::is_same_v<HandleOrContainerType,
                               CrossThreadPrefetchHandle>) {
    EXPECT_EQ(PostTaskToNonUIThreadAndWait(
                  base::BindOnce(&CrossThreadPrefetchHandle::IsPrefetchStale,
                                 base::Unretained(&handle_or_container))),
              expected_is_stale);
  } else if constexpr (std::is_same_v<HandleOrContainerType,
                                      PrefetchContainer>) {
    scoped_refptr<const PrefetchStalenessAtomicState> staleness_atomic_state =
        handle_or_container.GetStalenessAtomicState();
    ASSERT_TRUE(staleness_atomic_state);
    EXPECT_EQ(staleness_atomic_state->IsStale(), expected_is_stale);
    EXPECT_EQ(PostReadContainerStalenessAtomicStateToNonUIThreadAndWait(
                  handle_or_container, staleness_atomic_state),
              expected_is_stale);
  } else {
    static_assert(std::is_same_v<HandleOrContainerType, PrefetchHandle>);
  }
}

class PrefetchServiceIsPrefetchStaleTest : public PrefetchServiceTest {
 public:
  void SetUp() override {
    PrefetchServiceTest::SetUp();
    MakePrefetchService(
        std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  }

  void TearDown() override {
    test_prefetch_handles_.clear();
    PrefetchServiceTest::TearDown();
  }

 protected:
  template <typename HandleOrContainerType>
  std::pair<HandleOrContainerPtr<HandleOrContainerType>,
            base::WeakPtr<PrefetchContainer>>
  MakeUnstartedHandleFromEmbedder(const GURL& prefetch_url) {
    std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromEmbedder(
        prefetch_url, PrefetchType(PreloadingTriggerType::kEmbedder,
                                   /*use_prefetch_proxy=*/false));
    CHECK(handle);
    const PrefetchContainer* container_ptr =
        prefetch_service().GetPrefetchContainerForTesting(
            PrefetchKey(std::nullopt, prefetch_url));
    base::WeakPtr<PrefetchContainer> prefetch_container =
        container_ptr ? container_ptr->GetMutableWeakPtr() : nullptr;
    if constexpr (std::is_same_v<HandleOrContainerType, PrefetchHandle>) {
      return {std::move(handle), prefetch_container};
    } else if constexpr (std::is_same_v<HandleOrContainerType,
                                        CrossThreadPrefetchHandle>) {
      std::unique_ptr<CrossThreadPrefetchHandle> cross_thread_handle =
          CrossThreadPrefetchHandle::CreateOnUIThread(std::move(handle));
      CHECK(cross_thread_handle);
      return {std::move(cross_thread_handle), prefetch_container};
    } else {
      static_assert(std::is_same_v<HandleOrContainerType, PrefetchContainer>);
      // Keep the handle alive so `~PrefetchHandleImpl()` does not prematurely
      // call `PrefetchService::MayReleasePrefetch()`.
      test_prefetch_handles_.push_back(std::move(handle));
      return {prefetch_container, prefetch_container};
    }
  }

  void Evict(base::WeakPtr<PrefetchContainer> prefetch_container) {
    CHECK(prefetch_container);
    prefetch_service().MayReleasePrefetch(
        prefetch_container,
        /*prefetch_status_on_destruction=*/std::nullopt);
    CHECK(!prefetch_container);
  }

  // Starts an embedder prefetch for `prefetch_url`, runs until it enters
  // `PrefetchContainer::LoadState::kStarted`, and verifies non-staleness.
  template <typename HandleOrContainerType>
  std::pair<HandleOrContainerPtr<HandleOrContainerType>,
            base::WeakPtr<PrefetchContainer>>
  MakeHandleFromEmbedder(const GURL& prefetch_url) {
    auto [handle_or_container, prefetch_container] =
        MakeUnstartedHandleFromEmbedder<HandleOrContainerType>(prefetch_url);
    task_environment()->RunUntilIdle();
    CHECK(prefetch_container);
    EXPECT_EQ(prefetch_container->GetLoadState(),
              PrefetchContainer::LoadState::kStarted);
    EXPECT_FALSE(prefetch_container->GetStalenessAtomicState()->IsStale());
    if constexpr (std::is_same_v<HandleOrContainerType, PrefetchHandle>) {
      EXPECT_EQ(static_cast<PrefetchHandleImpl*>(handle_or_container.get())
                    ->GetStalenessAtomicStateForTesting(),
                prefetch_container->GetStalenessAtomicState());
    }
    CheckIsStale(*handle_or_container, false);
    return {std::move(handle_or_container), prefetch_container};
  }

  // Verifies that `IsPrefetchStale()` is `false` while started and remains
  // `false` when the prefetch completes successfully
  // (`PrefetchContainer::LoadState::kCompleted`, servable and unexpired).
  template <typename HandleOrContainerType>
  void TestNotStaleWhenCompleted() {
    const GURL kUrl("https://a.test/1");
    auto [handle_or_container, prefetch_container] =
        MakeHandleFromEmbedder<HandleOrContainerType>(kUrl);

    scoped_refptr<const PrefetchStalenessAtomicState> staleness_atomic_state;
    if constexpr (std::is_same_v<HandleOrContainerType, PrefetchContainer>) {
      staleness_atomic_state = prefetch_container->GetStalenessAtomicState();
    }

    MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                        /*use_prefetch_proxy=*/false, /*headers=*/{},
                        kHTMLBody);
    ASSERT_TRUE(prefetch_container);
    ASSERT_EQ(prefetch_container->GetLoadState(),
              PrefetchContainer::LoadState::kCompleted);

    CheckIsStale(*handle_or_container, false);

    if constexpr (std::is_same_v<HandleOrContainerType, PrefetchContainer>) {
      Evict(prefetch_container);
      // Staleness remains readable after `PrefetchContainer` destruction.
      EXPECT_TRUE(staleness_atomic_state->IsStale());
    }
  }

  // A duplicate request merged into the existing `PrefetchContainer`
  // (`kTakeOldWithMigration`) gets an empty handle -> immediately stale,
  // without affecting the existing handle.
  template <typename HandleOrContainerType>
  void TestMergedDuplicateRequest() {
    // This test is for handles only.
    static_assert(!std::is_same_v<HandleOrContainerType, PrefetchContainer>);
    const GURL kUrl("https://a.test/1");
    auto [handle, prefetch_container] =
        MakeHandleFromEmbedder<HandleOrContainerType>(kUrl);

    auto [merged_handle, existing_container] =
        MakeUnstartedHandleFromEmbedder<HandleOrContainerType>(kUrl);
    EXPECT_EQ(existing_container.get(), prefetch_container.get());
    if constexpr (std::is_same_v<HandleOrContainerType, PrefetchHandle>) {
      EXPECT_EQ(static_cast<PrefetchHandleImpl*>(merged_handle.get())
                    ->GetStalenessAtomicStateForTesting(),
                nullptr);
    }
    CheckIsStale(*merged_handle, true);
    CheckIsStale(*handle, false);
  }

  // Eligibility failure synchronously during `PrefetchUrl()` -> immediately
  // stale.
  template <typename HandleOrContainerType>
  void TestSynchronouslyIneligible() {
    const GURL kIneligibleUrl("http://a.test/ineligible");
    auto [ineligible_handle_or_container, ineligible_container] =
        MakeUnstartedHandleFromEmbedder<HandleOrContainerType>(kIneligibleUrl);
    ASSERT_TRUE(ineligible_container);
    ASSERT_EQ(ineligible_container->GetLoadState(),
              PrefetchContainer::LoadState::kFailedIneligible);
    EXPECT_TRUE(ineligible_container->GetStalenessAtomicState()->IsStale());
    if constexpr (std::is_same_v<HandleOrContainerType, PrefetchHandle>) {
      EXPECT_EQ(
          static_cast<PrefetchHandleImpl*>(ineligible_handle_or_container.get())
              ->GetStalenessAtomicStateForTesting(),
          ineligible_container->GetStalenessAtomicState());
    }

    CheckIsStale(*ineligible_handle_or_container, true);
  }

  // Non-2xx response -> immediately stale.
  template <typename HandleOrContainerType>
  void TestBecomesStaleOnFailure() {
    const GURL kUrl("https://a.test/1");
    auto [handle_or_container, prefetch_container] =
        MakeHandleFromEmbedder<HandleOrContainerType>(kUrl);

    MakeResponseAndWait(net::HTTP_NOT_FOUND, net::OK, kHTMLMimeType,
                        /*use_prefetch_proxy=*/false, /*headers=*/{},
                        kHTMLBody);
    ASSERT_TRUE(prefetch_container);
    ASSERT_EQ(prefetch_container->GetLoadState(),
              PrefetchContainer::LoadState::kFailed);
    CheckIsStale(*handle_or_container, true);
  }

  // `PrefetchContainer` destruction -> immediately stale.
  template <typename HandleOrContainerType>
  void TestBecomesStaleOnDestruction() {
    // This test is for handles only.
    static_assert(!std::is_same_v<HandleOrContainerType, PrefetchContainer>);
    const GURL kUrl("https://a.test/1");
    auto [handle_or_container, prefetch_container] =
        MakeHandleFromEmbedder<HandleOrContainerType>(kUrl);

    Evict(prefetch_container);
    CheckIsStale(*handle_or_container, true);
  }

  // Tests the known difference between `PrefetchContainer::IsPrefetchStale()`
  // and handle staleness: the expiration of `PrefetchCacheableDuration()`
  // makes `PrefetchContainer::IsPrefetchStale()` `true`, while handles are not
  // updated upon the expiration and remain non-stale until e.g.
  // `PrefetchContainer` destruction.
  // TODO(crbug.com/551306029): Update this test when handle staleness also
  // updates upon `PrefetchCacheableDuration()` expiration.
  template <typename HandleOrContainerType>
  void TestCacheableDuration() {
    const GURL kUrl("https://a.test/1");
    auto [handle_or_container, prefetch_container] =
        MakeHandleFromEmbedder<HandleOrContainerType>(kUrl);

    scoped_refptr<const PrefetchStalenessAtomicState> staleness_atomic_state;
    if constexpr (std::is_same_v<HandleOrContainerType, PrefetchContainer>) {
      staleness_atomic_state = prefetch_container->GetStalenessAtomicState();
    }

    MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                        /*use_prefetch_proxy=*/false, /*headers=*/{},
                        kHTMLBody);
    ASSERT_TRUE(prefetch_container);
    ASSERT_EQ(prefetch_container->GetLoadState(),
              PrefetchContainer::LoadState::kCompleted);
    CheckIsStale(*handle_or_container, false);

    task_environment()->FastForwardBy(2 * PrefetchCacheableDuration());
    ASSERT_TRUE(prefetch_container);
    // `PrefetchContainer::IsPrefetchStale()` reflects the expiration.
    EXPECT_TRUE(prefetch_container->IsPrefetchStale());
    if constexpr (std::is_same_v<HandleOrContainerType, PrefetchContainer>) {
      EXPECT_FALSE(staleness_atomic_state->IsStale());
    } else {
      // Handles remain non-stale (not notified of expiration).
      CheckIsStale(*handle_or_container, false);
    }

    Evict(prefetch_container);
    if constexpr (std::is_same_v<HandleOrContainerType, PrefetchContainer>) {
      EXPECT_TRUE(staleness_atomic_state->IsStale());
    } else {
      // Handles still reflect the container destruction.
      CheckIsStale(*handle_or_container, true);
    }
  }
};

INSTANTIATE_TEST_SUITE_P(,
                         PrefetchServiceIsPrefetchStaleTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       PrefetchHandle_NotStaleWhenCompleted) {
  TestNotStaleWhenCompleted<PrefetchHandle>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       CrossThreadPrefetchHandle_NotStaleWhenCompleted) {
  TestNotStaleWhenCompleted<CrossThreadPrefetchHandle>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       PrefetchContainer_NotStaleWhenCompleted) {
  TestNotStaleWhenCompleted<PrefetchContainer>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       PrefetchHandle_MergedDuplicateRequest) {
  TestMergedDuplicateRequest<PrefetchHandle>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       CrossThreadPrefetchHandle_MergedDuplicateRequest) {
  TestMergedDuplicateRequest<CrossThreadPrefetchHandle>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       PrefetchHandle_SynchronouslyIneligible) {
  TestSynchronouslyIneligible<PrefetchHandle>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       CrossThreadPrefetchHandle_SynchronouslyIneligible) {
  TestSynchronouslyIneligible<CrossThreadPrefetchHandle>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       PrefetchContainer_SynchronouslyIneligible) {
  TestSynchronouslyIneligible<PrefetchContainer>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       PrefetchHandle_BecomesStaleOnFailure) {
  TestBecomesStaleOnFailure<PrefetchHandle>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       CrossThreadPrefetchHandle_BecomesStaleOnFailure) {
  TestBecomesStaleOnFailure<CrossThreadPrefetchHandle>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       PrefetchContainer_BecomesStaleOnFailure) {
  TestBecomesStaleOnFailure<PrefetchContainer>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       PrefetchHandle_BecomesStaleOnDestruction) {
  TestBecomesStaleOnDestruction<PrefetchHandle>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       CrossThreadPrefetchHandle_BecomesStaleOnDestruction) {
  TestBecomesStaleOnDestruction<CrossThreadPrefetchHandle>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       PrefetchContainer_BecomesStaleOnDestruction) {
  const GURL kUrl("https://a.test/1");
  base::WeakPtr<PrefetchContainer> prefetch_container =
      MakeHandleFromEmbedder<PrefetchContainer>(kUrl).second;
  scoped_refptr<const PrefetchStalenessAtomicState> staleness_atomic_state =
      prefetch_container->GetStalenessAtomicState();
  ASSERT_TRUE(staleness_atomic_state);

  Evict(prefetch_container);
  EXPECT_TRUE(staleness_atomic_state->IsStale());
}

TEST_P(PrefetchServiceIsPrefetchStaleTest, PrefetchHandle_CacheableDuration) {
  TestCacheableDuration<PrefetchHandle>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       CrossThreadPrefetchHandle_CacheableDuration) {
  TestCacheableDuration<CrossThreadPrefetchHandle>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       PrefetchContainer_CacheableDuration) {
  TestCacheableDuration<PrefetchContainer>();
}

TEST_P(PrefetchServiceIsPrefetchStaleTest,
       CrossThreadPrefetchHandle_MovedFrom) {
  const GURL kUrl("https://a.test/1");
  auto [handle, prefetch_container] =
      MakeHandleFromEmbedder<CrossThreadPrefetchHandle>(kUrl);

  // Move construction: moved-from handle is stale while moved-to stays active.
  CrossThreadPrefetchHandle moved_handle(std::move(*handle));
  CheckIsStale(*handle, true);  // NOLINT(bugprone-use-after-move)
  CheckIsStale(moved_handle, false);

  // Move assignment: moved-from handle becomes stale while moved-to continues
  // tracking live `false` -> `true` transitions.
  *handle = std::move(moved_handle);
  CheckIsStale(moved_handle, true);  // NOLINT(bugprone-use-after-move)
  CheckIsStale(*handle, false);

  Evict(prefetch_container);
  CheckIsStale(*handle, true);
  CheckIsStale(moved_handle, true);  // NOLINT(bugprone-use-after-move)
}

// Tests that the prefetch eviction for eligible but not started triggers (i.e.
// `PreloadingAttempt`'s `PreloadingHoldbackStatus` is `kUnspecified`) causes no
// crash. This is a regression test of crbug.com/404703517.
TEST_P(PrefetchServiceTest, PrefetchEvictionForEligibleButNotStartedPrefetch) {
  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const auto url_1 = GURL("https://example.com/one");
  const auto url_2 = GURL("https://example.com/two");
  auto candidate_1 = blink::mojom::SpeculationCandidate::New();
  candidate_1->tags = {std::nullopt};
  candidate_1->url = url_1;
  candidate_1->action = blink::mojom::SpeculationAction::kPrefetch;
  candidate_1->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  candidate_1->referrer = blink::mojom::Referrer::New();
  auto candidate_2 = candidate_1.Clone();
  candidate_2->url = url_2;

  // Send `candidate_1` and `candidate_2`.
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(candidate_1.Clone());
  candidates.push_back(candidate_2.Clone());
  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> prefetch_container1, prefetch_container2;
  std::tie(std::ignore, prefetch_container1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(MainDocumentToken(), url_1))[0];
  std::tie(std::ignore, prefetch_container2) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(MainDocumentToken(), url_2))[0];

  // `candidate_1` should be started, while `candidate_2` stays in a queue.
  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);

  // Try to evict.
  prefetch_service().EvictPrefetchesForBrowsingDataRemoval(
      BrowsingDataFilterBuilder::Create(
          BrowsingDataFilterBuilder::Mode::kPreserve)
          ->BuildStorageKeyFilter(),
      PrefetchStatus::kPrefetchEvictedAfterBrowsingDataRemoved);

  // - `candidate_1` should have `PreloadingEligibility::kEligible`,
  //   `PreloadingHoldbackStatus::kAllowed` and
  //   `PreloadingTriggeringOutcome::kFailure` as
  //   `kPrefetchEvictedAfterBrowsingDataRemoved`.
  // - `candidate_2` should have `PreloadingEligibility::kEligible` but
  //   `PreloadingHoldbackStatus::kUnspecified` (as the holdback status will be
  //   determined when the prefetch is actually started) and
  //   `PreloadingTriggeringOutcome::kUnspecified`.
  {
    const auto source_id = ForceLogsUploadAndGetUkmId();
    auto actual_attempts = test_ukm_recorder()->GetEntries(
        ukm::builders::Preloading_Attempt::kEntryName,
        test::GetPreloadingAttemptUkmMetrics());
    ASSERT_EQ(actual_attempts.size(), 2u);
    std::vector<ukm::TestUkmRecorder::HumanReadableUkmEntry> expected_attempts =
        {attempt_entry_builder()->BuildEntry(
             source_id, PreloadingType::kPrefetch,
             PreloadingEligibility::kEligible,
             PreloadingHoldbackStatus::kAllowed,
             PreloadingTriggeringOutcome::kFailure,
             ToPreloadingFailureReason(
                 PrefetchStatus::kPrefetchEvictedAfterBrowsingDataRemoved),
             /*accurate=*/false,
             /*ready_time=*/std::nullopt,
             blink::mojom::SpeculationEagerness::kImmediate),
         attempt_entry_builder()->BuildEntry(
             source_id, PreloadingType::kPrefetch,
             PreloadingEligibility::kEligible,
             PreloadingHoldbackStatus::kUnspecified,
             PreloadingTriggeringOutcome::kUnspecified,
             PreloadingFailureReason::kUnspecified,
             /*accurate=*/false,
             /*ready_time=*/std::nullopt,
             blink::mojom::SpeculationEagerness::kImmediate)};
    ASSERT_THAT(actual_attempts,
                testing::UnorderedElementsAreArray(expected_attempts))
        << test::ActualVsExpectedUkmEntriesToString(actual_attempts,
                                                    expected_attempts);
  }
}

// Tests that the prefetch eviction during eligiblity check (i.e.
// `PreloadingAttempt`'s `PreloadingEligibility` is `kUnspecified`) causes no
// crash. This is a regression test of crbug.com/404703517.
TEST_P(PrefetchServiceTest, PrefetchEvictionDuringEligiblityCheck) {
  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  // Pause the elibility check.
  PrefetchServiceInjectedEligibilityCheckFuture
      eligibility_check_callback_future(prefetch_service());

  const auto url_1 = GURL("https://example.com/one");
  auto candidate_1 = blink::mojom::SpeculationCandidate::New();
  candidate_1->tags = {std::nullopt};
  candidate_1->url = url_1;
  candidate_1->action = blink::mojom::SpeculationAction::kPrefetch;
  candidate_1->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  candidate_1->referrer = blink::mojom::Referrer::New();

  // Send `candidate_1`.
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(candidate_1.Clone());
  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> prefetch_container1;
  std::tie(std::ignore, prefetch_container1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(MainDocumentToken(), url_1))[0];

  // `candidate_1` should be on a way of eligibility check.
  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kNotStarted);

  // Try to evict.
  prefetch_service().EvictPrefetchesForBrowsingDataRemoval(
      BrowsingDataFilterBuilder::Create(
          BrowsingDataFilterBuilder::Mode::kPreserve)
          ->BuildStorageKeyFilter(),
      PrefetchStatus::kPrefetchEvictedAfterBrowsingDataRemoved);
  {
    const auto source_id = ForceLogsUploadAndGetUkmId();
    auto actual_attempts = test_ukm_recorder()->GetEntries(
        ukm::builders::Preloading_Attempt::kEntryName,
        test::GetPreloadingAttemptUkmMetrics());
    ASSERT_EQ(actual_attempts.size(), 1u);
    std::vector<ukm::TestUkmRecorder::HumanReadableUkmEntry> expected_attempts =
        {attempt_entry_builder()->BuildEntry(
            source_id, PreloadingType::kPrefetch,
            PreloadingEligibility::kUnspecified,
            PreloadingHoldbackStatus::kUnspecified,
            PreloadingTriggeringOutcome::kUnspecified,
            PreloadingFailureReason::kUnspecified,
            /*accurate=*/false,
            /*ready_time=*/std::nullopt,
            blink::mojom::SpeculationEagerness::kImmediate)};
    ASSERT_THAT(actual_attempts,
                testing::UnorderedElementsAreArray(expected_attempts))
        << test::ActualVsExpectedUkmEntriesToString(actual_attempts,
                                                    expected_attempts);
  }

  // Resume the elibility check (currently this is just to satisfy the preferred
  // invariant that `PrefetchService::OnGotEligibility*()` is always called for
  // each eligibility check.
  eligibility_check_callback_future->Take().Run(
      PreloadingEligibility::kEligible);
}

// Tests that the prefetch eviction during eligiblity check, particularly during
// proxy lookup.
TEST_P(PrefetchServiceTest, PrefetchEvictionDuringProxyLookup) {
  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  // Pause the elibility check at proxy lookup. The content of `proxy_info` is
  // not used anyway.
  net::ProxyInfo proxy_info;
  proxy_info.UseNamedProxy("proxy.com");
  TestNetworkContext network_context_for_proxy_lookup(
      proxy_info, /*manually_unblock_proxy_lookup=*/true);
  PrefetchService::SetNetworkContextForProxyLookupForTesting(
      &network_context_for_proxy_lookup);

  // The URL is cross-site to trigger proxy lookup.
  const auto url_1 = GURL("https://cross-site.example.org/one");
  auto candidate_1 = blink::mojom::SpeculationCandidate::New();
  candidate_1->tags = {std::nullopt};
  candidate_1->url = url_1;
  candidate_1->action = blink::mojom::SpeculationAction::kPrefetch;
  candidate_1->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  candidate_1->referrer = blink::mojom::Referrer::New();

  // Send `candidate_1`.
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(candidate_1.Clone());
  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> prefetch_container1;
  std::tie(std::ignore, prefetch_container1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(MainDocumentToken(), url_1))[0];

  // `candidate_1` should be on a way of eligibility check.
  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kNotStarted);

  // Try to evict.
  prefetch_service().EvictPrefetchesForBrowsingDataRemoval(
      BrowsingDataFilterBuilder::Create(
          BrowsingDataFilterBuilder::Mode::kPreserve)
          ->BuildStorageKeyFilter(),
      PrefetchStatus::kPrefetchEvictedAfterBrowsingDataRemoved);
  {
    const auto source_id = ForceLogsUploadAndGetUkmId();
    auto actual_attempts = test_ukm_recorder()->GetEntries(
        ukm::builders::Preloading_Attempt::kEntryName,
        test::GetPreloadingAttemptUkmMetrics());
    ASSERT_EQ(actual_attempts.size(), 1u);
    std::vector<ukm::TestUkmRecorder::HumanReadableUkmEntry> expected_attempts =
        {attempt_entry_builder()->BuildEntry(
            source_id, PreloadingType::kPrefetch,
            PreloadingEligibility::kUnspecified,
            PreloadingHoldbackStatus::kUnspecified,
            PreloadingTriggeringOutcome::kUnspecified,
            PreloadingFailureReason::kUnspecified,
            /*accurate=*/false,
            /*ready_time=*/std::nullopt,
            blink::mojom::SpeculationEagerness::kImmediate)};
    ASSERT_THAT(actual_attempts,
                testing::UnorderedElementsAreArray(expected_attempts))
        << test::ActualVsExpectedUkmEntriesToString(actual_attempts,
                                                    expected_attempts);
  }

  // Resume the elibility check, to confirm the proxy lookup completion after
  // `PrefetchContainer` destruction is no-op.
  network_context_for_proxy_lookup.UnblockProxyLookup();

  PrefetchService::SetNetworkContextForProxyLookupForTesting(nullptr);
}

// Tests that the prefetch eviction for heldback triggers causes no crash. This
// is a regression test of crbug.com/404703517.
TEST_P(PrefetchServiceTest, PrefetchEvictionWhenHoldback) {
  content::test::PreloadingConfigOverride preloading_config_override;
  preloading_config_override.SetHoldback(
      PreloadingType::kPrefetch,
      content_preloading_predictor::kSpeculationRules, true);

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const auto url_1 = GURL("https://example.com/one");
  auto candidate_1 = blink::mojom::SpeculationCandidate::New();
  candidate_1->tags = {std::nullopt};
  candidate_1->url = url_1;
  candidate_1->action = blink::mojom::SpeculationAction::kPrefetch;
  candidate_1->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  candidate_1->referrer = blink::mojom::Referrer::New();

  // Send `candidate_1`.
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(candidate_1.Clone());
  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> prefetch_container1;
  std::tie(std::ignore, prefetch_container1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(MainDocumentToken(), url_1))[0];
  task_environment()->RunUntilIdle();

  // `candidate_1` should be failed as heldback
  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kFailedHeldback);

  // Try to evict.
  prefetch_service().EvictPrefetchesForBrowsingDataRemoval(
      BrowsingDataFilterBuilder::Create(
          BrowsingDataFilterBuilder::Mode::kPreserve)
          ->BuildStorageKeyFilter(),
      PrefetchStatus::kPrefetchEvictedAfterBrowsingDataRemoved);
  {
    const auto source_id = ForceLogsUploadAndGetUkmId();
    auto actual_attempts = test_ukm_recorder()->GetEntries(
        ukm::builders::Preloading_Attempt::kEntryName,
        test::GetPreloadingAttemptUkmMetrics());
    ASSERT_EQ(actual_attempts.size(), 1u);
    std::vector<ukm::TestUkmRecorder::HumanReadableUkmEntry> expected_attempts =
        {attempt_entry_builder()->BuildEntry(
            source_id, PreloadingType::kPrefetch,
            PreloadingEligibility::kEligible,
            PreloadingHoldbackStatus::kHoldback,
            PreloadingTriggeringOutcome::kUnspecified,
            PreloadingFailureReason::kUnspecified,
            /*accurate=*/false,
            /*ready_time=*/std::nullopt,
            blink::mojom::SpeculationEagerness::kImmediate)};
    ASSERT_THAT(actual_attempts,
                testing::UnorderedElementsAreArray(expected_attempts))
        << test::ActualVsExpectedUkmEntriesToString(actual_attempts,
                                                    expected_attempts);
  }
}

class PrefetchServiceLimitsTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<PrefetchRearchParam> {
 public:
  PrefetchServiceLimitsTest() : WithPrefetchRearchParam(GetParam()) {}

  void SetUp() override {
    PrefetchServiceTestBase::SetUp();

    if (base::FeatureList::IsEnabled(
            features::kPrefetchOffTheMainThreadForceForTesting)) {
      GTEST_SKIP() << "Prefetch limit doesn't work for PrePrefetch";
    }
  }

  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
  }

  PrefetchServingHandle CompletePrefetch(
      GURL url,
      blink::mojom::SpeculationEagerness eagerness) {
    MakePrefetchOnMainFrame(
        url, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                          /*use_prefetch_proxy=*/false, eagerness));
    return CompleteExistingPrefetch(
        url, {.expected_priority = ExpectedPriorityForEagerness(eagerness)});
  }

  // Unlike the above method, this expects the prefetch for |url| to have
  // already been triggered.
  PrefetchServingHandle CompleteExistingPrefetch(
      GURL url,
      const VerifyCommonRequestStateOptions& common_options = {}) {
    VerifyCommonRequestState(url, common_options);
    MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                        /*use_prefetch_proxy=*/false,
                        {{"X-Testing", "Hello World"}}, kHTMLBody);
    NavigateInitiatedByRenderer(url);
    return GetPrefetchToServe(url);
  }
};

INSTANTIATE_TEST_SUITE_P(ParametrizedTests,
                         PrefetchServiceLimitsTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

TEST_P(PrefetchServiceLimitsTest,
       NonImmediatePrefetchAllowedWhenImmediateLimitIsReached) {
  const GURL url_over_limit = GURL("https://example.com/over_limit");
  const GURL url_conservative = GURL("https://example.com/conservative");

  NavigateAndCommit(GURL("https://example.com"));

  MakePrefetchService(std::make_unique<
                      testing::NiceMock<MockPrefetchServiceDelegate>>());

  for (int i = 0; i < kMaxNumberOfImmediatePrefetchesPerPage; ++i) {
    const GURL url("https://example.com/" + base::NumberToString(i));
    ASSERT_TRUE(
        CompletePrefetch(url, blink::mojom::SpeculationEagerness::kImmediate));
  }

  // Note: |url_over_limit| is not prefetched as the limit for immediate
  // prefetches has been reached.
  MakePrefetchOnMainFrame(
      url_over_limit,
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate));
  EXPECT_EQ(RequestCount(), 0);
  NavigateInitiatedByRenderer(url_over_limit);
  ASSERT_FALSE(GetPrefetchToServe(url_over_limit));

  // We can still prefetch |url_conservative| as it is a conservative prefetch.
  auto non_immediate_prefetch = CompletePrefetch(
      url_conservative, blink::mojom::SpeculationEagerness::kConservative);
  ASSERT_TRUE(non_immediate_prefetch);
  EXPECT_EQ(non_immediate_prefetch.GetPrefetchStatus(),
            PrefetchStatus::kPrefetchSuccessful);

}

TEST_P(PrefetchServiceLimitsTest, NonImmediatePrefetchEvictedAtLimit) {
  const GURL url_1 = GURL("https://example.com/one");
  const GURL url_2 = GURL("https://example.com/two");
  const GURL url_3 = GURL("https://example.com/three");
  const GURL url_4 = GURL("https://example.com/four");

  NavigateAndCommit(GURL("https://example.com"));

  // This test is written to assume this specific limit and will need
  // modification if it changes.
  ASSERT_EQ(kMaxNumberOfConservativePrefetchesPerPage, 2);

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  base::MockRepeatingCallback<void(const GURL& url)> mock_destruction_callback;
  EXPECT_CALL(mock_destruction_callback, Run(url_1)).Times(1);
  EXPECT_CALL(mock_destruction_callback, Run(url_2)).Times(1);
  PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh())
      ->SetPrefetchDestructionCallback(mock_destruction_callback.Get());

  auto prefetch_1 = CompletePrefetch(
      url_1, blink::mojom::SpeculationEagerness::kConservative);
  ASSERT_TRUE(prefetch_1);
  EXPECT_EQ(prefetch_1.GetPrefetchStatus(),
            PrefetchStatus::kPrefetchSuccessful);

  auto prefetch_2 = CompletePrefetch(
      url_2, blink::mojom::SpeculationEagerness::kConservative);
  ASSERT_TRUE(prefetch_2);
  EXPECT_EQ(prefetch_2.GetPrefetchStatus(),
            PrefetchStatus::kPrefetchSuccessful);
  ASSERT_TRUE(prefetch_1);

  auto prefetch_3 = CompletePrefetch(
      url_3, blink::mojom::SpeculationEagerness::kConservative);
  ASSERT_TRUE(prefetch_3);
  EXPECT_EQ(prefetch_3.GetPrefetchStatus(),
            PrefetchStatus::kPrefetchSuccessful);
  // Prefetch for |url_1| should have been evicted to allow a prefetch of
  // |url_3|.
  ASSERT_FALSE(prefetch_1);
  ASSERT_TRUE(prefetch_2);

  auto prefetch_4 = CompletePrefetch(
      url_4, blink::mojom::SpeculationEagerness::kConservative);
  ASSERT_TRUE(prefetch_4);
  EXPECT_EQ(prefetch_4.GetPrefetchStatus(),
            PrefetchStatus::kPrefetchSuccessful);
  // Prefetch for |url_2| should have been evicted to allow a prefetch of
  // |url_4|.
  ASSERT_FALSE(prefetch_2);
  ASSERT_TRUE(prefetch_3);

  // The first and second prefetches should have failure reason set to
  // 'kPrefetchEvicted'.
  {
    const auto source_id = ForceLogsUploadAndGetUkmId();
    auto actual_attempts = test_ukm_recorder()->GetEntries(
        ukm::builders::Preloading_Attempt::kEntryName,
        test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(actual_attempts.size(), 4u);

    std::vector<ukm::TestUkmRecorder::HumanReadableUkmEntry> expected_attempts =
        {attempt_entry_builder()->BuildEntry(
             source_id, PreloadingType::kPrefetch,
             PreloadingEligibility::kEligible,
             PreloadingHoldbackStatus::kAllowed,
             PreloadingTriggeringOutcome::kFailure,
             ToPreloadingFailureReason(
                 content::PrefetchStatus::kPrefetchEvictedForNewerPrefetch),
             /*accurate=*/true,
             /*ready_time=*/
             base::ScopedMockElapsedTimersForTest::kMockElapsedTime,
             blink::mojom::SpeculationEagerness::kConservative),
         attempt_entry_builder()->BuildEntry(
             source_id, PreloadingType::kPrefetch,
             PreloadingEligibility::kEligible,
             PreloadingHoldbackStatus::kAllowed,
             PreloadingTriggeringOutcome::kFailure,
             ToPreloadingFailureReason(
                 content::PrefetchStatus::kPrefetchEvictedForNewerPrefetch),
             /*accurate=*/true,
             /*ready_time=*/
             base::ScopedMockElapsedTimersForTest::kMockElapsedTime,
             blink::mojom::SpeculationEagerness::kConservative),
         attempt_entry_builder()->BuildEntry(
             source_id, PreloadingType::kPrefetch,
             PreloadingEligibility::kEligible,
             PreloadingHoldbackStatus::kAllowed,
             PreloadingTriggeringOutcome::kReady,
             PreloadingFailureReason::kUnspecified,
             /*accurate=*/true,
             /*ready_time=*/
             base::ScopedMockElapsedTimersForTest::kMockElapsedTime,
             blink::mojom::SpeculationEagerness::kConservative),
         attempt_entry_builder()->BuildEntry(
             source_id, PreloadingType::kPrefetch,
             PreloadingEligibility::kEligible,
             PreloadingHoldbackStatus::kAllowed,
             PreloadingTriggeringOutcome::kReady,
             PreloadingFailureReason::kUnspecified,
             /*accurate=*/true,
             /*ready_time=*/
             base::ScopedMockElapsedTimersForTest::kMockElapsedTime,
             blink::mojom::SpeculationEagerness::kConservative)};
    EXPECT_THAT(actual_attempts,
                testing::UnorderedElementsAreArray(expected_attempts))
        << test::ActualVsExpectedUkmEntriesToString(actual_attempts,
                                                    expected_attempts);
  }
}

TEST_P(PrefetchServiceLimitsTest, PrefetchWithNoCandidateIsNotStarted) {
  const GURL url_1 = GURL("https://example.com/one");
  const GURL url_2 = GURL("https://example.com/two");
  const GURL url_3 = GURL("https://example.com/three");

  NavigateAndCommit(GURL("https://example.com"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  auto candidate_1 = blink::mojom::SpeculationCandidate::New();
  candidate_1->tags = {std::nullopt};
  candidate_1->url = url_1;
  candidate_1->action = blink::mojom::SpeculationAction::kPrefetch;
  candidate_1->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  candidate_1->referrer = blink::mojom::Referrer::New();
  auto candidate_2 = candidate_1.Clone();
  candidate_2->url = url_2;
  auto candidate_3 = candidate_1.Clone();
  candidate_3->url = url_3;

  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());
  ASSERT_TRUE(prefetch_document_manager);

  base::MockRepeatingCallback<void(const GURL& url)> mock_destruction_callback;
  EXPECT_CALL(mock_destruction_callback, Run(url_2)).Times(1);
  prefetch_document_manager->SetPrefetchDestructionCallback(
      mock_destruction_callback.Get());

  // Send 3 candidates to PrefetchDocumentManager.
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(candidate_1.Clone());
  candidates.push_back(candidate_2.Clone());
  candidates.push_back(candidate_3.Clone());
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();
  VerifyCommonRequestState(url_1);

  // Remove |url_2| from the list of candidates while a prefetch for |url_1| is
  // in progress.
  candidates.clear();
  candidates.push_back(candidate_1.Clone());
  candidates.push_back(candidate_3.Clone());
  prefetch_document_manager->ProcessCandidates(candidates);

  // Finish prefetch of |url_1|.
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);
  // PrefetchService skips |url_2| because its candidate was removed, and starts
  // prefetching |url_3| instead.
  VerifyCommonRequestState(url_3);
  // Finish prefetch of |url_2|.
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);
  // There should be no pending prefetch requests.
  EXPECT_EQ(RequestCount(), 0);
}

TEST_P(PrefetchServiceLimitsTest,
       InProgressPrefetchWithNoCandidateIsCancelled) {
  const GURL url_1 = GURL("https://example.com/one");
  const GURL url_2 = GURL("https://example.com/two");

  NavigateAndCommit(GURL("https://example.com"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  auto candidate_1 = blink::mojom::SpeculationCandidate::New();
  candidate_1->tags = {std::nullopt};
  candidate_1->url = url_1;
  candidate_1->action = blink::mojom::SpeculationAction::kPrefetch;
  candidate_1->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  candidate_1->referrer = blink::mojom::Referrer::New();
  auto candidate_2 = candidate_1.Clone();
  candidate_2->url = url_2;

  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());
  ASSERT_TRUE(prefetch_document_manager);

  base::MockRepeatingCallback<void(const GURL& url)> mock_destruction_callback;
  EXPECT_CALL(mock_destruction_callback, Run(url_1)).Times(1);
  prefetch_document_manager->SetPrefetchDestructionCallback(
      mock_destruction_callback.Get());

  // Send 2 candidates to PrefetchDocumentManager.
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(candidate_1.Clone());
  candidates.push_back(candidate_2.Clone());
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  // Prefetch for |url_1| should have started.
  VerifyCommonRequestState(url_1);

  // Remove |candidate_1|.
  candidates.clear();
  candidates.push_back(candidate_2.Clone());
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  // The prefetch for |url_1| should be cancelled, and prefetch for |url_2|
  // should have started.

  EXPECT_EQ(test_url_loader_factory_.pending_requests()->size(), 2u);
  // The client for the first request should be disconnected.
  EXPECT_FALSE(
      test_url_loader_factory_.GetPendingRequest(0)->client.is_connected());
  // Clears out first request.
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);
  VerifyCommonRequestState(url_2);
  NavigateInitiatedByRenderer(url_1);
  PrefetchServingHandle serving_handle = GetPrefetchToServe(url_1);
  EXPECT_FALSE(serving_handle);
}

TEST_P(PrefetchServiceLimitsTest, CompletedPrefetchWithNoCandidateIsEvicted) {
  const GURL url_1 = GURL("https://example.com/one");
  const GURL url_2 = GURL("https://example.com/two");
  const GURL url_3 = GURL("https://example.com/three");

  NavigateAndCommit(GURL("https://example.com"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  auto candidate_1 = blink::mojom::SpeculationCandidate::New();
  candidate_1->tags = {std::nullopt};
  candidate_1->url = url_1;
  candidate_1->action = blink::mojom::SpeculationAction::kPrefetch;
  candidate_1->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  candidate_1->referrer = blink::mojom::Referrer::New();
  auto candidate_2 = candidate_1.Clone();
  candidate_2->url = url_2;

  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());
  ASSERT_TRUE(prefetch_document_manager);

  base::MockRepeatingCallback<void(const GURL& url)> mock_destruction_callback;
  EXPECT_CALL(mock_destruction_callback, Run(url_1)).Times(1);
  prefetch_document_manager->SetPrefetchDestructionCallback(
      mock_destruction_callback.Get());

  // Send 2 candidates to PrefetchDocumentManager.
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(candidate_1.Clone());
  candidates.push_back(candidate_2.Clone());
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  // Complete prefetches for |url_1| and |url_2|.
  auto prefetch_1 = CompleteExistingPrefetch(url_1);
  ASSERT_TRUE(prefetch_1);
  auto prefetch_2 = CompleteExistingPrefetch(url_2);
  ASSERT_TRUE(prefetch_2);

  // Remove |candidate_1|.
  candidates.clear();
  candidates.push_back(candidate_2.Clone());
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();
  // |prefetch_1| should have been removed.
  EXPECT_FALSE(prefetch_1);
  EXPECT_TRUE(prefetch_2);
}

// Test to see if we can re-prefetch a url whose previous prefetch expired.
TEST_P(PrefetchServiceLimitsTest, PrefetchReset) {
  base::test::ScopedFeatureList scoped_feature_list;
  // Override `kPrefetchUseContentRefactor`.
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{features::kPrefetchUseContentRefactor,
        {{"ineligible_decoy_request_probability", "0"},
         {"prefetch_container_lifetime_s", "1"}}}},
      {});

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());

  const auto url = GURL("https://example.com/one");
  base::MockRepeatingCallback<void(const GURL& url)> mock_destruction_callback;
  EXPECT_CALL(mock_destruction_callback, Run(url)).Times(1);
  prefetch_document_manager->SetPrefetchDestructionCallback(
      mock_destruction_callback.Get());

  auto candidate = blink::mojom::SpeculationCandidate::New();
  candidate->tags = {std::nullopt};
  candidate->url = url;
  candidate->action = blink::mojom::SpeculationAction::kPrefetch;
  candidate->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  candidate->referrer = blink::mojom::Referrer::New();

  // Start and complete prefetch of |url|.
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(candidate.Clone());
  prefetch_document_manager->ProcessCandidates(candidates);
  auto prefetch = CompleteExistingPrefetch(url);
  ASSERT_TRUE(prefetch);
  EXPECT_EQ(prefetch.GetPrefetchStatus(), PrefetchStatus::kPrefetchSuccessful);

  // Fast forward by a second and expire |prefetch|.
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(prefetch);

  // Try reprefetching |url|.
  // TODO(crbug.com/40064525): Ideally this prefetch would be requeued
  // automatically.
  candidates.clear();
  candidates.push_back(candidate.Clone());
  prefetch_document_manager->ProcessCandidates(candidates);
  // Prefetch for |url| should have started again.
  VerifyCommonRequestState(url);

  {
    const auto source_id = ForceLogsUploadAndGetUkmId();
    auto actual_attempts = test_ukm_recorder()->GetEntries(
        ukm::builders::Preloading_Attempt::kEntryName,
        test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(actual_attempts.size(), 2u);
    std::vector<ukm::TestUkmRecorder::HumanReadableUkmEntry> expected_attempts =
        {attempt_entry_builder()->BuildEntry(
             source_id, PreloadingType::kPrefetch,
             PreloadingEligibility::kEligible,
             PreloadingHoldbackStatus::kAllowed,
             PreloadingTriggeringOutcome::kFailure,
             ToPreloadingFailureReason(PrefetchStatus::kPrefetchIsStale),
             /*accurate=*/true,
             /*ready_time=*/
             base::ScopedMockElapsedTimersForTest::kMockElapsedTime,
             blink::mojom::SpeculationEagerness::kImmediate),
         attempt_entry_builder()->BuildEntry(
             source_id, PreloadingType::kPrefetch,
             PreloadingEligibility::kEligible,
             PreloadingHoldbackStatus::kAllowed,
             PreloadingTriggeringOutcome::kRunning,
             PreloadingFailureReason::kUnspecified,
             /*accurate=*/false,
             /*ready_time=*/std::nullopt,
             blink::mojom::SpeculationEagerness::kImmediate)};
    EXPECT_THAT(actual_attempts,
                testing::UnorderedElementsAreArray(expected_attempts))
        << test::ActualVsExpectedUkmEntriesToString(actual_attempts,
                                                    expected_attempts);
  }
}

TEST_P(PrefetchServiceLimitsTest, NextPrefetchQueuedImmediatelyAfterReset) {
  base::test::ScopedFeatureList scoped_feature_list;
  // Override `kPrefetchUseContentRefactor`.
  scoped_feature_list.InitWithFeaturesAndParameters(
      {
          {features::kPrefetchUseContentRefactor,
           {{"ineligible_decoy_request_probability", "0"},
            {"prefetch_container_lifetime_s", "1"}}},
      },
      {});

  NavigateAndCommit(GURL("https://example.com"));

  MakePrefetchService(std::make_unique<
                      testing::NiceMock<MockPrefetchServiceDelegate>>());

  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());

  // Create kMaxNumberOfImmediatePrefetchesPerPage + 1 URLs to exceed the limit
  std::vector<GURL> urls;
  for (size_t i = 0; i < kMaxNumberOfImmediatePrefetchesPerPage + 1; ++i) {
    urls.emplace_back("https://example.com/" + base::NumberToString(i));
  }

  base::MockRepeatingCallback<void(const GURL& url)> mock_destruction_callback;
  // All URLs but the last will expire and be destroyed
  for (size_t i = 0; i < kMaxNumberOfImmediatePrefetchesPerPage; ++i) {
    EXPECT_CALL(mock_destruction_callback, Run(urls[i])).Times(1);
  }
  prefetch_document_manager->SetPrefetchDestructionCallback(
      mock_destruction_callback.Get());

  auto base_candidate = blink::mojom::SpeculationCandidate::New();
  base_candidate->tags = {std::nullopt};
  base_candidate->action = blink::mojom::SpeculationAction::kPrefetch;
  base_candidate->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  base_candidate->referrer = blink::mojom::Referrer::New();

  // Add all candidates (one more than the limit)
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  for (const auto& url : urls) {
    auto candidate = base_candidate.Clone();
    candidate->url = url;
    candidates.push_back(std::move(candidate));
  }
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  // Complete prefetches up to the limit
  std::vector<PrefetchServingHandle> prefetches;
  for (size_t i = 0; i < kMaxNumberOfImmediatePrefetchesPerPage; ++i) {
    auto prefetch = CompleteExistingPrefetch(urls[i]);
    ASSERT_TRUE(prefetch);
    EXPECT_EQ(prefetch.GetPrefetchStatus(),
              PrefetchStatus::kPrefetchSuccessful);
    prefetches.push_back(std::move(prefetch));
  }

  // The last URL should not be queued because we are at the limit
  EXPECT_EQ(RequestCount(), 0);

  // Fast forward by a second to expire the
  // kMaxNumberOfImmediatePrefetchesPerPage prefetches
  task_environment()->FastForwardBy(base::Seconds(1));
  for (auto& prefetch : prefetches) {
    EXPECT_FALSE(prefetch);
  }

  // The last URL should now be queued and prefetched
  VerifyCommonRequestState(urls[kMaxNumberOfImmediatePrefetchesPerPage]);
}

// Tests that the prefetch queue is not stuck when resetting the running
// prefetch during waiting its response. Regression test for
// crbug.com/400233773.
TEST_P(PrefetchServiceTest, PrefetchQueueNotStuckWhenResettingRunningPrefetch) {
  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const auto url_1 = GURL("https://example.com/one");
  const auto url_2 = GURL("https://example.com/two");
  auto handle_1 =
      MakePrefetchFromBrowserContext(url_1, std::nullopt, {}, nullptr);
  auto handle_2 =
      MakePrefetchFromBrowserContext(url_2, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> prefetch_container1, prefetch_container2;
  std::tie(std::ignore, prefetch_container1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_1))[0];
  std::tie(std::ignore, prefetch_container2) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_2))[0];

  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);

  // Reset the first prefetch during waiting its response. Note that it will
  // eventually destruct the loader.
  handle_1.reset();
  task_environment()->RunUntilIdle();

  EXPECT_FALSE(prefetch_container1);
  // https://crbug.com/400233773 is fixed.
  EXPECT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
}

TEST_P(PrefetchServiceLimitsTest, PrefetchFailsAndIsReset) {
  base::test::ScopedFeatureList scoped_feature_list;
  // Override `kPrefetchUseContentRefactor`.
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{features::kPrefetchUseContentRefactor,
        {{"ineligible_decoy_request_probability", "0"},
         {"prefetch_container_lifetime_s", "1"}}}},
      {});

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());

  const auto url = GURL("https://example.com/one");
  base::MockRepeatingCallback<void(const GURL& url)> mock_destruction_callback;
  EXPECT_CALL(mock_destruction_callback, Run(url)).Times(1);
  prefetch_document_manager->SetPrefetchDestructionCallback(
      mock_destruction_callback.Get());

  auto candidate = blink::mojom::SpeculationCandidate::New();
  candidate->tags = {std::nullopt};
  candidate->url = url;
  candidate->action = blink::mojom::SpeculationAction::kPrefetch;
  candidate->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  candidate->referrer = blink::mojom::Referrer::New();

  // Start prefetch of |url|.
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(candidate.Clone());
  prefetch_document_manager->ProcessCandidates(candidates);
  base::RunLoop().RunUntilIdle();
  VerifyCommonRequestState(url);
  MakeResponseAndWait(net::HTTP_OK, net::ERR_FAILED, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  // Fast forward by a second and expire existing PrefetchContainer.
  task_environment()->FastForwardBy(base::Seconds(1));
  // The failure reason recorded (failed due to net error) should not be
  // overwritten when the prefetch is timed out (marked as stale).
  ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kFailure,
                        .failure = ToPreloadingFailureReason(
                            PrefetchStatus::kPrefetchFailedNetError)});
  histogram_tester().ExpectUniqueSample("Preloading.Prefetch.PrefetchStatus",
                                        PrefetchStatus::kPrefetchFailedNetError,
                                        1);
}

TEST_P(PrefetchServiceLimitsTest, ImmediatePrefetchLimitIsDynamic) {
  // The test only makes sense with limits >=2
  ASSERT_GE(kMaxNumberOfImmediatePrefetchesPerPage, 2u);

  std::vector<GURL> urls;
  for (size_t i = 0; i < kMaxNumberOfImmediatePrefetchesPerPage + 1; ++i) {
    urls.emplace_back("https://example.com/" + base::NumberToString(i));
  }

  NavigateAndCommit(GURL("https://example.com"));

  MakePrefetchService(std::make_unique<
                      testing::NiceMock<MockPrefetchServiceDelegate>>());

  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());
  ASSERT_TRUE(prefetch_document_manager);

  base::MockRepeatingCallback<void(const GURL&)> destruction_cb;
  EXPECT_CALL(destruction_cb, Run(urls[0])).Times(1);
  EXPECT_CALL(destruction_cb, Run(urls[1])).Times(1);
  prefetch_document_manager->SetPrefetchDestructionCallback(
      destruction_cb.Get());

  auto base_candidate = blink::mojom::SpeculationCandidate::New();
  base_candidate->tags = {std::nullopt};
  base_candidate->action = blink::mojom::SpeculationAction::kPrefetch;
  base_candidate->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  base_candidate->referrer = blink::mojom::Referrer::New();

  // Send candidates up to the limit
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  for (size_t i = 0; i < kMaxNumberOfImmediatePrefetchesPerPage; ++i) {
    auto candidate = base_candidate.Clone();
    candidate->url = urls[i];
    candidates.push_back(std::move(candidate));
  }
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  // Complete all prefetches up to the limit
  std::vector<PrefetchServingHandle> prefetches;
  for (size_t i = 0; i < kMaxNumberOfImmediatePrefetchesPerPage; ++i) {
    auto prefetch = CompleteExistingPrefetch(urls[i]);
    ASSERT_TRUE(prefetch);
    EXPECT_EQ(prefetch.GetPrefetchStatus(),
              PrefetchStatus::kPrefetchSuccessful);
    prefetches.push_back(std::move(prefetch));
  }

  // Process candidates for urls[1] through
  // urls[kMaxNumberOfImmediatePrefetchesPerPage]
  candidates.clear();
  for (size_t i = 1; i < kMaxNumberOfImmediatePrefetchesPerPage + 1; ++i) {
    auto candidate = base_candidate.Clone();
    candidate->url = urls[i];
    candidates.push_back(std::move(candidate));
  }
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  // The new prefetch should succeed, and the 0th should be evicted
  auto prefetch_extra =
      CompleteExistingPrefetch(urls[kMaxNumberOfImmediatePrefetchesPerPage]);
  ASSERT_TRUE(prefetch_extra);
  EXPECT_EQ(prefetch_extra.GetPrefetchStatus(),
            PrefetchStatus::kPrefetchSuccessful);
  EXPECT_FALSE(prefetches[0]);  // 0th prefetch should be evicted
  for (size_t i = 1; i < kMaxNumberOfImmediatePrefetchesPerPage; ++i) {
    EXPECT_TRUE(prefetches[i]);  // Others should still be valid
  }

  // Now process candidates for urls[0] through
  // urls[kMaxNumberOfImmediatePrefetchesPerPage] (which will exceed the limit)
  candidates.clear();
  for (size_t i = 0; i < kMaxNumberOfImmediatePrefetchesPerPage + 1; ++i) {
    auto candidate = base_candidate.Clone();
    candidate->url = urls[i];
    candidates.push_back(std::move(candidate));
  }
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  // Should not reprefetch urls[0] because we are at the limit
  EXPECT_EQ(RequestCount(), 0);

  // Now process candidates for urls[0] plus urls[2] through
  // urls[kMaxNumberOfImmediatePrefetchesPerPage] (back under the limit)
  candidates.clear();
  for (size_t i = 0; i < kMaxNumberOfImmediatePrefetchesPerPage + 1; ++i) {
    if (i != 1) {
      auto candidate = base_candidate.Clone();
      candidate->url = urls[i];
      candidates.push_back(std::move(candidate));
    }
  }
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  // Now urls[0] should be prefetched successfully, and urls[1] evicted
  auto prefetch_0_new = CompleteExistingPrefetch(urls[0]);
  ASSERT_TRUE(prefetch_0_new);
  EXPECT_EQ(prefetch_0_new.GetPrefetchStatus(),
            PrefetchStatus::kPrefetchSuccessful);
  EXPECT_FALSE(prefetches[1]);
  for (size_t i = 2; i < kMaxNumberOfImmediatePrefetchesPerPage; ++i) {
    EXPECT_TRUE(prefetches[i]);  // Others should still be valid
  }

  // Verify UKM entries
  {
    const auto source_id = ForceLogsUploadAndGetUkmId();
    auto actual_attempts = test_ukm_recorder()->GetEntries(
        ukm::builders::Preloading_Attempt::kEntryName,
        test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(actual_attempts.size(),
              kMaxNumberOfImmediatePrefetchesPerPage + 2);

    std::vector<ukm::TestUkmRecorder::HumanReadableUkmEntry> expected_attempts;

    // urls[0], attempt #1 (evicted)
    expected_attempts.push_back(attempt_entry_builder()->BuildEntry(
        source_id, PreloadingType::kPrefetch, PreloadingEligibility::kEligible,
        PreloadingHoldbackStatus::kAllowed,
        PreloadingTriggeringOutcome::kFailure,
        ToPreloadingFailureReason(
            content::PrefetchStatus::kPrefetchEvictedAfterCandidateRemoved),
        /*accurate=*/true,
        /*ready_time=*/
        base::ScopedMockElapsedTimersForTest::kMockElapsedTime,
        blink::mojom::SpeculationEagerness::kImmediate));

    // urls[1] (evicted)
    expected_attempts.push_back(attempt_entry_builder()->BuildEntry(
        source_id, PreloadingType::kPrefetch, PreloadingEligibility::kEligible,
        PreloadingHoldbackStatus::kAllowed,
        PreloadingTriggeringOutcome::kFailure,
        ToPreloadingFailureReason(
            content::PrefetchStatus::kPrefetchEvictedAfterCandidateRemoved),
        /*accurate=*/true,
        /*ready_time=*/
        base::ScopedMockElapsedTimersForTest::kMockElapsedTime,
        blink::mojom::SpeculationEagerness::kImmediate));

    // urls[2] through urls[kMaxNumberOfImmediatePrefetchesPerPage-1] (ready)
    for (size_t i = 2; i < kMaxNumberOfImmediatePrefetchesPerPage; ++i) {
      expected_attempts.push_back(attempt_entry_builder()->BuildEntry(
          source_id, PreloadingType::kPrefetch,
          PreloadingEligibility::kEligible, PreloadingHoldbackStatus::kAllowed,
          PreloadingTriggeringOutcome::kReady,
          PreloadingFailureReason::kUnspecified,
          /*accurate=*/true,
          /*ready_time=*/
          base::ScopedMockElapsedTimersForTest::kMockElapsedTime,
          blink::mojom::SpeculationEagerness::kImmediate));
    }

    // urls[kMaxNumberOfImmediatePrefetchesPerPage] (ready)
    expected_attempts.push_back(attempt_entry_builder()->BuildEntry(
        source_id, PreloadingType::kPrefetch, PreloadingEligibility::kEligible,
        PreloadingHoldbackStatus::kAllowed, PreloadingTriggeringOutcome::kReady,
        PreloadingFailureReason::kUnspecified,
        /*accurate=*/true,
        /*ready_time=*/
        base::ScopedMockElapsedTimersForTest::kMockElapsedTime,
        blink::mojom::SpeculationEagerness::kImmediate));

    // urls[0], attempt #2 (ready)
    expected_attempts.push_back(attempt_entry_builder()->BuildEntry(
        source_id, PreloadingType::kPrefetch, PreloadingEligibility::kEligible,
        PreloadingHoldbackStatus::kAllowed, PreloadingTriggeringOutcome::kReady,
        PreloadingFailureReason::kUnspecified,
        /*accurate=*/true,
        /*ready_time=*/
        base::ScopedMockElapsedTimersForTest::kMockElapsedTime,
        blink::mojom::SpeculationEagerness::kImmediate));

    EXPECT_THAT(actual_attempts,
                testing::UnorderedElementsAreArray(expected_attempts))
        << test::ActualVsExpectedUkmEntriesToString(actual_attempts,
                                                    expected_attempts);
  }
}

TEST_P(PrefetchServiceLimitsTest, RemoveCandidateForFailedPrefetch) {
  const GURL url = GURL("https://example.com/one");

  NavigateAndCommit(GURL("https://example.com"));

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  auto candidate = blink::mojom::SpeculationCandidate::New();
  candidate->tags = {std::nullopt};
  candidate->url = url;
  candidate->action = blink::mojom::SpeculationAction::kPrefetch;
  candidate->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  candidate->referrer = blink::mojom::Referrer::New();

  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());
  ASSERT_TRUE(prefetch_document_manager);

  base::MockRepeatingCallback<void(const GURL& url)> mock_destruction_callback;
  EXPECT_CALL(mock_destruction_callback, Run(url)).Times(1);
  prefetch_document_manager->SetPrefetchDestructionCallback(
      mock_destruction_callback.Get());

  // Send canadidate to PrefetchDocumentManager.
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(candidate.Clone());
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  // Prefetch for |url| should have started.
  VerifyCommonRequestState(url);
  // Send error response for prefetch of |url|
  MakeResponseAndWait(net::HTTP_OK, net::ERR_FAILED, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  // Remove |candidate|.
  candidates.clear();
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kFailure,
                        .failure = ToPreloadingFailureReason(
                            PrefetchStatus::kPrefetchFailedNetError)});
}

blink::UserAgentMetadata GetFakeUserAgentMetadata() {
  blink::UserAgentMetadata metadata;
  metadata.brand_version_list.emplace_back("fake", "42");
  metadata.brand_full_version_list.emplace_back("fake", "42.0.1701.99");
  metadata.full_version = "42.0.1701.99";
  return metadata;
}

class PrefetchServiceClientHintsTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<PrefetchRearchParam> {
 public:
  PrefetchServiceClientHintsTest() : WithPrefetchRearchParam(GetParam()) {}

  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
  }

 protected:
  std::unique_ptr<BrowserContext> CreateBrowserContext() override {
    auto browser_context = PrefetchServiceTestBase::CreateBrowserContext();
    TestBrowserContext::FromBrowserContext(browser_context.get())
        ->SetClientHintsControllerDelegate(&client_hints_controller_delegate_);
    return browser_context;
  }

  MockClientHintsControllerDelegate& client_hints_controller_delegate() {
    return client_hints_controller_delegate_;
  }

 private:
  MockClientHintsControllerDelegate client_hints_controller_delegate_{
      GetFakeUserAgentMetadata()};
};

INSTANTIATE_TEST_SUITE_P(ParametrizedTests,
                         PrefetchServiceClientHintsTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

TEST_P(PrefetchServiceClientHintsTest, NoClientHintsWhenDisabled) {
  base::test::ScopedFeatureList disable_prefetch_ch;
  disable_prefetch_ch.InitAndDisableFeature(features::kPrefetchClientHints);

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  NavigateAndCommit(GURL("https://example.com/"));

  MakePrefetchOnMainFrame(
      GURL("https://example.com/two"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate),
      blink::mojom::Referrer(GURL("https://example.com/"),
                             network::mojom::ReferrerPolicy::kStrictOrigin));

  auto* pending = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(pending);
  EXPECT_FALSE(pending->request.headers.HasHeader("Sec-CH-UA"));
}

TEST_P(PrefetchServiceClientHintsTest, LowEntropyClientHints) {
  base::test::ScopedFeatureList enable_prefetch_ch;
  enable_prefetch_ch.InitAndEnableFeature(features::kPrefetchClientHints);

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  NavigateAndCommit(GURL("https://example.com/"));

  MakePrefetchOnMainFrame(
      GURL("https://example.com/two"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate),
      blink::mojom::Referrer(GURL("https://example.com/"),
                             network::mojom::ReferrerPolicy::kStrictOrigin));

  auto* pending = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(pending);
  EXPECT_TRUE(pending->request.headers.HasHeader("Sec-CH-UA"));
}

TEST_P(PrefetchServiceClientHintsTest, HighEntropyClientHints) {
  base::test::ScopedFeatureList enable_prefetch_ch;
  enable_prefetch_ch.InitAndEnableFeature(features::kPrefetchClientHints);

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  NavigateAndCommit(GURL("https://example.com/"));
  client_hints_controller_delegate().SetMostRecentMainFrameViewportSize(
      gfx::Size(800, 600));
  client_hints_controller_delegate().PersistClientHints(
      url::Origin::Create(GURL("https://example.com/")),
      /*parent_rfh=*/nullptr,
      {network::mojom::WebClientHintsType::kViewportWidth});

  MakePrefetchOnMainFrame(
      GURL("https://example.com/two"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate),
      blink::mojom::Referrer(GURL("https://example.com/"),
                             network::mojom::ReferrerPolicy::kStrictOrigin));

  auto* pending = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(pending);
  EXPECT_TRUE(pending->request.headers.HasHeader("Sec-CH-UA"));
  std::optional<std::string> viewport_width =
      pending->request.headers.GetHeader("Sec-CH-Viewport-Width");
  EXPECT_TRUE(viewport_width.has_value());

  // Even though we hinted it above, if the actual RenderWidgetHostView reports
  // its size that gets used above. So accept any positive integer. (This
  // notably affects the results on Android.)
  int viewport_width_int;
  EXPECT_TRUE(base::StringToInt(*viewport_width, &viewport_width_int));
  EXPECT_GT(viewport_width_int, 0);
}

TEST_P(PrefetchServiceClientHintsTest, CrossSiteNone) {
  base::test::ScopedFeatureList enable_prefetch_ch;
  enable_prefetch_ch.InitAndEnableFeatureWithParameters(
      features::kPrefetchClientHints, {{"cross_site_behavior", "none"}});

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  NavigateAndCommit(GURL("https://a.test/"));
  client_hints_controller_delegate().SetMostRecentMainFrameViewportSize(
      gfx::Size(800, 600));
  client_hints_controller_delegate().PersistClientHints(
      url::Origin::Create(GURL("https://b.test/")),
      /*parent_rfh=*/nullptr,
      {network::mojom::WebClientHintsType::kViewportWidth});

  MakePrefetchOnMainFrame(
      GURL("https://b.test/"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate),
      blink::mojom::Referrer(GURL("https://a.test/"),
                             network::mojom::ReferrerPolicy::kStrictOrigin));

  auto* pending = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(pending);
  EXPECT_FALSE(pending->request.headers.HasHeader("Sec-CH-UA"));
  EXPECT_FALSE(pending->request.headers.HasHeader("Sec-CH-Viewport-Width"));
}

TEST_P(PrefetchServiceClientHintsTest, CrossSiteLowEntropy) {
  base::test::ScopedFeatureList enable_prefetch_ch;
  enable_prefetch_ch.InitAndEnableFeatureWithParameters(
      features::kPrefetchClientHints, {{"cross_site_behavior", "low_entropy"}});

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  NavigateAndCommit(GURL("https://a.test/"));
  client_hints_controller_delegate().SetMostRecentMainFrameViewportSize(
      gfx::Size(800, 600));
  client_hints_controller_delegate().PersistClientHints(
      url::Origin::Create(GURL("https://b.test/")),
      /*parent_rfh=*/nullptr,
      {network::mojom::WebClientHintsType::kViewportWidth});

  MakePrefetchOnMainFrame(
      GURL("https://b.test/"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate),
      blink::mojom::Referrer(GURL("https://a.test/"),
                             network::mojom::ReferrerPolicy::kStrictOrigin));

  auto* pending = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(pending);
  EXPECT_TRUE(pending->request.headers.HasHeader("Sec-CH-UA"));
  EXPECT_FALSE(pending->request.headers.HasHeader("Sec-CH-Viewport-Width"));
}

TEST_P(PrefetchServiceClientHintsTest, CrossSiteAll) {
  base::test::ScopedFeatureList enable_prefetch_ch;
  enable_prefetch_ch.InitAndEnableFeatureWithParameters(
      features::kPrefetchClientHints, {{"cross_site_behavior", "all"}});

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  NavigateAndCommit(GURL("https://a.test/"));
  client_hints_controller_delegate().SetMostRecentMainFrameViewportSize(
      gfx::Size(800, 600));
  client_hints_controller_delegate().PersistClientHints(
      url::Origin::Create(GURL("https://b.test/")),
      /*parent_rfh=*/nullptr,
      {network::mojom::WebClientHintsType::kViewportWidth});

  MakePrefetchOnMainFrame(
      GURL("https://b.test/"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate),
      blink::mojom::Referrer(GURL("https://a.test/"),
                             network::mojom::ReferrerPolicy::kStrictOrigin));

  auto* pending = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(pending);
  EXPECT_TRUE(pending->request.headers.HasHeader("Sec-CH-UA"));
  EXPECT_TRUE(pending->request.headers.HasHeader("Sec-CH-Viewport-Width"));
}

TEST_P(PrefetchServiceTest, CancelWhileBlockedOnHead) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  NavigateAndCommit(GURL("https://example.com/"));

  GURL next_url("https://example.com/two");
  MakePrefetchOnMainFrame(
      next_url,
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate),
      blink::mojom::Referrer(GURL("https://example.com/"),
                             network::mojom::ReferrerPolicy::kStrictOrigin));

  // Start a navigation to the URL (one must be running for GetPrefetchToServe
  // to work, at present).
  NavigateInitiatedByRenderer(next_url);

  // Try to access the outcome of the prefetch, like the serving path does.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, next_url, MainDocumentToken());
  EXPECT_FALSE(future.IsReady());

  // Cancel the prefetch.
  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(main_rfh());
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  prefetch_document_manager->ProcessCandidates(candidates);
  task_environment()->RunUntilIdle();

  // If all goes well, the service has reported that the prefetch cannot be
  // served. This could be changed in the future to instead wait for the
  // prefetch rather than cancelling it, but what's key here is that it doesn't
  // hang.
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Get());
}

// For testing a comprehensive set of event sequences.
// For possible sequences see `ValidInputEventSequences()` below.
enum class Event {
  // Eligibility check completion.
  kInitialEligibilityCheckCompleteSuccess,
  kInitialEligibilityCheckCompleteFailure,
  kRedirectEligibilityCheckCompleteSuccess,
  kRedirectEligibilityCheckCompleteFailure,

  // `PrefetchStreamingURLLoader`'s `URLLoaderClient` callbacks.
  // These shouldn't be confused with the corresponding `PrefetchContainer`
  // calls or `PrefetchContainerObserver` calls (== `kObserver*` events
  // below).
  kPrefetchURLLoaderOnReceiveRedirect,
  kPrefetchURLLoaderOnReceiveRedirectCrossSite,
  kPrefetchURLLoaderOnReceiveResponseSuccess,
  kPrefetchURLLoaderOnReceiveResponseFailure,
  kPrefetchURLLoaderOnCompleteSuccess,
  kPrefetchURLLoaderOnCompleteFailure,

  // `PrefetchStreamingURLLoader`'s mojo disconnection.
  // `kPrefetchURLLoaderDisconnect` and `kPrefetchURLLoaderOnCompleteFailure`
  // can happen anytime
  // during the `URLLoaderClient` is working.
  kPrefetchURLLoaderDisconnect,

  // This is to test `PrefetchStreamingURLLoader::used_for_serving_`.
  // Can happen anytime after `kPrefetchURLLoaderOnReceiveResponseSuccess`.
  kStartServing,

  // Destructing `PrefetchContainer`.
  // Can happen anytime.
  kResetPrefetchContainer,

  // `PrefetchContainerObserver` callbacks are called.
  // These are not included in input event sequences.
  kObserverOnWillBeDestroyed,
  kObserverOnGotInitialEligibility,
  kObserverOnDeterminedHead,
  kObserverOnPrefetchCompletedOrFailed,
};

std::string GetEventName(Event event) {
  switch (event) {
    case Event::kInitialEligibilityCheckCompleteSuccess:
      return "Event::kInitialEligibilityCheckCompleteSuccess";
    case Event::kInitialEligibilityCheckCompleteFailure:
      return "Event::kInitialEligibilityCheckCompleteFailure";
    case Event::kRedirectEligibilityCheckCompleteSuccess:
      return "Event::kRedirectEligibilityCheckCompleteSuccess";
    case Event::kRedirectEligibilityCheckCompleteFailure:
      return "Event::kRedirectEligibilityCheckCompleteFailure";
    case Event::kPrefetchURLLoaderOnReceiveRedirect:
      return "Event::kPrefetchURLLoaderOnReceiveRedirect";
    case Event::kPrefetchURLLoaderOnReceiveRedirectCrossSite:
      return "Event::kPrefetchURLLoaderOnReceiveRedirectCrossSite";
    case Event::kPrefetchURLLoaderOnReceiveResponseSuccess:
      return "Event::kPrefetchURLLoaderOnReceiveResponseSuccess";
    case Event::kPrefetchURLLoaderOnReceiveResponseFailure:
      return "Event::kPrefetchURLLoaderOnReceiveResponseFailure";
    case Event::kPrefetchURLLoaderOnCompleteSuccess:
      return "Event::kPrefetchURLLoaderOnCompleteSuccess";
    case Event::kPrefetchURLLoaderOnCompleteFailure:
      return "Event::kPrefetchURLLoaderOnCompleteFailure";
    case Event::kPrefetchURLLoaderDisconnect:
      return "Event::kPrefetchURLLoaderDisconnect";
    case Event::kStartServing:
      return "Event::kStartServing";
    case Event::kResetPrefetchContainer:
      return "Event::kResetPrefetchContainer";
    case Event::kObserverOnWillBeDestroyed:
      return "Event::kObserverOnWillBeDestroyed";
    case Event::kObserverOnGotInitialEligibility:
      return "Event::kObserverOnGotInitialEligibility";
    case Event::kObserverOnDeterminedHead:
      return "Event::kObserverOnDeterminedHead";
    case Event::kObserverOnPrefetchCompletedOrFailed:
      return "Event::kObserverOnPrefetchCompletedOrFailed";
  }
}

std::ostream& operator<<(std::ostream& os, Event event) {
  return os << GetEventName(event);
}

// For a single test run, we observe the `PrefetchContainer` callbacks.
// As an output event sequence, we record both of the
// `PrefetchContainerObserver` callbacks AND the input event sequence, to
// determine when the `PrefetchContainerObserver` callbacks are called
// relative to the input events. `ExpectedEvents()` returns the expected output
// event sequence.
//
// This returns the current behavior, to anyway clarify the current behavior and
// make tests pass for now. The deviations from the ideal expected behavior are
// shown as the TODO comments below.
std::vector<Event> CalculateOutputEventSequence(
    const std::vector<Event>& input_event_sequence) {
  std::vector<Event> output_event_sequence;
  // Indicates whether the prefetching `URLLoader` completes or not. This is (at
  // least currently) different from whether
  // `PrefetchContainerObserver::OnPrefetchCompletedOrFailed()` is called.
  // TODO(https://crbug.com/400761083): Revisit this discrepancy if needed,
  // after some bugs are fixed.
  bool prefetch_completed = false;
  bool determined_head_issued = false;
  bool prefetch_container_destroyed = false;
  for (const Event event : input_event_sequence) {
    output_event_sequence.push_back(event);

    if (prefetch_container_destroyed) {
      // After the `PrefetchContainer` is destroyed, no further observer
      // callbacks should be called.
      continue;
    }

    switch (event) {
      case Event::kInitialEligibilityCheckCompleteSuccess:
      case Event::kInitialEligibilityCheckCompleteFailure:
        output_event_sequence.push_back(
            Event::kObserverOnGotInitialEligibility);
        break;

      case Event::kRedirectEligibilityCheckCompleteSuccess:
      case Event::kRedirectEligibilityCheckCompleteFailure:
        if (prefetch_completed) {
          // Redirect eligibility check after disconnection or unexpected
          // failing completion should be simply ignored and thus no
          // notification should be made. We still have the
          // `kRedirectEligibilityCheckComplete*` events to ensure the
          // eligibility check results are ignored (e.g. doesn't crash).
          break;
        }
        if (event == Event::kRedirectEligibilityCheckCompleteFailure) {
          // We reach `PrefetchResponseReader::kFailedRedirect`, so we
          // currently issue `OnDeterminedHead()` observer call here.
          CHECK(!determined_head_issued);
          determined_head_issued = true;
          output_event_sequence.push_back(Event::kObserverOnDeterminedHead);

          // Redirect failures are considered as prefetch failure and thus
          // considered as completed.
          prefetch_completed = true;

          // TODO(https://crbug.com/400761083): Call
          // `PrefetchContainerObserver::OnPrefetchCompletedOrFailed`
          // or another callback on redirect failures, if we want to ensure an
          // observer call is made when reaching at the final state of
          // `PrefetchContainer`.
        }
        break;

      case Event::kPrefetchURLLoaderOnReceiveRedirect:
      case Event::kPrefetchURLLoaderOnReceiveRedirectCrossSite:
        CHECK(!prefetch_completed);
        break;

      case Event::kPrefetchURLLoaderOnReceiveResponseSuccess:
      case Event::kPrefetchURLLoaderOnReceiveResponseFailure:
        CHECK(!prefetch_completed);
        CHECK(!determined_head_issued);
        determined_head_issued = true;
        output_event_sequence.push_back(Event::kObserverOnDeterminedHead);
        break;

      case Event::kPrefetchURLLoaderOnCompleteSuccess:
        CHECK(!prefetch_completed);
        CHECK(determined_head_issued);
        prefetch_completed = true;
        output_event_sequence.push_back(
            Event::kObserverOnPrefetchCompletedOrFailed);
        break;

      case Event::kPrefetchURLLoaderDisconnect:
        if (prefetch_completed) {
          // Disconnection after `kPrefetchURLLoaderOnComplete*` is expected.
          break;
        }

        // Otherwise, it's unexpected disconnection and should be considered as
        // a failure and the observer should be notified of the failure.
        [[fallthrough]];

      case Event::kPrefetchURLLoaderOnCompleteFailure:
        CHECK(!prefetch_completed);
        prefetch_completed = true;
        if (!determined_head_issued) {
          determined_head_issued = true;
          output_event_sequence.push_back(Event::kObserverOnDeterminedHead);
        }
        output_event_sequence.push_back(
            Event::kObserverOnPrefetchCompletedOrFailed);
        break;

      case Event::kStartServing:
        // Whether a `PrefetchContainer` started serving before its destruction
        // affects the behavior but should not affect the observer callbacks.
        // That is, at `PrefetchContainer` destruction, the prefetch is
        // cancelled only if not started serving, but callbacks other than
        // `OnWillBeDestroyed()` shouldn't be called.
        break;

      case Event::kResetPrefetchContainer:
        prefetch_container_destroyed = true;
        output_event_sequence.push_back(Event::kObserverOnWillBeDestroyed);
        break;

      case Event::kObserverOnWillBeDestroyed:
      case Event::kObserverOnGotInitialEligibility:
      case Event::kObserverOnDeterminedHead:
      case Event::kObserverOnPrefetchCompletedOrFailed:
        NOTREACHED();
    }
  }
  return output_event_sequence;
}

// Trims the events that no longer occur after a new event is inserted into the
// sequence (e.g. events after `kResetPrefetchContainer`).
std::vector<Event> TrimEventSequence(std::vector<Event> event_sequence) {
  std::vector<Event> trimmed_event_sequence;
  bool serving_started = false;
  bool prefetch_completed = false;
  // Indicates if a redirect is received (and thus redirect eligibility check
  // has started) before the prefetch is terminated. Particularly, this remains
  // false when this method trims redirect events.
  bool redirect_received_before_terminated = false;

  for (size_t index = 0; index < event_sequence.size(); ++index) {
    switch (event_sequence[index]) {
      case Event::kResetPrefetchContainer:
        // `kResetPrefetchContainer` can happen anytime.
        //
        // All events after `kResetPrefetchContainer` are removed, except for
        // `kPrefetchURLLoaderOnComplete*` that immediately follows
        // `kResetPrefetchContainer`, if serving is started and the prefetch is
        // not completed. In such cases, the prefetching continues and
        // eventually completes.
        trimmed_event_sequence.push_back(event_sequence[index]);
        if (serving_started && !prefetch_completed &&
            index + 1 < event_sequence.size() &&
            (event_sequence[index + 1] ==
                 Event::kPrefetchURLLoaderOnCompleteSuccess ||
             event_sequence[index + 1] ==
                 Event::kPrefetchURLLoaderOnCompleteFailure)) {
          trimmed_event_sequence.push_back(event_sequence[index + 1]);
        }
        return trimmed_event_sequence;

      case Event::kPrefetchURLLoaderDisconnect:
        // Disconnection can happen anytime.
        trimmed_event_sequence.push_back(event_sequence[index]);
        break;

      case Event::kRedirectEligibilityCheckCompleteSuccess:
      case Event::kRedirectEligibilityCheckCompleteFailure:
        // Eligibility check can be completed after prefetch completion, because
        // `OnComplete()` or mojo disconnection themselves don't automatically
        // cancels the pending eligibility check.
        //
        // If this method trimmed the preceding
        // `kPrefetchURLLoaderOnReceiveRedirect*` (e.g. when we've inserted
        // disconnection before that), we should also trim the eligiblity check
        // events as well. We check `redirect_received_before_terminated` (which
        // is `false` in such cases) for this purpose.
        if (redirect_received_before_terminated) {
          trimmed_event_sequence.push_back(event_sequence[index]);
        }
        break;

      default:
        // All other events after prefetch completion are removed.
        if (!prefetch_completed) {
          trimmed_event_sequence.push_back(event_sequence[index]);
        }
        break;
    }

    switch (event_sequence[index]) {
      case Event::kPrefetchURLLoaderOnReceiveRedirect:
      case Event::kPrefetchURLLoaderOnReceiveRedirectCrossSite:
        CHECK(!redirect_received_before_terminated);
        if (!prefetch_completed) {
          redirect_received_before_terminated = true;
        }
        break;

      case Event::kPrefetchURLLoaderOnCompleteSuccess:
      case Event::kPrefetchURLLoaderOnCompleteFailure:
      case Event::kPrefetchURLLoaderDisconnect:
      case Event::kRedirectEligibilityCheckCompleteFailure:
        prefetch_completed = true;
        break;

      case Event::kStartServing:
        CHECK(!serving_started);
        serving_started = true;
        break;

      default:
        break;
    }
  }
  return trimmed_event_sequence;
}

// Inserts `event` to the event sequence after `event_sequence[index]`,
// removes duplicated/unreachable events (e.g. some events after disconnection),
// and adds the event sequence to `new_event_sequences`.
// If `event` is already in `event_sequence`, then this method does nothing.
void InsertToEventSequence(std::set<std::vector<Event>>& new_event_sequences,
                           std::vector<Event> event_sequence,
                           int index,
                           Event event) {
  if (std::find(event_sequence.begin(), event_sequence.end(), event) !=
      event_sequence.end()) {
    return;
  }
  event_sequence.insert(event_sequence.begin() + (index + 1), event);
  new_event_sequences.insert(TrimEventSequence(std::move(event_sequence)));
}

// Returns a set of possible event sequences derived from `event_sequence`.
std::set<std::vector<Event>> ExpandEventSequence(
    std::vector<Event> event_sequence) {
  // Assume that the first event is always
  // `kInitialEligibilityCheckCompleteSuccess` and we always insert events after
  // that first element, so that all other events occur after
  // `PrefetchStreamingURLLoader` is already started. Cases not starting with
  // `kInitialEligibilityCheckCompleteSuccess` will be added at the end of
  // `ValidInputEventSequences()`.
  CHECK_EQ(event_sequence[0], Event::kInitialEligibilityCheckCompleteSuccess);

  std::set<std::vector<Event>> new_event_sequences;
  CHECK_EQ(event_sequence[0], Event::kInitialEligibilityCheckCompleteSuccess);
  for (size_t index = 0; index < event_sequence.size(); ++index) {
    // Insert disconnection or `kResetPrefetchContainer` at any time.
    InsertToEventSequence(new_event_sequences, event_sequence, index,
                          Event::kPrefetchURLLoaderDisconnect);
    InsertToEventSequence(new_event_sequences, event_sequence, index,
                          Event::kResetPrefetchContainer);

    // Insert an unexpected failure. If the inserted failure occurs after
    // prefetch completion, it will be removed by `Trim()`.
    InsertToEventSequence(new_event_sequences, event_sequence, index,
                          Event::kPrefetchURLLoaderOnCompleteFailure);

    // Insert an `kStartServing` event only immediately after
    // `kPrefetchURLLoaderOnReceiveResponseSuccess`.
    if (event_sequence[index] ==
        Event::kPrefetchURLLoaderOnReceiveResponseSuccess) {
      InsertToEventSequence(new_event_sequences, event_sequence, index,
                            Event::kStartServing);
    }
  }

  new_event_sequences.insert(event_sequence);
  return new_event_sequences;
}

// For a single test run, we give an input event sequence, representing the
// network-bound `URLLoaderClient` and other prefetch-related events affecting
// `PrefetchContainer`s. `ValidInputEventSequences()` returns the valid input
// event sequences for the parameterized tests below.
std::set<std::vector<Event>> ValidInputEventSequences() {
  // First, we focus on scenarios where prefetching is started (and thus there
  // can be disconnect, timeout etc. at any time, which increases the number
  // of possible scenarios). Scenarios where prefetching is not started are
  // added manually at the bottom of this method.

  // We start with a base event sequence that consists of ordinary
  // `URLLoaderClient` events (except for disconnection) and eligibility checks.
  std::set<std::vector<Event>> event_sequences = {
      // Failure-on-redirect cases.
      {
          Event::kInitialEligibilityCheckCompleteSuccess,
          Event::kPrefetchURLLoaderOnReceiveRedirect,
          Event::kRedirectEligibilityCheckCompleteFailure,
      },
      // Failure-on-redirect cases: cross-site redirect.
      {
          Event::kInitialEligibilityCheckCompleteSuccess,
          Event::kPrefetchURLLoaderOnReceiveRedirectCrossSite,
          Event::kRedirectEligibilityCheckCompleteFailure,
      },
      // Failure-on-response-received cases.
      {
          Event::kInitialEligibilityCheckCompleteSuccess,
          Event::kPrefetchURLLoaderOnReceiveResponseFailure,
          Event::kPrefetchURLLoaderOnCompleteFailure,
      },
      // Failure-after-response-received cases.
      {
          Event::kInitialEligibilityCheckCompleteSuccess,
          Event::kPrefetchURLLoaderOnReceiveResponseSuccess,
          Event::kPrefetchURLLoaderOnCompleteFailure,
      },
      // Successful cases.
      {
          Event::kInitialEligibilityCheckCompleteSuccess,
          Event::kPrefetchURLLoaderOnReceiveResponseSuccess,
          Event::kPrefetchURLLoaderOnCompleteSuccess,
      },
      // Successful cases with a redirect.
      {
          Event::kInitialEligibilityCheckCompleteSuccess,
          Event::kPrefetchURLLoaderOnReceiveRedirect,
          Event::kRedirectEligibilityCheckCompleteSuccess,
          Event::kPrefetchURLLoaderOnReceiveResponseSuccess,
          Event::kPrefetchURLLoaderOnCompleteSuccess,
      },
      // Successful cases with a cross-site redirect.
      {
          Event::kInitialEligibilityCheckCompleteSuccess,
          Event::kPrefetchURLLoaderOnReceiveRedirectCrossSite,
          Event::kRedirectEligibilityCheckCompleteSuccess,
          Event::kPrefetchURLLoaderOnReceiveResponseSuccess,
          Event::kPrefetchURLLoaderOnCompleteSuccess,
      }};

  // Repeatedly call `ExpandEventSequence()` until converging.
  while (true) {
    std::set<std::vector<Event>> new_event_sequences;
    for (const std::vector<Event>& event_sequence : event_sequences) {
      new_event_sequences.merge(ExpandEventSequence(event_sequence));
    }
    if (new_event_sequences == event_sequences) {
      break;
    }
    event_sequences.swap(new_event_sequences);
  }

  // Remove event sequences without `kResetPrefetchContainer`, as they are
  // redundant because the corresponding sequence with `kResetPrefetchContainer`
  // at the end should be included.
  std::erase_if(event_sequences, [](const std::vector<Event>& event_sequence) {
    return std::find(event_sequence.begin(), event_sequence.end(),
                     Event::kResetPrefetchContainer) == event_sequence.end();
  });

  // Add event sequences where prefetching is not started.
  event_sequences.insert(
      std::vector<Event>({Event::kInitialEligibilityCheckCompleteFailure,
                          Event::kResetPrefetchContainer}));
  event_sequences.insert(std::vector<Event>({Event::kResetPrefetchContainer}));

  return event_sequences;
}

class PrefetchServiceEventTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<
          std::tuple<PrefetchRearchParam, std::vector<Event>>> {
 public:
  PrefetchServiceEventTest()
      : WithPrefetchRearchParam(std::get<0>(GetParam())) {}

  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
  }
};

class RecordingPrefetchContainerObserver final
    : public PrefetchContainerObserver {
 public:
  explicit RecordingPrefetchContainerObserver(
      PrefetchContainer& prefetch_container)
      : prefetch_container_(prefetch_container.GetWeakPtr()) {
    prefetch_container_->AddObserver(this);
  }
  ~RecordingPrefetchContainerObserver() override {
    if (prefetch_container_) {
      prefetch_container_->RemoveObserver(this);
    }
  }

  const std::vector<Event>& actual_output_event_sequence() const {
    return actual_output_event_sequence_;
  }
  void AddEvent(Event event) { actual_output_event_sequence_.push_back(event); }

 private:
  void OnWillBeDestroyed(const PrefetchContainer& prefetch_container) override {
    AddEvent(Event::kObserverOnWillBeDestroyed);
  }
  void OnGotInitialEligibility(
      const PrefetchContainer& prefetch_container) override {
    AddEvent(Event::kObserverOnGotInitialEligibility);
  }
  void OnDeterminedHead(const PrefetchContainer& prefetch_container) override {
    switch (prefetch_container.GetLoadState()) {
      case PrefetchContainer::LoadState::kNotStarted:
      case PrefetchContainer::LoadState::kEligible:
      case PrefetchContainer::LoadState::kFailedIneligible:
      case PrefetchContainer::LoadState::kStarted:
      case PrefetchContainer::LoadState::kFailedHeldback:
        NOTREACHED();
      case PrefetchContainer::LoadState::kDeterminedHead:
      case PrefetchContainer::LoadState::kFailedDeterminedHead:
      case PrefetchContainer::LoadState::kCompleted:
      case PrefetchContainer::LoadState::kFailed:
        break;
    }
    AddEvent(Event::kObserverOnDeterminedHead);
  }
  void OnPrefetchCompletedOrFailed(
      const PrefetchContainer& prefetch_container) override {
    CHECK(prefetch_container.GetLoadState() ==
              PrefetchContainer::LoadState::kCompleted ||
          prefetch_container.GetLoadState() ==
              PrefetchContainer::LoadState::kFailed);
    AddEvent(Event::kObserverOnPrefetchCompletedOrFailed);
  }

  base::WeakPtr<PrefetchContainer> prefetch_container_;
  std::vector<Event> actual_output_event_sequence_;
};

// Check the actual `PrefetchContainerObserver` callbacks.
TEST_P(PrefetchServiceEventTest, ActualObserverCallbacks) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  GURL initial_url("https://example.com");

  // Pause at the initial elibility check.
  PrefetchServiceInjectedEligibilityCheckFuture
      eligibility_check_callback_future(prefetch_service());

  // Start a new `PrefetchContainer`, until the initial eligibility check.
  MakePrefetchOnMainFrame(initial_url);

  auto prefetches = prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
      PrefetchKey(MainDocumentToken(), initial_url));
  ASSERT_EQ(1u, prefetches.size());
  base::WeakPtr<PrefetchContainer> prefetch_container = prefetches[0].second;

  // `prefetch_container` should be on a way of eligibility check.
  ASSERT_TRUE(prefetch_container);
  ASSERT_EQ(prefetch_container->GetLoadState(),
            PrefetchContainer::LoadState::kNotStarted);

  RecordingPrefetchContainerObserver observer(*prefetch_container);

  const bool use_prefetch_proxy = true;

  const auto& input_event_sequence = std::get<1>(GetParam());

  for (const Event event : input_event_sequence) {
    observer.AddEvent(event);
    switch (event) {
      case Event::kInitialEligibilityCheckCompleteSuccess:
      case Event::kInitialEligibilityCheckCompleteFailure:
      case Event::kRedirectEligibilityCheckCompleteSuccess:
      case Event::kRedirectEligibilityCheckCompleteFailure: {
        // Resume the initial or redirect eligibility check.
        // The eligibility check should be already started and blocked by
        // `eligibility_check_callback_future`.
        ASSERT_TRUE(eligibility_check_callback_future->IsReady());
        const bool is_eligible =
            event == Event::kInitialEligibilityCheckCompleteSuccess ||
            event == Event::kRedirectEligibilityCheckCompleteSuccess;
        auto eligibility = is_eligible
                               ? PreloadingEligibility::kEligible
                               : PreloadingEligibility::kHostIsNonUnique;
        eligibility_check_callback_future->Take().Run(eligibility);
        // Wait for the remaining eligiblity check and subsequent network
        // request to settle.
        task_environment()->RunUntilIdle();
        break;
      }
      case Event::kPrefetchURLLoaderOnReceiveRedirect:
      case Event::kPrefetchURLLoaderOnReceiveRedirectCrossSite:
        ASSERT_FALSE(eligibility_check_callback_future->IsReady());
        MakeSingleRedirectAndWait(
            event == Event::kPrefetchURLLoaderOnReceiveRedirect
                ? GURL("https://example.com/redirected")
                : GURL("https://cross-site.example.org/redirected"));
        // Wait for the redirect handling is paused at the redirect
        // eligibility check.
        ASSERT_TRUE(eligibility_check_callback_future->Wait());
        break;
      case Event::kPrefetchURLLoaderOnReceiveResponseSuccess:
        SendHeadOfResponseAndWait(net::HTTP_OK, kHTMLMimeType,
                                  use_prefetch_proxy, {}, std::size(kHTMLBody));
        SendBodyContentOfResponseAndWait(kHTMLBody);
        break;
      case Event::kPrefetchURLLoaderOnReceiveResponseFailure:
        SendHeadOfResponseAndWait(net::HTTP_NOT_FOUND, kHTMLMimeType,
                                  use_prefetch_proxy, {}, std::size(kHTMLBody));
        break;
      case Event::kPrefetchURLLoaderOnCompleteSuccess:
        CompleteResponseAndWait(net::OK, std::size(kHTMLBody));
        break;

      case Event::kPrefetchURLLoaderOnCompleteFailure:
        CompleteResponseAndWait(net::ERR_FAILED, std::size(kHTMLBody));
        break;

      case Event::kStartServing:
        ASSERT_TRUE(prefetch_container);
        ASSERT_TRUE(prefetch_container->GetStreamingURLLoader());
        prefetch_container->GetStreamingURLLoader()->OnStartServing();
        break;

      case Event::kPrefetchURLLoaderDisconnect:
        // Disconnect URLLoader.
        ASSERT_TRUE(prefetch_container);
        if (auto loader = prefetch_container->GetStreamingURLLoader()) {
          base::test::TestFuture<void> disconnect_future;
          loader->SetOnDeletionScheduledForTests(
              disconnect_future.GetCallback());
          Disconnect();
          ASSERT_TRUE(disconnect_future.Wait());
        } else {
          Disconnect();
        }
        break;
      case Event::kResetPrefetchContainer:
        ASSERT_TRUE(prefetch_container);
        prefetch_service().MayReleasePrefetch(
            prefetch_container,
            /*prefetch_status_on_destruction=*/std::nullopt);
        break;
      case Event::kObserverOnWillBeDestroyed:
      case Event::kObserverOnGotInitialEligibility:
      case Event::kObserverOnDeterminedHead:
      case Event::kObserverOnPrefetchCompletedOrFailed:
        NOTREACHED();
    }
  }

  EXPECT_EQ(observer.actual_output_event_sequence(),
            CalculateOutputEventSequence(input_event_sequence));
}

INSTANTIATE_TEST_SUITE_P(
    ,
    PrefetchServiceEventTest,
    testing::Combine(testing::ValuesIn(PrefetchRearchParam::Params()),
                     testing::ValuesIn(ValidInputEventSequences())));

// Tests that the `PrefetchStreamingURLLoader` disconnection during
// `PrefetchService`'s redirection handling (starts from
// `PrefetchStreamingURLLoader::OnReceiveRedirect`, and ends until
// `PrefetchService` calls `PrefetchStreamingURLLoader::HandleRedirect`) causes
// no crash, and the corresponding prefetch should not be served.
// A regression test for crbug.com/396133768.
TEST_P(PrefetchServiceTest,
       URLLoaderDisconnectedWhileHandlingRedirectEligibilty) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));
  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  // Set a handler so that the eligibility check sequences invocked after
  // `PrefetchService::OnPrefetchRedirect` will be paused.
  PrefetchServiceInjectedEligibilityCheckFuture
      redirect_eligibility_check_callback_future(prefetch_service());
  MakeSingleRedirectAndWait(GURL("https://redirect.com"));

  // Now the redirect handling is paused right before
  // `PrefetchService::OnPrefetchRedirect.`

  // Disconnect URLLoader.
  base::test::TestFuture<void> disconnect_future;
  std::vector<std::pair<GURL, base::WeakPtr<PrefetchContainer>>> prefetches =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(MainDocumentToken(), GURL("https://example.com")));
  ASSERT_EQ(1u, prefetches.size());
  base::WeakPtr<PrefetchContainer> prefetch_container = prefetches[0].second;
  prefetch_container->GetStreamingURLLoader()->SetOnDeletionScheduledForTests(
      disconnect_future.GetCallback());
  Disconnect();
  ASSERT_TRUE(disconnect_future.Wait());

  // Resume the eligibility check.
  redirect_eligibility_check_callback_future->Take().Run(
      PreloadingEligibility::kEligible);
  task_environment()->RunUntilIdle();

  // Now `PrefetchServableState` should be `kNotServable` since we don't
  // have a non-redirect response but `PrefetchStreamingURLLoader` is gone.
  EXPECT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kNotServable);

  // Start a navigation. The prefetch should not be served.
  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com"),
                               /*is_renderer_initiated=*/true,
                               /*is_nav_prerender=*/true);
  ASSERT_TRUE(navigation_result->serving_handle_future.Wait());
  EXPECT_FALSE(navigation_result->serving_handle_future.Take());
}

// Tests that the `PrefetchStreamingURLLoader` disconnection during
// `PrefetchService`'s redirection handling causes no crash, and successfully
// unblocks the navigation that potentially matches the corresponding
// prefetch and thus was blocked in the match resolver (BlockUntilHead).
// A regression test for crbug.com/396133768.√
TEST_P(PrefetchServiceTest,

       URLLoaderDisconnectedWhileHandlingRedirectEligibilty_BlockUntilHead) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));
  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  VerifyFollowRedirectParams(0);

  // Start a navigation and invoke FindPrefetch to start a wait loop.
  std::unique_ptr<NavigationResult> navigation_result =
      SimulatePartOfNavigation(GURL("https://example.com"),
                               /*is_renderer_initiated=*/true,
                               /*is_nav_prerender=*/true);
  task_environment()->RunUntilIdle();
  ASSERT_FALSE(navigation_result->serving_handle_future.IsReady());

  // Set a handler so that the eligibility check sequences invocked after
  // `PrefetchService::OnPrefetchRedirect` will be paused.
  PrefetchServiceInjectedEligibilityCheckFuture
      redirect_eligibility_check_callback_future(prefetch_service());
  // Start redirecting.
  MakeSingleRedirectAndWait(GURL("https://redirect.com"));

  // Now the redirect handling is paused right before
  // `PrefetchService::OnPrefetchRedirect.`

  // Disconnect URLLoader.
  base::test::TestFuture<void> disconnect_future;
  std::vector<std::pair<GURL, base::WeakPtr<PrefetchContainer>>> prefetches =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(MainDocumentToken(), GURL("https://example.com")));
  ASSERT_EQ(1u, prefetches.size());
  base::WeakPtr<PrefetchContainer> prefetch_container = prefetches[0].second;
  prefetch_container->GetStreamingURLLoader()->SetOnDeletionScheduledForTests(
      disconnect_future.GetCallback());
  Disconnect();
  ASSERT_TRUE(disconnect_future.Wait());
  // `PrefetchStreamingURLLoader::DisconnectPrefetchURLLoaderMojo` will directly
  // invoke `PrefetchMatchResolver::OnHeadDetermine`. At this point the
  // container's `PrefetchServableState` should be
  // `kShouldBlockUntilHeadReceived` (same with a normal case of an ineligible
  // redirect), so it should be unblocked for unmatched.
  // TODO(crbug.com/396133768): Explicitly check more detailed Servable/Load
  // states.
  redirect_eligibility_check_callback_future->Take().Run(
      PreloadingEligibility::kEligible);
  task_environment()->RunUntilIdle();
  // The prefetch should not be served.
  EXPECT_FALSE(navigation_result->serving_handle_future.Take());
}

// Test that multiple concurrent navigations are handled correctly.
//
// Scenario:
//
// - Prefetch A started.
// - A received non-redirect header.
// - Navigation X started, which matches to A. Unblocked synchronously as
//   success.
// - Navigation Y started, which matches to A. Unblocked synchronously as
//   success.
TEST_P(PrefetchServiceTest,
       MultipleConcurrentNavigationSuccessBeforeNavigations) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});
  MakeResponseAndWait(net::HTTP_OK, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/true,
                      {{"X-Testing", "Hello World"}}, kHTMLBody);

  ExpectPrefetchSuccess(std::size(kHTMLBody));

  std::unique_ptr<NavigationResult> nav_res1 = SimulatePartOfNavigation(
      GURL("https://example.com"), /*is_renderer_initiated=*/true,
      /*is_nav_prerender=*/false);
  std::unique_ptr<NavigationResult> nav_res2 = SimulatePartOfNavigation(
      GURL("https://example.com"), /*is_renderer_initiated=*/true,
      /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();

  ExpectServingReaderSuccess(FROM_HERE, nav_res1->serving_handle_future.Take());

  ExpectServingReaderSuccess(FROM_HERE, nav_res2->serving_handle_future.Take());

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 1, 2);
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "SpeculationRule_"
      "Immediate2",
      false, 2);
  // Call `PrefetchContainer` dtor to record the UMA.
  PrefetchDocumentManager::DeleteForCurrentDocument(main_rfh());
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchContainer.ServedCount.SpeculationRule_Immediate2", 2,
      1);
}

// Scenario:
//
// - Prefetch A started.
// - Navigation X started, which matches to A. Blocked by A.
// - Navigation Y started, which matches to A. Blocked by A.
// - A received non-redirect header. Unblocks them as success.
TEST_P(PrefetchServiceTest,
       MultipleConcurrentNavigationBlockUntilHeadThenSuccess) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});

  std::unique_ptr<NavigationResult> nav_res1 = SimulatePartOfNavigation(
      GURL("https://example.com"), /*is_renderer_initiated=*/true,
      /*is_nav_prerender=*/false);
  std::unique_ptr<NavigationResult> nav_res2 = SimulatePartOfNavigation(
      GURL("https://example.com"), /*is_renderer_initiated=*/true,
      /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();

  SendHeadOfResponseAndWait(net::HTTP_OK, kHTMLMimeType,
                            /*use_prefetch_proxy=*/true,
                            {{"X-Testing", "Hello World"}},
                            std::size(kHTMLBody));
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  ExpectPrefetchSuccess(std::size(kHTMLBody),
                        blink::mojom::SpeculationEagerness::kImmediate,
                        /*is_accurate=*/true);

  ExpectServingReaderSuccess(FROM_HERE, nav_res1->serving_handle_future.Take());
  // TODO(crbug.com/356540465): See the bug. Make PrefetchServingMetrics
  // available for multiple concurrent navigations.

  ExpectServingReaderSuccess(FROM_HERE, nav_res2->serving_handle_future.Take());

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 1, 2);
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "SpeculationRule_"
      "Immediate2",
      true, 2);
  // Call `PrefetchContainer` dtor to record the UMA.
  PrefetchDocumentManager::DeleteForCurrentDocument(main_rfh());
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchContainer.ServedCount.SpeculationRule_Immediate2", 2,
      1);
}

// Scenario:
//
// - Prefetch A started with NVS hint.
// - Navigation X started, which is potentially matches and eventually matches
//   to A. Blocked by A.
// - Navigation Y started, which is potentially matches and not eventually
//   matches to A. Blocked by A.
// - A received non-redirect header. Unblocks them as success/fail.
TEST_P(PrefetchServiceTest,
       MultipleConcurrentNavigationBlockUntilHeadThenSuccessFail) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  network::mojom::NoVarySearchPtr no_vary_search_hint =
      network::mojom::NoVarySearch::New();
  no_vary_search_hint->vary_on_key_order = true;
  no_vary_search_hint->search_variance =
      network::mojom::SearchParamsVariance::NewNoVaryParams(
          std::vector<std::string>({"match", "notEventuallyMatch"}));

  MakePrefetchOnMainFrame(
      GURL("https://example.com/?match=0"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/true,
                   blink::mojom::SpeculationEagerness::kImmediate),
      /* referrer */ blink::mojom::Referrer(), std::move(no_vary_search_hint));

  VerifyCommonRequestState(GURL("https://example.com/?match=0"),
                           {.use_prefetch_proxy = true});

  std::unique_ptr<NavigationResult> nav_res1 = SimulatePartOfNavigation(
      GURL("https://example.com/?match=1"), /*is_renderer_initiated=*/true,
      /*is_nav_prerender=*/false);
  std::unique_ptr<NavigationResult> nav_res2 = SimulatePartOfNavigation(
      GURL("https://example.com/?notEventuallyMatch=1"),
      /*is_renderer_initiated=*/true, /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();

  SendHeadOfResponseAndWait(
      net::HTTP_OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/true,
      {{"X-Testing", "Hello World"}, {"No-Vary-Search", "params=(\"match\")"}},
      std::size(kHTMLBody));
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  ExpectPrefetchSuccess(std::size(kHTMLBody),
                        blink::mojom::SpeculationEagerness::kImmediate,
                        /*is_accurate=*/true);

  ExpectServingReaderSuccess(FROM_HERE, nav_res1->serving_handle_future.Take());
  // TODO(crbug.com/356540465): See the bug. Make PrefetchServingMetrics
  // available for multiple concurrent navigations.

  EXPECT_FALSE(nav_res2->serving_handle_future.Take());

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 1, 1);
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "SpeculationRule_"
      "Immediate2",
      true, 2);
  // Call `PrefetchContainer` dtor to record the UMA.
  PrefetchDocumentManager::DeleteForCurrentDocument(main_rfh());
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchContainer.ServedCount.SpeculationRule_Immediate2", 1,
      1);
}

// Scenario:
//
// - Prefetch A started.
// - Navigation X started, which matches to A. Blocked by A.
// - Navigation Y started, which matches to A. Blocked by A.
// - Cookies of domain of A changed.
// - A received non-redirect header. Unblocks them as fail.
//
// This test checks that it is safe to call
// `PrefetchContainer::OnDetectedCookiesChange()` multiple times.
TEST_P(PrefetchServiceTest,

       MultipleConcurrentNavigationBlockUntilHeadThenCookiesChanged) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  VerifyCommonRequestState(GURL("https://example.com"),
                           {.use_prefetch_proxy = true});

  std::unique_ptr<NavigationResult> nav_res1 = SimulatePartOfNavigation(
      GURL("https://example.com"), /*is_renderer_initiated=*/true,
      /*is_nav_prerender=*/false);
  std::unique_ptr<NavigationResult> nav_res2 = SimulatePartOfNavigation(
      GURL("https://example.com"), /*is_renderer_initiated=*/true,
      /*is_nav_prerender=*/false);
  task_environment()->RunUntilIdle();

  ASSERT_TRUE(SetCookie(GURL("https://example.com"), "testing"));

  SendHeadOfResponseAndWait(net::HTTP_OK, kHTMLMimeType,
                            /*use_prefetch_proxy=*/true,
                            {{"X-Testing", "Hello World"}},
                            std::size(kHTMLBody));
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  EXPECT_FALSE(nav_res1->serving_handle_future.Take());

  EXPECT_FALSE(nav_res2->serving_handle_future.Take());

  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.AfterClick.RedirectChainSize", 0);
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "SpeculationRule_"
      "Immediate2",
      true, 2);
  // Call `PrefetchContainer` dtor to record the UMA.
  PrefetchDocumentManager::DeleteForCurrentDocument(main_rfh());
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchContainer.ServedCount.SpeculationRule_Immediate2", 0,
      1);
}

// Scenario:
//
// - Prefetch ahead of prerender A started. The eligibility check is not done
//   yet.
// - Navigation X started, which is potentially matches and eventually matches
//   to A. Blocked by A. (Regard X as prerender, while we don't assume that in
//   this test actually.)
// - The eligibility check of A scceeds. Matching process proceeds and ends as
//   success.
TEST_P(PrefetchServiceTest, PrefetchAheadOfPrerenderSuccess) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kPrerender2FallbackPrefetchSpecRules}, {});

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  PrefetchServiceInjectedEligibilityCheckFuture
      eligibility_check_callback_future(prefetch_service());

  MakePrefetchOnMainFrame(
      GURL("https://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate),
      blink::mojom::Referrer(), network::mojom::NoVarySearchPtr(),
      /*planned_max_preloading_type=*/PreloadingType::kPrerender);

  std::unique_ptr<NavigationResult> nav_res = SimulatePartOfNavigation(
      GURL("https://example.com"), /*is_renderer_initiated=*/true,
      /*is_nav_prerender=*/true);
  task_environment()->RunUntilIdle();

  // The prefetch is a match candidate, but eligibility check is not done yet.
  // Matching process is in progress.
  ASSERT_FALSE(nav_res->serving_handle_future.IsReady());

  // Proceed to the eligibility check.
  eligibility_check_callback_future->Take().Run(
      PreloadingEligibility::kEligible);

  VerifyCommonRequestState(
      GURL("https://example.com"),
      {
          .use_prefetch_proxy = false,
          .sec_purpose_header_value =
              blink::kSecPurposePrefetchPrerenderHeaderValue,
      });

  SendHeadOfResponseAndWait(net::HTTP_OK, kHTMLMimeType,
                            /*use_prefetch_proxy=*/true,
                            {{"X-Testing", "Hello World"}},
                            std::size(kHTMLBody));
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  ExpectPrefetchSuccess(std::size(kHTMLBody),
                        blink::mojom::SpeculationEagerness::kImmediate,
                        /*is_accurate=*/true);

  ExpectServingReaderSuccess(FROM_HERE, nav_res->serving_handle_future.Take());
  // TODO(crbug.com/356540465): See the bug. Make PrefetchServingMetrics
  // available for multiple concurrent navigations.

  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.AfterClick.RedirectChainSize", 1, 1);
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "SpeculationRule_"
      "Immediate2",
      true, 1);
}

// Scenario:
//
// - Prefetch ahead of prerender A started. The eligibility check is not done
//   yet.
// - Navigation X started, which is potentially matches to A. Blocked by A.
//   (Regard X as prerender, while we don't assume that in this test actually.)
// - The eligibility check of A failed (due to non https). Matching process ends
//   with no prefetch.
TEST_P(PrefetchServiceTest, PrefetchAheadOfPrerenderIneligible) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kPrerender2FallbackPrefetchSpecRules}, {});

  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  PrefetchServiceInjectedEligibilityCheckFuture
      eligibility_check_callback_future(prefetch_service());

  MakePrefetchOnMainFrame(
      GURL("http://example.com"),
      PrefetchType(PreloadingTriggerType::kSpeculationRule,
                   /*use_prefetch_proxy=*/false,
                   blink::mojom::SpeculationEagerness::kImmediate),
      blink::mojom::Referrer(), network::mojom::NoVarySearchPtr(),
      /*planned_max_preloading_type=*/PreloadingType::kPrerender);

  std::unique_ptr<NavigationResult> nav_res = SimulatePartOfNavigation(
      GURL("http://example.com"), /*is_renderer_initiated=*/true,
      /*is_nav_prerender=*/true);
  task_environment()->RunUntilIdle();

  // The prefetch is a match candidate, but eligibility check is not done yet.
  // Matching process is in progress.
  ASSERT_FALSE(nav_res->serving_handle_future.IsReady());

  // Proceed to the eligibility check.
  eligibility_check_callback_future->Take().Run(
      PreloadingEligibility::kEligible);

  ASSERT_FALSE(nav_res->serving_handle_future.Take());

  EXPECT_EQ(RequestCount(), 0);
  ExpectPrefetchNotEligible(PreloadingEligibility::kSchemeIsNotHttps,
                            /*is_accurate=*/true);

  // Note that serving metrics is not recorded for the prefetch because
  // `HasPrefetchStatus()` doesn't hold in
  // `PrefetchContainer::UpdateServingPageMetrics()`.
}

TEST_P(PrefetchServiceTest, IsPrefetchDuplicateSameNoVarySearchHint) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  std::unique_ptr<ProbePrefetchRequestStatusListener> probe_listener =
      std::make_unique<ProbePrefetchRequestStatusListener>();

  std::unique_ptr<content::PrefetchRequestStatusListener>
      request_status_listener =
          std::make_unique<TestablePrefetchRequestStatusListener>(
              probe_listener->GetWeakPtr());

  std::vector<std::string> no_vary_params = {"ts"};
  net::HttpNoVarySearchData nvs_hint =
      net::HttpNoVarySearchData::CreateFromNoVaryParams(no_vary_params, false);
  GURL pf_one_url("https://example.com/search?q=ai&ts=1000");
  std::unique_ptr<content::PrefetchHandle> handle =
      MakePrefetchFromBrowserContext(pf_one_url, nvs_hint, {},
                                     std::move(request_status_listener));
  task_environment()->RunUntilIdle();

  // Test with the "no-vary" param value changed.
  GURL pf_two_url("https://example.com/search?q=ai&ts=1001");
  EXPECT_TRUE(browser_context()->IsPrefetchDuplicate(pf_two_url, nvs_hint));

  // Test with an additional query parameter.
  GURL pf_three_url("https://example.com/search?q=ai&ts=1000&qsubts=1000");
  EXPECT_FALSE(browser_context()->IsPrefetchDuplicate(pf_three_url, nvs_hint));

  // Test with the same params with different values.
  GURL pf_four_url("https://example.com/search?q=dogs&ts=1002");
  EXPECT_FALSE(browser_context()->IsPrefetchDuplicate(pf_four_url, nvs_hint));
}

// These tests check the behavior of
// `PrefetchService::AddPrefetchContainerWithoutStartingPrefetch()` if an old
// prefetch is registered and yet another new prefetch for the same key is
// added.
class PrefetchServiceAddPrefetchContainerTest
    : public PrefetchServiceTestBase,
      public WithPrefetchRearchParam,
      public ::testing::WithParamInterface<PrefetchRearchParam> {
 public:
  PrefetchServiceAddPrefetchContainerTest()
      : WithPrefetchRearchParam(GetParam()) {}

  void InitScopedFeatureList() override {
    InitBaseParams();
    InitRearchFeatures();
    scoped_feature_list_for_prerender2_fallback_.InitWithFeatures(
        {features::kPrerender2FallbackPrefetchSpecRules}, {});
  }

  std::unique_ptr<const PrefetchRequest> CreateSpeculationRulesPrefetchRequest(
      const blink::DocumentToken& document_token,
      const GURL& prefetch_url,
      PreloadingType planned_max_preloading_type) {
    auto prefetch_type =
        PrefetchType(PreloadingTriggerType::kSpeculationRule,
                     /*use_prefetch_proxy=*/true,
                     blink::mojom::SpeculationEagerness::kImmediate);

    auto* preloading_data =
        PreloadingData::GetOrCreateForWebContents(web_contents());
    PreloadingURLMatchCallback matcher =
        PreloadingDataImpl::GetPrefetchServiceMatcher(
            prefetch_service(), PrefetchKey(document_token, prefetch_url));

    auto* attempt = static_cast<PreloadingAttemptImpl*>(
        preloading_data->AddPreloadingAttempt(
            GetPredictorForPreloadingTriggerType(prefetch_type.trigger_type()),
            PreloadingType::kPrefetch, std::move(matcher),
            web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId()));

    attempt->SetSpeculationEagerness(prefetch_type.GetEagerness());

    return PrefetchRequest::CreateRendererInitiated(
        *main_rfhi(), document_token, prefetch_url, std::move(prefetch_type),
        blink::mojom::Referrer(), std::make_optional(SpeculationRulesTags()),
        /*no_vary_search_hint=*/std::nullopt,
        /*priority=*/std::nullopt,
        /*prefetch_document_manager=*/nullptr,
        PreloadPipelineInfo::Create(planned_max_preloading_type),
        attempt->GetWeakPtr());
  }

  base::WeakPtr<PrefetchContainer> CreateSpeculationRulesPrefetchContainer(
      const blink::DocumentToken& document_token,
      const GURL& prefetch_url,
      PreloadingType planned_max_preloading_type) {
    return prefetch_service()
        .AddPrefetchRequestWithoutStartingPrefetchForTesting(
            CreateSpeculationRulesPrefetchRequest(document_token, prefetch_url,
                                                  planned_max_preloading_type));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_for_prerender2_fallback_;
};

INSTANTIATE_TEST_SUITE_P(ParametrizedTests,
                         PrefetchServiceAddPrefetchContainerTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

TEST_P(PrefetchServiceAddPrefetchContainerTest, PreserveOldIfOldIsAlive) {
  blink::DocumentToken document_token;

  auto prefetch_container1 = CreateSpeculationRulesPrefetchContainer(
      document_token, GURL("https://example.com"), PreloadingType::kPrefetch);
  PreloadingAttempt* attempt1 = prefetch_container1->request().attempt();

  auto prefetch_container2 = CreateSpeculationRulesPrefetchContainer(
      document_token, GURL("https://example.com"), PreloadingType::kPrefetch);

  std::vector<std::pair<GURL, base::WeakPtr<PrefetchContainer>>> prefetches =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(document_token, GURL("https://example.com")));
  ASSERT_EQ(1u, prefetches.size());
  base::WeakPtr<PrefetchContainer> prefetch_container = prefetches[0].second;

  ASSERT_EQ(attempt1, prefetch_container->request().attempt());
}

TEST_P(PrefetchServiceAddPrefetchContainerTest, PreserveOldIfOldIsStarted) {
  blink::DocumentToken document_token;

  auto prefetch_container1 = CreateSpeculationRulesPrefetchContainer(
      document_token, GURL("https://example.com"), PreloadingType::kPrefetch);
  PreloadingAttempt* attempt1 = prefetch_container1->request().attempt();
  prefetch_container1->SimulatePrefetchEligibleForTest();
  prefetch_container1->SimulatePrefetchStartedForTest();

  auto prefetch_container2 = CreateSpeculationRulesPrefetchContainer(
      document_token, GURL("https://example.com"), PreloadingType::kPrefetch);

  std::vector<std::pair<GURL, base::WeakPtr<PrefetchContainer>>> prefetches =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(document_token, GURL("https://example.com")));
  ASSERT_EQ(1u, prefetches.size());
  base::WeakPtr<PrefetchContainer> prefetch_container = prefetches[0].second;

  ASSERT_EQ(attempt1, prefetch_container->request().attempt());
}

TEST_P(PrefetchServiceAddPrefetchContainerTest,
       PreservesOldIfOldIsAheadOfPrerender) {
  blink::DocumentToken document_token;

  auto prefetch_container1 = CreateSpeculationRulesPrefetchContainer(
      document_token, GURL("https://example.com"), PreloadingType::kPrerender);
  PreloadingAttempt* attempt1 = prefetch_container1->request().attempt();

  auto prefetch_container2 = CreateSpeculationRulesPrefetchContainer(
      document_token, GURL("https://example.com"), PreloadingType::kPrefetch);

  std::vector<std::pair<GURL, base::WeakPtr<PrefetchContainer>>> prefetches =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(document_token, GURL("https://example.com")));
  ASSERT_EQ(1u, prefetches.size());
  base::WeakPtr<PrefetchContainer> prefetch_container = prefetches[0].second;

  ASSERT_EQ(attempt1, prefetch_container->request().attempt());
}

TEST_P(PrefetchServiceAddPrefetchContainerTest,
       ReplacesOldWithNewIfOldIsAheadOfPrerenderAndNotServable) {
  blink::DocumentToken document_token;

  auto prefetch_container1 = CreateSpeculationRulesPrefetchContainer(
      document_token, GURL("https://example.com"), PreloadingType::kPrerender);
  prefetch_container1->SimulatePrefetchFailedIneligibleForTest(
      PreloadingEligibility::kDataSaverEnabled);

  auto prefetch_container2 = CreateSpeculationRulesPrefetchContainer(
      document_token, GURL("https://example.com"), PreloadingType::kPrefetch);
  PreloadingAttempt* attempt2 = prefetch_container2->request().attempt();

  std::vector<std::pair<GURL, base::WeakPtr<PrefetchContainer>>> prefetches =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(document_token, GURL("https://example.com")));
  ASSERT_EQ(1u, prefetches.size());
  base::WeakPtr<PrefetchContainer> prefetch_container = prefetches[0].second;

  ASSERT_EQ(attempt2, prefetch_container->request().attempt());
}

TEST_P(PrefetchServiceAddPrefetchContainerTest,
       TakesOldWithAttributeMigrationIfNewIsAheadOfPrerender) {
  blink::DocumentToken document_token;

  auto prefetch_container1 = CreateSpeculationRulesPrefetchContainer(
      document_token, GURL("https://example.com"), PreloadingType::kPrefetch);
  PreloadingAttempt* attempt1 = prefetch_container1->request().attempt();

  auto prefetch_container2 = CreateSpeculationRulesPrefetchContainer(
      document_token, GURL("https://example.com"), PreloadingType::kPrerender);

  {
    std::vector<std::pair<GURL, base::WeakPtr<PrefetchContainer>>> prefetches =
        prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
            PrefetchKey(document_token, GURL("https://example.com")));
    ASSERT_EQ(1u, prefetches.size());
    base::WeakPtr<PrefetchContainer> prefetch_container = prefetches[0].second;

    ASSERT_EQ(attempt1, prefetch_container->request().attempt());
    ASSERT_TRUE(prefetch_container->IsLikelyAheadOfPrerender());
  }

  // `prefetch_container1` now inherits a property `IsLikelyAheadOfPrerender()`.
  // So, it wins when yet another one is about to be added.

  auto prefetch_container3 = CreateSpeculationRulesPrefetchContainer(
      document_token, GURL("https://example.com"), PreloadingType::kPrefetch);

  {
    std::vector<std::pair<GURL, base::WeakPtr<PrefetchContainer>>> prefetches =
        prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
            PrefetchKey(document_token, GURL("https://example.com")));
    ASSERT_EQ(1u, prefetches.size());
    base::WeakPtr<PrefetchContainer> prefetch_container = prefetches[0].second;

    ASSERT_EQ(attempt1, prefetch_container->request().attempt());
  }
}

TEST_P(PrefetchServiceAddPrefetchContainerTest,
       ConflictResolutionAndUnifiedDeduplication) {
  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  blink::DocumentToken document_token;
  const GURL kUrl("https://example.com/page");

  // This test checks the behavior of:
  // - The current conflict resolution in
  //   `PrefetchService::AddPrefetchRequestInternal()` (controlled by its
  //   `Action`), and
  // - The unified deduplication to be placed around
  //   `PrefetchService::AddPrefetchRequestInternal()`.
  //
  // This test goes/will go through both by triggering
  // `PrefetchService::AddPrefetchRequestWithHandle()`.
  //
  // The results of conflict resolution/deduplication are observed via
  // `total_requests()` (the cumulative number of network requests, either as a
  // PrePrefetch or main-thread prefetch depending on
  // `force_off_the_main_thread`).
  //
  // The force-OMT path is triggered BEFORE conflict resolution in
  // `PrefetchService::AddPrefetchRequestInternal()`, so `total_requests()`
  // differs when `force_off_the_main_thread` is enabled.

  // 1. Scenario for `kTakeOldWithMigration`: two prefetches with the same URL
  // are merged, and a handle with `!IsAlive()` is returned for the second
  // request.
  std::unique_ptr<PrefetchHandle> handle1 =
      prefetch_service().AddPrefetchRequestWithHandle(
          CreateSpeculationRulesPrefetchRequest(document_token, kUrl,
                                                PreloadingType::kPrefetch));
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(handle1->IsAlive());
  base::WeakPtr<PrefetchContainer> prefetch_container1;
  {
    std::vector<std::pair<GURL, base::WeakPtr<PrefetchContainer>>> prefetches =
        prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
            PrefetchKey(document_token, kUrl));
    ASSERT_EQ(1u, prefetches.size());
    prefetch_container1 = prefetches[0].second;
  }
  ASSERT_TRUE(prefetch_container1);
  EXPECT_EQ(prefetch_container1->IsConstructedFromPrePrefetch(),
            GetParam().force_off_the_main_thread);
  PreloadingAttempt* attempt1 = prefetch_container1->request().attempt();
  EXPECT_EQ(test_url_loader_factory_.total_requests(), 1u);

  std::unique_ptr<PrefetchHandle> handle2 =
      prefetch_service().AddPrefetchRequestWithHandle(
          CreateSpeculationRulesPrefetchRequest(document_token, kUrl,
                                                PreloadingType::kPrefetch));
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(handle2->IsAlive());
  ASSERT_TRUE(handle1->IsAlive());
  ASSERT_TRUE(prefetch_container1);
  EXPECT_EQ(attempt1, prefetch_container1->request().attempt());
  // For the force-OMT path: it doesn't perform deduplication before sending
  // network requests, so we observe two network requests here. Still, the two
  // requests are deduplicated via conflict resolution in
  // `AddPrefetchRequestInternal()` upon promotion, leaving one merged
  // `PrefetchContainer` with `!handle2->IsAlive()`.
  // TODO(crbug.com/577560692): Update this to `1u` once the force-OMT path
  // goes through unified deduplication before sending network requests.
  EXPECT_EQ(test_url_loader_factory_.total_requests(),
            GetParam().force_off_the_main_thread ? 2u : 1u);

  // 2. Scenario for `kReplaceOldWithNew`: an existing `PrefetchContainer` with
  // the same URL (`prefetch_container1`) is not servable, so a new prefetch
  // network request is issued while evicting the existing one.
  MakeResponseAndWait(net::HTTP_INTERNAL_SERVER_ERROR, net::OK, kHTMLMimeType,
                      /*use_prefetch_proxy=*/false, {}, "");
  ASSERT_TRUE(prefetch_container1);
  EXPECT_EQ(prefetch_container1->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kNotServable);

  std::unique_ptr<PrefetchHandle> handle3 =
      prefetch_service().AddPrefetchRequestWithHandle(
          CreateSpeculationRulesPrefetchRequest(document_token, kUrl,
                                                PreloadingType::kPrefetch));
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(handle1->IsAlive());
  EXPECT_FALSE(prefetch_container1);
  ASSERT_TRUE(handle3->IsAlive());
  base::WeakPtr<PrefetchContainer> prefetch_container3;
  {
    std::vector<std::pair<GURL, base::WeakPtr<PrefetchContainer>>> prefetches =
        prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
            PrefetchKey(document_token, kUrl));
    ASSERT_EQ(1u, prefetches.size());
    prefetch_container3 = prefetches[0].second;
  }
  ASSERT_TRUE(prefetch_container3);
  EXPECT_NE(attempt1, prefetch_container3->request().attempt());
  EXPECT_EQ(prefetch_container3->IsConstructedFromPrePrefetch(),
            GetParam().force_off_the_main_thread);
  // One new network request is observed for `handle3`; regardless of whether
  // the force-OMT path is used, the request is not deduplicated.
  EXPECT_EQ(test_url_loader_factory_.total_requests(),
            GetParam().force_off_the_main_thread ? 3u : 2u);
}

// Tests behavior of concurrent prefetches.
//
// Scenario:
//
// - Three prefetch are triggered.
// - `PrefetchScheduler` starts the two of them.
// - The second one ended.
// - `PrefetchScheduler` starts the last one.
TEST_P(PrefetchServiceTest, PrefetchScheduler_RunsTwoConcurrentPrefetches) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{features::kPrefetchSchedulerTesting,
        {{"kPrefetchSchedulerTestingActiveSetSizeLimitForBase", "2"},
         {"kPrefetchSchedulerTestingActiveSetSizeLimitForBurst", "2"}}}},
      {});

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const auto url_1 = GURL("https://example.com/one");
  const auto url_2 = GURL("https://example.com/two");
  const auto url_3 = GURL("https://example.com/three");
  auto handle_1 =
      MakePrefetchFromBrowserContext(url_1, std::nullopt, {}, nullptr);
  auto handle_2 =
      MakePrefetchFromBrowserContext(url_2, std::nullopt, {}, nullptr);
  auto handle_3 =
      MakePrefetchFromBrowserContext(url_3, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> prefetch_container1, prefetch_container2,
      prefetch_container3;
  std::tie(std::ignore, prefetch_container1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_1))[0];
  std::tie(std::ignore, prefetch_container2) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_2))[0];
  std::tie(std::ignore, prefetch_container3) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_3))[0];

  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container3->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);

  handle_2.reset();
  EXPECT_FALSE(prefetch_container2);
  // Resolve `PrefetchScheduler::ProgressAsync()`.
  task_environment()->RunUntilIdle();

  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container3->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
}

// Tests prioritizing behavior.
//
// Scenario:
//
// - Two prefetches are triggered.
// - A prefetch is triggered with high priority.
// - `PrefetchScheduler` starts the later one.
TEST_P(PrefetchServiceTest, PrefetchScheduler_Prioritize) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{features::kPrefetchSchedulerTesting,
        {{"kPrefetchSchedulerTestingActiveSetSizeLimitForBase", "1"},
         {"kPrefetchSchedulerTestingActiveSetSizeLimitForBurst", "1"}}}},
      {});

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  prefetch_service()
      .GetPrefetchSchedulerForTesting()
      .SetCalculatePriorityForTesting(
          base::BindRepeating([](const PrefetchContainer& prefetch_container) {
            if (prefetch_container.GetURL().possibly_invalid_spec().ends_with(
                    "?prioritize=1")) {
              return PrefetchSchedulerPriority::kHighTest;
            }

            return PrefetchSchedulerPriority::kBase;
          }));

  const auto url_1 = GURL("https://example.com/one");
  const auto url_2 = GURL("https://example.com/two");
  const auto url_3 = GURL("https://example.com/two?prioritize=1");
  auto handle_1 =
      MakePrefetchFromBrowserContext(url_1, std::nullopt, {}, nullptr);
  auto handle_2 =
      MakePrefetchFromBrowserContext(url_2, std::nullopt, {}, nullptr);
  auto handle_3 =
      MakePrefetchFromBrowserContext(url_3, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> prefetch_container1, prefetch_container2,
      prefetch_container3;
  std::tie(std::ignore, prefetch_container1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_1))[0];
  std::tie(std::ignore, prefetch_container2) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_2))[0];
  std::tie(std::ignore, prefetch_container3) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_3))[0];

  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container3->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);

  handle_1.reset();
  EXPECT_FALSE(prefetch_container1);
  // Resolve `PrefetchScheduler::ProgressAsync()`.
  task_environment()->RunUntilIdle();

  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container3->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
}

// Tests bursting behavior.
//
// Scenario:
//
// - Two prefetches are triggered.
// - `PrefetchScheduler` starts the first one.
// - Two prefetches are triggered with burst.
// - `PrefetchScheduler` starts the third one.
// - The third one ended.
// - `PrefetchScheduler` starts the fourth one.
TEST_P(PrefetchServiceTest, PrefetchScheduler_Burst) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {
          {features::kPrefetchSchedulerTesting,
           {{"kPrefetchSchedulerTestingActiveSetSizeLimitForBase", "1"},
            {"kPrefetchSchedulerTestingActiveSetSizeLimitForBurst", "2"}}},
      },
      {});

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  prefetch_service()
      .GetPrefetchSchedulerForTesting()
      .SetCalculatePriorityForTesting(
          base::BindRepeating([](const PrefetchContainer& prefetch_container) {
            if (prefetch_container.GetURL().possibly_invalid_spec().ends_with(
                    "?burst=1")) {
              return PrefetchSchedulerPriority::kBurstTest;
            }

            return PrefetchSchedulerPriority::kBase;
          }));

  const auto url_1 = GURL("https://example.com/one");
  const auto url_2 = GURL("https://example.com/two");
  const auto url_3 = GURL("https://example.com/three?burst=1");
  const auto url_4 = GURL("https://example.com/four?burst=1");
  auto handle_1 =
      MakePrefetchFromBrowserContext(url_1, std::nullopt, {}, nullptr);
  auto handle_2 =
      MakePrefetchFromBrowserContext(url_2, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> prefetch_container1, prefetch_container2,
      prefetch_container3, prefetch_container4;
  std::tie(std::ignore, prefetch_container1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_1))[0];
  std::tie(std::ignore, prefetch_container2) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_2))[0];

  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);

  auto handle_3 =
      MakePrefetchFromBrowserContext(url_3, std::nullopt, {}, nullptr);
  auto handle_4 =
      MakePrefetchFromBrowserContext(url_4, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  std::tie(std::ignore, prefetch_container3) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_3))[0];
  std::tie(std::ignore, prefetch_container4) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_4))[0];

  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container3->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container4->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);

  handle_3.reset();
  EXPECT_FALSE(prefetch_container3);
  // Resolve `PrefetchScheduler::ProgressAsync()`.
  task_environment()->RunUntilIdle();

  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container4->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
}

// Tests bursting behavior.
//
// Scenario:
//
// - Two prefetches are triggered.
// - Two prefetches are triggered with burst.
// - `PrefetchScheduler` starts the first and third one.
// - The third one ended.
// - `PrefetchScheduler` starts the forth one.
// - The first one ended.
// - `PrefetchScheduler` doesn't start the second one as
//   `ActiveSetSizeLimitForBase` is 1.
TEST_P(PrefetchServiceTest, PrefetchScheduler_BurstTakesPriority) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {
          {features::kPrefetchSchedulerTesting,
           {{"kPrefetchSchedulerTestingActiveSetSizeLimitForBase", "1"},
            {"kPrefetchSchedulerTestingActiveSetSizeLimitForBurst", "2"}}},
      },
      {});

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  prefetch_service()
      .GetPrefetchSchedulerForTesting()
      .SetCalculatePriorityForTesting(
          base::BindRepeating([](const PrefetchContainer& prefetch_container) {
            if (prefetch_container.GetURL().possibly_invalid_spec().ends_with(
                    "?burst=1")) {
              return PrefetchSchedulerPriority::kBurstTest;
            }

            return PrefetchSchedulerPriority::kBase;
          }));

  const auto url_1 = GURL("https://example.com/one");
  const auto url_2 = GURL("https://example.com/two");
  const auto url_3 = GURL("https://example.com/three?burst=1");
  const auto url_4 = GURL("https://example.com/four?burst=1");
  auto handle_1 =
      MakePrefetchFromBrowserContext(url_1, std::nullopt, {}, nullptr);
  auto handle_2 =
      MakePrefetchFromBrowserContext(url_2, std::nullopt, {}, nullptr);
  auto handle_3 =
      MakePrefetchFromBrowserContext(url_3, std::nullopt, {}, nullptr);
  auto handle_4 =
      MakePrefetchFromBrowserContext(url_4, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> prefetch_container1, prefetch_container2,
      prefetch_container3, prefetch_container4;
  std::tie(std::ignore, prefetch_container1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_1))[0];
  std::tie(std::ignore, prefetch_container2) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_2))[0];
  std::tie(std::ignore, prefetch_container3) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_3))[0];
  std::tie(std::ignore, prefetch_container4) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_4))[0];

  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container3->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container4->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);

  handle_3.reset();
  EXPECT_FALSE(prefetch_container3);
  // Resolve `PrefetchScheduler::ProgressAsync()`.
  task_environment()->RunUntilIdle();

  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container4->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);

  handle_1.reset();
  EXPECT_FALSE(prefetch_container1);
  // Resolve `PrefetchScheduler::ProgressAsync()`.
  task_environment()->RunUntilIdle();

  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container4->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
}

// Tests bursting behavior with `kWebViewPrefetchHighestPrefetchPriority`.
//
// Scenario:
//
// - `kPrefetchSchedulerTesting`, `kPrerender2FallbackPrefetchSpecRules`, and
//   `kPrefetchMultipleActiveSetSizeLimitForBase` are disabled (simulating
//   Android WebView), and `kWebViewPrefetchHighestPrefetchPriority` is enabled
//   with burst limit 3.
// - Three prefetches with highest priority are triggered.
// - `PrefetchScheduler` starts all three of them concurrently.
// - A fourth prefetch is triggered and stays eligible as the burst limit is 3.
TEST_P(PrefetchServiceTest,
       PrefetchScheduler_BurstWithWebViewPrefetchHighestPrefetchPriority) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {
          {features::kWebViewPrefetchHighestPrefetchPriority,
           {{"WebViewPrefetchHighestPrefetchPriorityBurstLimit", "3"}}},
      },
      {features::kPrerender2FallbackPrefetchSpecRules,
       features::kPrefetchMultipleActiveSetSizeLimitForBase,
       features::kPrefetchSchedulerTesting});

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const auto url_1 = GURL("https://example.com/one");
  const auto url_2 = GURL("https://example.com/two");
  const auto url_3 = GURL("https://example.com/three");
  const auto url_4 = GURL("https://example.com/four");
  auto handle_1 =
      MakePrefetchFromBrowserContext(url_1, std::nullopt, {}, nullptr);
  auto handle_2 =
      MakePrefetchFromBrowserContext(url_2, std::nullopt, {}, nullptr);
  auto handle_3 =
      MakePrefetchFromBrowserContext(url_3, std::nullopt, {}, nullptr);
  auto handle_4 =
      MakePrefetchFromBrowserContext(url_4, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> prefetch_container1, prefetch_container2,
      prefetch_container3, prefetch_container4;
  std::tie(std::ignore, prefetch_container1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_1))[0];
  std::tie(std::ignore, prefetch_container2) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_2))[0];
  std::tie(std::ignore, prefetch_container3) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_3))[0];
  std::tie(std::ignore, prefetch_container4) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_4))[0];

  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container3->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container4->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
}

// Tests bursting behavior with `kPrefetchSchedulerBurstLimitPerPriority`.
//
// Scenario:
//
// - `kPrefetchSchedulerBurstLimitPerPriority` is enabled.
// - `kPrerender2FallbackPrefetchSpecRules` is enabled with `kBurst` policy
//   (limit is base + 1 = 2).
// - `kWebViewPrefetchHighestPrefetchPriority` is enabled with burst limit 4.
// - `kPrefetchMultipleActiveSetSizeLimitForBase` is disabled (base limit is 1).
// - Interleaved prefetches are triggered in order:
//   `webview_1` -> `prerender_1` -> `webview_2` -> `prerender_2` ->
//   `webview_3` -> `prerender_3` -> `webview_4`.
// - Initial saturation:
//   - `webview_1` starts (active: 1).
//   - `prerender_1` starts (active: 2).
//   - `webview_2` starts (active: 3).
//   - `prerender_2` stays eligible because prerender burst limit (2) is
//     exceeded.
//   - `webview_3` starts (active: 4) because webview burst limit (4) allows it,
//     bypassing queued higher-priority `prerender_2`.
//   - `prerender_3` stays eligible because prerender burst limit is exceeded.
//   - `webview_4` stays eligible because webview burst limit (4) is reached.
// - Drain phase:
//   - Reset `handle_w1` (active: 4 -> 3). `webview_4` starts because webview
//     burst limit is 4 (active: 3 -> 4), bypassing `prerender_2`/`prerender_3`
//     whose limit (2) is still exceeded.
//   - Reset `handle_w2` and `handle_w3` (active: 4 -> 2). `prerender_2` and
//     `prerender_3` remain eligible because active set size is still >= 2.
//   - Reset `handle_w4` (active: 2 -> 1). Prerender limit (2) is no longer
//     exceeded; higher-priority `prerender_2` starts (active: 1 -> 2).
//   - Reset `handle_p1` (active: 2 -> 1). `prerender_3` starts (active: 1 ->
//   2).
TEST_P(PrefetchServiceTest,
       PrefetchScheduler_BurstLimitPerPriority_MixedBurst) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {
          {features::kPrefetchSchedulerBurstLimitPerPriority, {}},
          {features::kPrerender2FallbackPrefetchSpecRules,
           {{"kPrerender2FallbackPrefetchSchedulerPolicy", "Burst"}}},
          {features::kWebViewPrefetchHighestPrefetchPriority,
           {{"WebViewPrefetchHighestPrefetchPriorityBurstLimit", "4"}}},
      },
      {features::kPrefetchMultipleActiveSetSizeLimitForBase,
       features::kPrefetchSchedulerTesting});

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  prefetch_service()
      .GetPrefetchSchedulerForTesting()
      .SetCalculatePriorityForTesting(
          base::BindRepeating([](const PrefetchContainer& prefetch_container) {
            const std::string& spec =
                prefetch_container.GetURL().possibly_invalid_spec();
            if (spec.find("prerender") != std::string::npos) {
              return PrefetchSchedulerPriority::kBurstAheadOfPrerender;
            }

            if (spec.find("webview") != std::string::npos) {
              return PrefetchSchedulerPriority::kBurstForPrefetchPriority;
            }

            return PrefetchSchedulerPriority::kBase;
          }));

  const auto url_prerender_1 = GURL("https://example.com/prerender_1");
  const auto url_prerender_2 = GURL("https://example.com/prerender_2");
  const auto url_prerender_3 = GURL("https://example.com/prerender_3");
  const auto url_webview_1 = GURL("https://example.com/webview_1");
  const auto url_webview_2 = GURL("https://example.com/webview_2");
  const auto url_webview_3 = GURL("https://example.com/webview_3");
  const auto url_webview_4 = GURL("https://example.com/webview_4");

  auto handle_w1 =
      MakePrefetchFromBrowserContext(url_webview_1, std::nullopt, {}, nullptr);
  auto handle_p1 = MakePrefetchFromBrowserContext(url_prerender_1, std::nullopt,
                                                  {}, nullptr);
  auto handle_w2 =
      MakePrefetchFromBrowserContext(url_webview_2, std::nullopt, {}, nullptr);
  auto handle_p2 = MakePrefetchFromBrowserContext(url_prerender_2, std::nullopt,
                                                  {}, nullptr);
  auto handle_w3 =
      MakePrefetchFromBrowserContext(url_webview_3, std::nullopt, {}, nullptr);
  auto handle_p3 = MakePrefetchFromBrowserContext(url_prerender_3, std::nullopt,
                                                  {}, nullptr);
  auto handle_w4 =
      MakePrefetchFromBrowserContext(url_webview_4, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> pc_p1, pc_p2, pc_p3, pc_w1, pc_w2, pc_w3,
      pc_w4;
  std::tie(std::ignore, pc_p1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_prerender_1))[0];
  std::tie(std::ignore, pc_p2) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_prerender_2))[0];
  std::tie(std::ignore, pc_p3) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_prerender_3))[0];
  std::tie(std::ignore, pc_w1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_webview_1))[0];
  std::tie(std::ignore, pc_w2) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_webview_2))[0];
  std::tie(std::ignore, pc_w3) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_webview_3))[0];
  std::tie(std::ignore, pc_w4) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_webview_4))[0];

  ASSERT_TRUE(pc_p1);
  ASSERT_TRUE(pc_p2);
  ASSERT_TRUE(pc_p3);
  ASSERT_TRUE(pc_w1);
  ASSERT_TRUE(pc_w2);
  ASSERT_TRUE(pc_w3);
  ASSERT_TRUE(pc_w4);

  // Prerender burst limit is 2. `pc_p1` started (active set size was 1 -> 2),
  // but `pc_p2` and `pc_p3` remained eligible because active set size was >= 2.
  ASSERT_EQ(pc_p1->GetLoadState(), PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(pc_p2->GetLoadState(), PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(pc_p3->GetLoadState(), PrefetchContainer::LoadState::kEligible);

  // WebView burst limit is 4. `pc_w1`, `pc_w2`, and `pc_w3` started (active
  // set size reached 4). `pc_w4` remained eligible as limit 4 was reached.
  ASSERT_EQ(pc_w1->GetLoadState(), PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(pc_w2->GetLoadState(), PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(pc_w3->GetLoadState(), PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(pc_w4->GetLoadState(), PrefetchContainer::LoadState::kEligible);

  // 1. Reset `handle_w1`. Active set drops from 4 -> 3. `pc_w4` (WebView limit
  // 4) should start (3 < 4), bypassing `pc_p2`/`pc_p3` whose limit (2) is still
  // exceeded (3 >= 2). Active set returns to 4.
  handle_w1.reset();
  EXPECT_FALSE(pc_w1);
  task_environment()->RunUntilIdle();

  ASSERT_EQ(pc_p2->GetLoadState(), PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(pc_p3->GetLoadState(), PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(pc_w4->GetLoadState(), PrefetchContainer::LoadState::kStarted);

  // 2. Reset `handle_w2` and `handle_w3`. Active set drops from 4 -> 2.
  // `pc_p2` and `pc_p3` remain eligible because active set size is still >= 2.
  handle_w2.reset();
  EXPECT_FALSE(pc_w2);
  handle_w3.reset();
  EXPECT_FALSE(pc_w3);
  task_environment()->RunUntilIdle();

  ASSERT_EQ(pc_p2->GetLoadState(), PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(pc_p3->GetLoadState(), PrefetchContainer::LoadState::kEligible);

  // 3. Reset `handle_w4`. Active set drops from 2 -> 1 (`pc_p1`).
  // Prerender limit (2) is no longer exceeded; higher-priority `pc_p2` starts.
  handle_w4.reset();
  EXPECT_FALSE(pc_w4);
  task_environment()->RunUntilIdle();

  ASSERT_EQ(pc_p2->GetLoadState(), PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(pc_p3->GetLoadState(), PrefetchContainer::LoadState::kEligible);

  // 4. Reset `handle_p1`. Active set drops from 2 -> 1 (`pc_p2`).
  // `pc_p3` now starts.
  handle_p1.reset();
  EXPECT_FALSE(pc_p1);
  task_environment()->RunUntilIdle();

  ASSERT_EQ(pc_p2->GetLoadState(), PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(pc_p3->GetLoadState(), PrefetchContainer::LoadState::kStarted);
}

// Tests query parameter based burst behavior.
//
// Scenario:
//
// - Base limit is 1, extra burst limit is 1 (burst limit is 2).
// - Two normal prefetches (`url_1`, `url_2`) are triggered.
// - `PrefetchScheduler` starts `url_1`, while `url_2` is queued.
// - A prefetch with a non-matching query param (`url_3`, pf=other) is triggered
//   and queued.
// - A first prefetch with the matching query param (`url_4`, pf=op) is
//   triggered.
// - `PrefetchScheduler` starts `url_4` immediately using the burst capacity
//   (active set size reaches 2).
// - A second prefetch with the matching query param (`url_5`, pf=op) is
//   triggered and queued as the burst limit (2) is reached.
// - `url_1` ended.
// - `PrefetchScheduler` starts `url_5` ahead of the earlier queued normal
//   prefetches (`url_2`, `url_3`).
// - `url_4` ended.
// - `PrefetchScheduler` does not start `url_2` or `url_3` as `url_5` is still
//   running and `ActiveSetSizeLimitForBase` is 1.
// - `url_5` ended.
// - `PrefetchScheduler` starts `url_2`.
TEST_P(PrefetchServiceTest, PrefetchScheduler_QueryParamBurst) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {
          {features::kPrefetchSchedulerBurstQueryParam,
           {{"key", "pf"}, {"value", "op"}, {"extra_limit", "1"}}},
      },
      {features::kPrefetchSchedulerTesting,
       features::kPrefetchMultipleActiveSetSizeLimitForBase});

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const auto url_1 = GURL("https://example.com/normal1");
  const auto url_2 = GURL("https://example.com/normal2");
  const auto url_3 = GURL("https://example.com/other?pf=other");
  const auto url_4 = GURL("https://example.com/target?pf=op");
  const auto url_5 = GURL("https://example.com/target2?pf=op");

  auto handle_1 = MakePrefetchFromBrowserContext(
      url_1, std::nullopt, {}, nullptr, base::Seconds(60 * 10), false,
      PrefetchPriority::kMedium);
  auto handle_2 = MakePrefetchFromBrowserContext(
      url_2, std::nullopt, {}, nullptr, base::Seconds(60 * 10), false,
      PrefetchPriority::kMedium);
  auto handle_3 = MakePrefetchFromBrowserContext(
      url_3, std::nullopt, {}, nullptr, base::Seconds(60 * 10), false,
      PrefetchPriority::kMedium);
  task_environment()->RunUntilIdle();

  base::WeakPtr<PrefetchContainer> prefetch_container1, prefetch_container2,
      prefetch_container3, prefetch_container4, prefetch_container5;
  std::tie(std::ignore, prefetch_container1) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_1))[0];
  std::tie(std::ignore, prefetch_container2) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_2))[0];
  std::tie(std::ignore, prefetch_container3) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_3))[0];

  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container3->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);

  auto handle_4 = MakePrefetchFromBrowserContext(
      url_4, std::nullopt, {}, nullptr, base::Seconds(60 * 10), false,
      PrefetchPriority::kMedium);
  auto handle_5 = MakePrefetchFromBrowserContext(
      url_5, std::nullopt, {}, nullptr, base::Seconds(60 * 10), false,
      PrefetchPriority::kMedium);
  task_environment()->RunUntilIdle();

  std::tie(std::ignore, prefetch_container4) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_4))[0];
  std::tie(std::ignore, prefetch_container5) =
      prefetch_service().GetAllForUrlWithoutRefAndQueryForTesting(
          PrefetchKey(std::nullopt, url_5))[0];

  ASSERT_EQ(prefetch_container1->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container3->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container4->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container5->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);

  handle_1.reset();
  EXPECT_FALSE(prefetch_container1);
  // Resolve `PrefetchScheduler::ProgressAsync()`.
  task_environment()->RunUntilIdle();

  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container3->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container4->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container5->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);

  handle_4.reset();
  EXPECT_FALSE(prefetch_container4);
  // Resolve `PrefetchScheduler::ProgressAsync()`.
  task_environment()->RunUntilIdle();

  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container3->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);
  ASSERT_EQ(prefetch_container5->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);

  handle_5.reset();
  EXPECT_FALSE(prefetch_container5);
  // Resolve `PrefetchScheduler::ProgressAsync()`.
  task_environment()->RunUntilIdle();

  ASSERT_EQ(prefetch_container2->GetLoadState(),
            PrefetchContainer::LoadState::kStarted);
  ASSERT_EQ(prefetch_container3->GetLoadState(),
            PrefetchContainer::LoadState::kEligible);

  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchContainer.IsServed.BurstQueryParam", false, 2);
}

// Tests `Prefetch.PrefetchContainer.IsServed.BurstQueryParam` when the feature
// is enabled.
//
// Scenario:
//
// - A prefetch with the matching query param (pf=op) is served to navigation.
// - A prefetch with the matching query param (pf=op) is not served.
// - A prefetch with a non-matching query param (pf=other) is not served.
// - When the prefetch containers are destroyed, `IsServed.BurstQueryParam`
//   records true for the served matching prefetch and false for the unserved
//   matching prefetch. The non-matching prefetch is not recorded.
TEST_P(PrefetchServiceTest,
       UMA_Prefetch_PrefetchContainer_IsServed_BurstQueryParam_FeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{features::kPrefetchSchedulerBurstQueryParam,
        {{"key", "pf"}, {"value", "op"}}}},
      {});

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  // 1. Matching prefetch that is served.
  const auto url_served = GURL("https://example.com/served?pf=op");
  auto handle_served =
      MakePrefetchFromBrowserContext(url_served, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  auto head_served = CreateURLResponseHeadForPrefetch(
      net::HTTP_OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false, {{"X-Testing", "Hello World"}}, url_served);
  MakeResponseAndWait(url_served, net::OK, std::move(head_served), kHTMLBody);

  NavigateInitiatedByBrowser(url_served);

  PrefetchServingHandle serving_handle =
      GetPrefetchToServe(url_served, std::nullopt);
  ExpectServingReaderSuccess(serving_handle);

  handle_served.reset();
  task_environment()->RunUntilIdle();

  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchContainer.IsServed.BurstQueryParam", true, 1);

  // 2. Matching prefetch that is not served.
  const auto url_not_served = GURL("https://example.com/not_served?pf=op");
  auto handle_not_served =
      MakePrefetchFromBrowserContext(url_not_served, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  auto head_not_served = CreateURLResponseHeadForPrefetch(
      net::HTTP_OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false, {{"X-Testing", "Hello World"}},
      url_not_served);
  MakeResponseAndWait(url_not_served, net::OK, std::move(head_not_served),
                      kHTMLBody);

  handle_not_served.reset();
  task_environment()->RunUntilIdle();

  histogram_tester().ExpectBucketCount(
      "Prefetch.PrefetchContainer.IsServed.BurstQueryParam", true, 1);
  histogram_tester().ExpectBucketCount(
      "Prefetch.PrefetchContainer.IsServed.BurstQueryParam", false, 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.PrefetchContainer.IsServed.BurstQueryParam", 2);

  // 3. Non-matching prefetch.
  const auto url_non_matching = GURL("https://example.com/other?pf=other");
  auto handle_non_matching = MakePrefetchFromBrowserContext(
      url_non_matching, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  auto head_non_matching = CreateURLResponseHeadForPrefetch(
      net::HTTP_OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false, {{"X-Testing", "Hello World"}},
      url_non_matching);
  MakeResponseAndWait(url_non_matching, net::OK, std::move(head_non_matching),
                      kHTMLBody);

  handle_non_matching.reset();
  task_environment()->RunUntilIdle();

  // Non-matching URL should not add any sample.
  histogram_tester().ExpectTotalCount(
      "Prefetch.PrefetchContainer.IsServed.BurstQueryParam", 2);
}

// Tests `Prefetch.PrefetchContainer.IsServed.BurstQueryParam` when the feature
// is disabled.
//
// Scenario:
//
// - The feature `kPrefetchSchedulerBurstQueryParam` is disabled.
// - A prefetch with the matching query param (pf=op) is triggered.
// - When the prefetch container is destroyed, `IsServed.BurstQueryParam`
//   is not recorded because the feature is disabled.
TEST_P(
    PrefetchServiceTest,
    UMA_Prefetch_PrefetchContainer_IsServed_BurstQueryParam_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {}, {features::kPrefetchSchedulerBurstQueryParam});

  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const auto url = GURL("https://example.com/target?pf=op");
  auto handle = MakePrefetchFromBrowserContext(url, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  handle.reset();
  task_environment()->RunUntilIdle();

  histogram_tester().ExpectTotalCount(
      "Prefetch.PrefetchContainer.IsServed.BurstQueryParam", 0);
}

TEST_P(PrefetchServiceTest,
       UMA_Prefetch_PrefetchContainer_AddedTo_Embedder_Success) {
  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const auto url = GURL("https://example.com/prefetched");
  auto handle = MakePrefetchFromBrowserContext(url, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  task_environment()->FastForwardBy(
      base::Milliseconds(kAddedToURLRequestStartLatency + kHeaderLatency));

  auto head = CreateURLResponseHeadForPrefetch(
      net::HTTP_OK, kHTMLMimeType,
      /*use_prefetch_proxy=*/false, {{"X-Testing", "Hello World"}}, url);
  constexpr base::TimeDelta url_request_to_domain_lookup =
      base::Milliseconds(10);
  head->load_timing.connect_timing.domain_lookup_start =
      head->load_timing.request_start + url_request_to_domain_lookup;
  constexpr base::TimeDelta create_stream_delay = base::Milliseconds(11);
  head->load_timing_internal_info->create_stream_delay = create_stream_delay;
  constexpr base::TimeDelta connected_callback_delay = base::Milliseconds(12);
  head->load_timing_internal_info->connected_callback_delay =
      connected_callback_delay;
  constexpr base::TimeDelta initialize_stream_delay = base::Milliseconds(13);
  head->load_timing_internal_info->initialize_stream_delay =
      initialize_stream_delay;

  MakeResponseAndWait(url, net::OK, std::move(head), kHTMLBody);

  // Call `PrefetchContainer::dtor()` to record UMAs.
  handle.reset();

  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToInitialEligibility.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToPrefetchStarted.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToFirstURLRequestStarted.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      kAddedToURLRequestStartLatency, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchContainer."
                    "PrefetchStartedToFirstURLRequestStarted.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      kAddedToURLRequestStartLatency, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToURLRequestStarted.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      kAddedToURLRequestStartLatency, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToDomainLookupStarted2.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      kAddedToURLRequestStartLatency +
          url_request_to_domain_lookup.InMilliseconds(),
      1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchContainer.CreateStreamDelay.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      create_stream_delay.InMilliseconds(), 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.Prefetchcontainer.ConnectedCallbackDelay.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      connected_callback_delay.InMilliseconds(), 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.Prefetchcontainer.InitializeStreamDelay.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      initialize_stream_delay.InMilliseconds(), 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchContainer."
                    "AddedToHeaderDeterminedSuccessfully.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      kAddedToURLRequestStartLatency + kHeaderLatency, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchContainer."
                    "AddedToPrefetchCompletedSuccessfully.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      kAddedToURLRequestStartLatency + kHeaderLatency, 1);
}

TEST_P(PrefetchServiceTest,
       UMA_Prefetch_PrefetchContainer_AddedTo_Embedder_Redirect_Success) {
  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const auto url = GURL("https://example.com/prefetched");
  const auto redirect_url1 = GURL("https://example.com/redirected1");
  const auto redirect_url2 = GURL("https://example.com/redirected2");
  auto handle = MakePrefetchFromBrowserContext(url, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();
  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);

  task_environment()->FastForwardBy(
      base::Milliseconds(kAddedToURLRequestStartLatency + kHeaderLatency));

  // The first request hop start time will be at
  // `kAddedToURLRequestStartLatency`.
  MakeSingleRedirectAndWait(
      redirect_url1, net::HTTP_MOVED_PERMANENTLY,
      net::ReferrerPolicy::REDUCE_GRANULARITY_ON_TRANSITION_CROSS_ORIGIN,
      /*use_prefetch_proxy=*/false);

  constexpr base::TimeDelta kRedirectHop1Duration = base::Milliseconds(20);
  task_environment()->FastForwardBy(kRedirectHop1Duration);

  // The second request hop start time will be at
  // `kAddedToURLRequestStartLatency + kRedirectHop1Duration`.
  MakeSingleRedirectAndWait(
      redirect_url2, net::HTTP_MOVED_PERMANENTLY,
      net::ReferrerPolicy::REDUCE_GRANULARITY_ON_TRANSITION_CROSS_ORIGIN,
      /*use_prefetch_proxy=*/false);

  constexpr base::TimeDelta kRedirectHop2Duration = base::Milliseconds(30);
  task_environment()->FastForwardBy(kRedirectHop2Duration);

  constexpr base::TimeDelta kTotalRedirectDuration =
      kRedirectHop1Duration + kRedirectHop2Duration;

  // The third request hop start time will be at
  // `kAddedToURLRequestStartLatency + kTotalRedirectDuration`.
  auto head = CreateURLResponseHeadForPrefetch(net::HTTP_OK, kHTMLMimeType,
                                               /*use_prefetch_proxy=*/false,
                                               {{"X-Testing", "Hello World"}},
                                               redirect_url2);

  MakeResponseAndWait(
      test_url_loader_factory_.GetPendingRequest(0)->request.url, net::OK,
      std::move(head), kHTMLBody);

  // Call `PrefetchContainer::dtor()` to record UMAs.
  handle.reset();

  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToInitialEligibility.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToPrefetchStarted.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToFirstURLRequestStarted.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      kAddedToURLRequestStartLatency, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchContainer."
                    "PrefetchStartedToFirstURLRequestStarted.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      kAddedToURLRequestStartLatency, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToURLRequestStarted.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      kAddedToURLRequestStartLatency + kTotalRedirectDuration.InMilliseconds(),
      1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchContainer."
                    "AddedToHeaderDeterminedSuccessfully.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      kAddedToURLRequestStartLatency + kTotalRedirectDuration.InMilliseconds() +
          kHeaderLatency,
      1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchContainer."
                    "AddedToPrefetchCompletedSuccessfully.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      kAddedToURLRequestStartLatency + kTotalRedirectDuration.InMilliseconds() +
          kHeaderLatency,
      1);
}

TEST_P(PrefetchServiceTest,
       UMA_Prefetch_PrefetchContainer_AddedTo_Embedder_Fail) {
  NavigateAndCommit(GURL("https://example.com"));
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  const auto url = GURL("https://example.com/prefetched");
  auto handle = MakePrefetchFromBrowserContext(url, std::nullopt, {}, nullptr);
  task_environment()->RunUntilIdle();

  task_environment()->FastForwardBy(
      base::Milliseconds(kAddedToURLRequestStartLatency + kHeaderLatency));

  // Call `PrefetchContainer::dtor()` to record UMAs.
  handle.reset();

  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToInitialEligibility.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0, 1);
  histogram_tester().ExpectUniqueSample(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToPrefetchStarted.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0, 1);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToFirstURLRequestStarted.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0);
  histogram_tester().ExpectTotalCount(
      base::StrCat({"Prefetch.PrefetchContainer."
                    "PrefetchStartedToFirstURLRequestStarted.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0);
  histogram_tester().ExpectTotalCount(
      base::StrCat(
          {"Prefetch.PrefetchContainer.AddedToURLRequestStarted.Embedder_",
           test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0);
  histogram_tester().ExpectTotalCount(
      base::StrCat({"Prefetch.PrefetchContainer."
                    "AddedToHeaderDeterminedSuccesfully.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0);
  histogram_tester().ExpectTotalCount(
      base::StrCat({"Prefetch.PrefetchContainer."
                    "AddedToPrefetchCompletedSuccessfully.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0);
}

TEST_P(
    PrefetchServiceTest,
    UMA_Prefetch_PrefetchMatchingBlockedNavigation_And_BlockUntilHeadDuration_PrerenderOrNonPrerender) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());

  MakePrefetchOnMainFrame(GURL("https://example.com"));

  // Request the prefetch from the PrefetchService. The given callback shouldn't
  // be called until after the head is received.
  base::test::TestFuture<PrefetchServingHandle> future;
  GetPrefetchToServe(future, GURL("https://example.com"), MainDocumentToken());
  EXPECT_FALSE(future.IsReady());

  task_environment()->FastForwardBy(base::Milliseconds(kHeaderLatency));

  // Sends the head of the prefetch response. This should trigger the above
  // callback.
  SendHeadOfResponseAndWait(net::HTTP_OK, kHTMLMimeType,
                            /*use_prefetch_proxy=*/true,
                            {{"X-Testing", "Hello World"}},
                            std::size(kHTMLBody));
  PrefetchServingHandle serving_handle = future.Take();
  ASSERT_TRUE(serving_handle);

  // Send the body and completion status of the request,
  SendBodyContentOfResponseAndWait(kHTMLBody);
  CompleteResponseAndWait(net::OK, std::size(kHTMLBody));

  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "SpeculationRule_Immediate2",
      true, 1);
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "NonPrerender.SpeculationRule_Immediate2",
      true, 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "Prerender.SpeculationRule_Immediate2",
      0);
  histogram_tester().ExpectUniqueTimeSample(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served."
      "SpeculationRule_Immediate2",
      base::Milliseconds(kHeaderLatency), 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed."
      "SpeculationRule_Immediate2",
      0);
  histogram_tester().ExpectUniqueTimeSample(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "Served.SpeculationRule_Immediate2",
      base::Milliseconds(kHeaderLatency), 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "NotServed.SpeculationRule_Immediate2",
      0);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Prerender.Served."
      "SpeculationRule_Immediate2",
      0);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Prerender."
      "NotServed.SpeculationRule_Immediate2",
      0);
}

// Verifies that certain embedder and url pattern will be blocked upon
// redirection.
TEST_P(PrefetchServiceTest, BlockCertainEmbedderPrefetchOnRedirectToSearch) {
  MakePrefetchService(
      std::make_unique<testing::NiceMock<MockPrefetchServiceDelegate>>());
  const PrefetchType prefetch_type = PrefetchType(
      PreloadingTriggerType::kEmbedder, /*use_prefetch_proxy=*/false);
  auto handle = MakePrefetchFromEmbedder(
      GURL("https://example.com"), prefetch_type,
      /*referrer=*/blink::mojom::Referrer(), /*referring_origin=*/std::nullopt);
  task_environment()->RunUntilIdle();
  // The prefetch request is still allowed before the redirect.
  VerifyCommonRequestStateForWebContentsPrefetch(GURL("https://example.com"),
                                                 {.use_prefetch_proxy = false});

  MakeSingleRedirectAndWait(GURL("https://www.google.co.jp/search?q=blocked"));
  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchFailedInvalidRedirect, 1);
}

// A `PrefetchStreamingURLLoader` can be cancelled (here, by destroying its
// `PrefetchHandle`, which destroys its `PrefetchContainer`) while the reply of
// its ServiceWorker registration lookup is already queued. That reply must not
// start a network request on the loader, whose deletion is already scheduled.
TEST_P(PrefetchServiceTest,
       ServiceWorkerLookupReplyAfterCancelDoesNotStartRequest) {
  if (rearch_param().force_off_the_main_thread) {
    GTEST_SKIP() << "The prefetch is then started via `PrePrefetchService`, "
                    "which issues the network request before the ServiceWorker "
                    "registration lookup.";
  }

  ServiceWorkerContextCore* sw_context =
      static_cast<ServiceWorkerContextWrapper*>(
          browser_context()
              ->GetDefaultStoragePartition()
              ->GetServiceWorkerContext())
          ->context();
  sw_context->registry().WaitForRegistrationsInitializedForTest();

  // A registration for another scope of the same origin makes the lookup for
  // `url` asynchronous (it needs a storage lookup), which finds nothing.
  const GURL scope("https://example.com/other_scope/");
  scoped_refptr<ServiceWorkerRegistration> registration =
      CreateServiceWorkerRegistrationAndVersion(
          sw_context, scope, scope.Resolve("sw.js"),
          blink::StorageKey::CreateFirstParty(url::Origin::Create(scope)),
          /*resource_id=*/1);
  base::test::TestFuture<blink::ServiceWorkerStatusCode> stored;
  sw_context->registry().StoreRegistration(registration.get(),
                                           registration->waiting_version(),
                                           stored.GetCallback());
  ASSERT_EQ(stored.Get(), blink::ServiceWorkerStatusCode::kOk);

  const GURL url("https://example.com/target");
  std::unique_ptr<PrefetchHandle> handle = MakePrefetchFromBrowserContext(
      url, /*no_vary_search_data=*/std::nullopt, /*additional_headers=*/{},
      /*request_status_listener=*/nullptr);

  // Destroy `handle` in the first task that sees the prefetch started. Because
  // this polling task is already queued on the UI thread when the prefetch
  // starts, it runs before the ServiceWorker lookup reply. Inside it, flushing
  // the ThreadPool waits for the lookup to complete and queue its reply on the
  // UI thread before `handle.reset()` cancels `PrefetchStreamingURLLoader` and
  // schedules its deletion via `DeleteSoon()`, so the reply is guaranteed to
  // run after cancellation and before `DeleteSoon()`.
  base::RunLoop run_loop;
  base::RepeatingClosure destroy_handle_when_started;
  destroy_handle_when_started = base::BindLambdaForTesting([&] {
    const PrefetchContainer* prefetch_container =
        prefetch_service().GetPrefetchContainerForTesting(
            PrefetchKey(/*referring_document_token=*/std::nullopt, url));
    if (prefetch_container && prefetch_container->GetLoadState() ==
                                  PrefetchContainer::LoadState::kStarted) {
      base::ThreadPoolInstance::Get()->FlushForTesting();
      handle.reset();
      run_loop.Quit();
      return;
    }
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, destroy_handle_when_started);
  });
  destroy_handle_when_started.Run();
  run_loop.Run();
  task_environment()->RunUntilIdle();

  EXPECT_EQ(test_url_loader_factory_.total_requests(), 0u);
}

// Verifies that `BrowserContextImpl::ShutdownStoragePartitions()` destroys a
// `PrefetchService` with an active `PrefetchContainer` without recreating
// `storage_partition_map_`, independent of
// `features::kPrefetchOffTheMainThread`.
TEST_P(PrefetchServiceTest, ShutdownStoragePartitionsDestroysActivePrefetch) {
  auto local_browser_context = std::make_unique<TestBrowserContext>();
  BrowserContextImpl* local_browser_context_impl =
      BrowserContextImpl::From(local_browser_context.get());
  const base::WeakPtr<PrefetchService> weak_prefetch_service =
      local_browser_context_impl->GetPrefetchService()->GetWeakPtr();
  ASSERT_TRUE(weak_prefetch_service);

  const GURL prefetch_url("https://example.com/prefetch");
  std::unique_ptr<PrefetchHandle> prefetch_handle =
      local_browser_context->StartBrowserPrefetchRequest(
          prefetch_url, test::kPreloadingEmbedderHistogramSuffixForTesting,
          /*javascript_enabled=*/true,
          /*no_vary_search_hint=*/std::nullopt,
          /*priority=*/PrefetchPriority::kHighest,
          PreloadPipelineInfo::Create(
              /*planned_max_preloading_type=*/PreloadingType::kPrefetch),
          /*additional_headers=*/{},
          /*request_status_listener=*/nullptr, base::TimeDelta(),
          /*should_append_variations_header=*/false,
          /*should_disable_block_until_head_timeout=*/false,
          /*should_bypass_http_cache=*/false);
  ASSERT_NE(prefetch_handle, nullptr);
  task_environment()->RunUntilIdle();

  const PrefetchKey prefetch_key(/*referring_document_token=*/std::nullopt,
                                 prefetch_url);
  ASSERT_NE(weak_prefetch_service->GetPrefetchContainerForTesting(prefetch_key),
            nullptr);

  bool checked_after_shutdown = false;
  GetUIThreadTaskRunner()->PostTask(
      FROM_HERE,
      base::BindLambdaForTesting(
          [&, weak_browser_context = local_browser_context->GetWeakPtr()]() {
            ASSERT_TRUE(weak_browser_context);
            EXPECT_TRUE(weak_browser_context->ShutdownStarted());
            EXPECT_FALSE(weak_prefetch_service);
            EXPECT_EQ(BrowserContextImpl::From(weak_browser_context.get())
                          ->storage_partition_map(),
                      nullptr);
            checked_after_shutdown = true;
          }));

  // `~TestBrowserContext()` calls `NotifyWillBeDestroyed()`,
  // `ShutdownStoragePartitions()`, and `RunAllTasksUntilIdle()` (which runs
  // the verification task above), and `~BrowserContextImpl()` verifies
  // `!prefetch_service_` and `!storage_partition_map_`.
  local_browser_context.reset();
  EXPECT_TRUE(checked_after_shutdown);

  // Destroying the handle after `PrefetchService` teardown is a safe no-op.
  prefetch_handle.reset();
}

}  // namespace
}  // namespace content
