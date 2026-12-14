// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/prefetch/prefetch_test_util_internal.h"

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/strings/string_view_util.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/thread_pool.h"
#include "base/test/test_waitable_event.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "content/browser/preloading/prefetch/prefetch_container.h"
#include "content/browser/preloading/prefetch/prefetch_features.h"
#include "content/browser/preloading/prefetch/prefetch_key.h"
#include "content/browser/preloading/prefetch/prefetch_response_reader.h"
#include "content/browser/preloading/prefetch/prefetch_streaming_url_loader.h"
#include "content/browser/preloading/preloading.h"
#include "content/browser/preloading/preloading_data_impl.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/frame_accept_header.h"
#include "content/public/browser/pre_prefetch_handle.h"
#include "content/public/browser/pre_prefetch_service.h"
#include "content/public/browser/prefetch_priority.h"
#include "content/public/common/content_client.h"
#include "content/public/test/mock_navigation_handle.h"
#include "net/cookies/site_for_cookies.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/navigation/preloading_headers.h"
#include "url/gurl.h"

namespace content {

using ::testing::_;

namespace {

// Make some broadly reasonable redirect info.
net::RedirectInfo SyntheticRedirect(const GURL& new_url) {
  net::RedirectInfo redirect_info;
  redirect_info.status_code = 302;
  redirect_info.new_method = "GET";
  redirect_info.new_url = new_url;
  redirect_info.new_site_for_cookies = net::SiteForCookies::FromUrl(new_url);
  redirect_info.new_referrer = std::string();
  return redirect_info;
}

class TestPrefetchContainerObserver final : public PrefetchContainerObserver {
 public:
  explicit TestPrefetchContainerObserver(PrefetchContainer& prefetch_container)
      : prefetch_container_(prefetch_container.GetWeakPtr()) {
    prefetch_container_->AddObserver(this);
  }
  ~TestPrefetchContainerObserver() override {
    if (prefetch_container_) {
      prefetch_container_->RemoveObserver(this);
    }
  }

  void WaitForComplete() { on_complete_loop_.Run(); }

 private:
  void OnWillBeDestroyed(const PrefetchContainer& prefetch_container) override {
  }
  void OnGotInitialEligibility(
      const PrefetchContainer& prefetch_container) override {}
  void OnDeterminedHead(const PrefetchContainer& prefetch_container) override {}
  void OnPrefetchCompletedOrFailed(
      const PrefetchContainer& prefetch_container) override {
    on_complete_loop_.Quit();
  }

  base::WeakPtr<PrefetchContainer> prefetch_container_;
  base::RunLoop on_complete_loop_;
};

}  // namespace

std::tuple<scoped_refptr<PrefetchResponseReader>,
           base::WeakPtr<PrefetchStreamingURLLoader>>
CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    const network::ResourceRequest& prefetch_request,
    NotReachedTagForTestsOr<base::RunLoop*> on_response_received,
    NotReachedTagForTestsOr<base::RunLoop*> on_complete,
    NotReachedTagForTestsOr<OnPrefetchReceiveRedirectTestFuture*>
        on_receive_redirect,
    NotReachedTagForTestsOr<base::RunLoop*> on_head_received,
    std::optional<PrefetchErrorOnResponseReceived> error_on_response_received,
    base::TimeDelta timeout_duration,
    bool is_reusable) {
  auto on_complete_callback = base::BindOnce(
      [](NotReachedTagForTestsOr<base::RunLoop*> on_complete, bool is_success,
         const network::URLLoaderCompletionStatus& completion_status) {
        if (std::holds_alternative<NotReachedTagForTests>(on_complete)) {
          NOTREACHED();
        }
        if (auto run_loop = std::get<0>(on_complete)) {
          run_loop->Quit();
        }
      },
      on_complete);

  auto on_head_received_callback = base::BindOnce(
      [](NotReachedTagForTestsOr<base::RunLoop*> on_head_received,
         bool is_successful_determined_head) {
        if (std::holds_alternative<NotReachedTagForTests>(on_head_received)) {
          NOTREACHED();
        }
        if (auto run_loop = std::get<0>(on_head_received)) {
          run_loop->Quit();
        }
      },
      on_head_received);

  auto response_reader = base::MakeRefCounted<PrefetchResponseReader>(
      std::move(on_head_received_callback), std::move(on_complete_callback),
      perfetto::Flow::ProcessScoped(0), is_reusable);
  return std::make_tuple(
      response_reader,
      CreateStreamingURLLoaderForTests(
          /*prefetch_container=*/nullptr, response_reader->GetWeakPtr(),
          std::move(url_loader_factory), prefetch_request, on_response_received,
          on_receive_redirect, error_on_response_received, timeout_duration));
}

base::WeakPtr<PrefetchStreamingURLLoader> CreateStreamingURLLoaderForTests(
    base::WeakPtr<PrefetchContainer> prefetch_container,
    base::WeakPtr<PrefetchResponseReader> response_reader,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    const network::ResourceRequest& prefetch_request,
    NotReachedTagForTestsOr<base::RunLoop*> on_response_received,
    NotReachedTagForTestsOr<OnPrefetchReceiveRedirectTestFuture*>
        on_receive_redirect,
    std::optional<PrefetchErrorOnResponseReceived> error_on_response_received,
    base::TimeDelta timeout_duration) {
  CHECK(response_reader);
  auto on_receive_response_callback = base::BindOnce(
      [](NotReachedTagForTestsOr<base::RunLoop*> on_response_received,
         std::optional<PrefetchErrorOnResponseReceived>
             error_on_response_received,
         base::WeakPtr<PrefetchContainer> prefetch_container,
         network::mojom::URLResponseHead* head)
          -> std::optional<PrefetchErrorOnResponseReceived> {
        if (std::holds_alternative<NotReachedTagForTests>(
                on_response_received)) {
          NOTREACHED();
        }
        if (auto run_loop = std::get<0>(on_response_received)) {
          run_loop->Quit();
        }
        if (error_on_response_received) {
          return error_on_response_received;
        }
        // Perform the checks in `PrefetchService::OnPrefetchResponseStarted()`,
        // to align the tests with non-test code as much as possible. Notable
        // difference is that when `prefetch_container` is nullptr, it's a test
        // without creating `PrefetchContainer` (rather than `PrefetchContainer`
        // is gone), and thus perform the rest of checks instead of
        // early-returning.
        if (prefetch_container && prefetch_container->IsDecoy()) {
          return PrefetchErrorOnResponseReceived::kPrefetchWasDecoy;
        }
        if (!head->headers) {
          return PrefetchErrorOnResponseReceived::kFailedInvalidHeaders;
        }
        int response_code = head->headers->response_code();
        if (response_code < 200 || response_code >= 300) {
          return PrefetchErrorOnResponseReceived::kFailedNon2XX;
        }
        if (PrefetchServiceHTMLOnly() && head->mime_type != "text/html") {
          return PrefetchErrorOnResponseReceived::kFailedMIMENotSupported;
        }
        return std::nullopt;
      },
      on_response_received, error_on_response_received, prefetch_container);

  auto on_receive_redirect_callback = base::BindRepeating(
      [](NotReachedTagForTestsOr<OnPrefetchReceiveRedirectTestFuture*>
             on_receive_redirect,
         const net::RedirectInfo& redirect_info,
         network::mojom::URLResponseHeadPtr redirect_head) {
        if (std::holds_alternative<NotReachedTagForTests>(
                on_receive_redirect)) {
          NOTREACHED();
        }
        if (auto future = std::get<0>(on_receive_redirect)) {
          future->SetValue(redirect_info, std::move(redirect_head));
        }
      },
      on_receive_redirect);

  auto streaming_loader = PrefetchStreamingURLLoader::CreateAndStart(
      std::move(url_loader_factory), prefetch_request,
      TRAFFIC_ANNOTATION_FOR_TESTS, timeout_duration,
      std::move(on_receive_response_callback),
      std::move(on_receive_redirect_callback), std::move(response_reader),
      // Because `browser_context_for_service_worker` is null, we don't test
      // ServiceWorker-controlled prefetches (covered by WPTs instead). Still
      // `OnServiceWorkerStateDetermined()` callback should be passed, to go
      // through `PrefetchServiceWorkerState` transitions for
      // `prefetch_container` if non-null.
      prefetch_container ? prefetch_container->service_worker_state()
                         : PrefetchServiceWorkerState::kDisallowed,
      /*browser_context_for_service_worker=*/nullptr,
      base::BindOnce(&PrefetchContainer::OnServiceWorkerStateDetermined,
                     prefetch_container),
      perfetto::Flow::ProcessScoped(0),
      prefetch_container ? prefetch_container->IsConstructedFromPrePrefetch()
                         : false);

  if (prefetch_container) {
    prefetch_container->SetStreamingURLLoader(streaming_loader);
  }

  return streaming_loader;
}

network::mojom::URLResponseHeadPtr SuccessfulPrefetchResponseHeadForTesting() {
  network::mojom::URLResponseHeadPtr head =
      network::mojom::URLResponseHead::New();
  head->headers =
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .Build();
  head->mime_type = "text/html";
  return head;
}

void MakeServableStreamingURLLoaderForTest(
    PrefetchContainer* prefetch_container,
    network::mojom::URLResponseHeadPtr head,
    const std::string body,
    network::URLLoaderCompletionStatus status) {
  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();

  const GURL kTestUrl = GURL("https://test.com");

  network::TestURLLoaderFactory test_url_loader_factory;
  std::unique_ptr<network::ResourceRequest> request =
      std::make_unique<network::ResourceRequest>();
  request->url = kTestUrl;
  request->method = "GET";

  base::RunLoop on_response_received_loop;
  TestPrefetchContainerObserver observer(*prefetch_container);

  base::WeakPtr<PrefetchResponseReader> weak_response_reader =
      prefetch_container->GetResponseReaderForCurrentPrefetch();
  auto weak_streaming_loader = CreateStreamingURLLoaderForTests(
      prefetch_container->GetWeakPtr(), weak_response_reader,
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory),
      *request, &on_response_received_loop,
      /*on_receive_redirect=*/NotReachedTagForTests());

  test_url_loader_factory.AddResponse(
      kTestUrl, std::move(head), body, status,
      network::TestURLLoaderFactory::Redirects(),
      network::TestURLLoaderFactory::kResponseDefault);
  on_response_received_loop.Run();
  observer.WaitForComplete();

  CHECK(weak_streaming_loader);
  CHECK(weak_response_reader);
  CHECK(weak_response_reader->Servable(base::TimeDelta::Max()));
  CHECK_EQ(prefetch_container->GetLoadState(),
           PrefetchContainer::LoadState::kCompleted);
}

network::TestURLLoaderFactory::PendingRequest
MakeManuallyServableStreamingURLLoaderForTest(
    PrefetchContainer* prefetch_container) {
  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();

  const GURL kTestUrl = GURL("https://test.com");

  network::TestURLLoaderFactory test_url_loader_factory;
  std::unique_ptr<network::ResourceRequest> request =
      std::make_unique<network::ResourceRequest>();
  request->url = kTestUrl;
  request->method = "GET";

  auto weak_streaming_loader = CreateStreamingURLLoaderForTests(
      prefetch_container->GetWeakPtr(),
      prefetch_container->GetResponseReaderForCurrentPrefetch(),
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory),
      *request, /*on_response_received=*/nullptr,
      /*on_receive_redirect=*/NotReachedTagForTests());

  CHECK_EQ(test_url_loader_factory.pending_requests()->size(), 1u);
  return std::move(test_url_loader_factory.pending_requests()->at(0));
}

void MakeServableStreamingURLLoaderWithRedirectForTest(
    PrefetchContainer* prefetch_container,
    const GURL& original_url,
    const GURL& redirect_url) {
  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();

  network::TestURLLoaderFactory test_url_loader_factory;
  std::unique_ptr<network::ResourceRequest> request =
      std::make_unique<network::ResourceRequest>();
  request->url = original_url;
  request->method = "GET";

  OnPrefetchReceiveRedirectTestFuture on_receive_redirect;
  base::RunLoop on_response_received_loop;
  TestPrefetchContainerObserver observer(*prefetch_container);

  auto weak_first_response_reader =
      prefetch_container->GetResponseReaderForCurrentPrefetch();

  auto weak_streaming_loader = CreateStreamingURLLoaderForTests(
      prefetch_container->GetWeakPtr(), weak_first_response_reader,
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory),
      *request, &on_response_received_loop, &on_receive_redirect);

  network::URLLoaderCompletionStatus status(net::OK);

  net::RedirectInfo original_redirect_info = SyntheticRedirect(redirect_url);

  network::TestURLLoaderFactory::Redirects redirects;
  redirects.emplace_back(original_redirect_info,
                         network::mojom::URLResponseHead::New());

  test_url_loader_factory.AddResponse(
      original_url, SuccessfulPrefetchResponseHeadForTesting(), "test body",
      status, std::move(redirects),
      network::TestURLLoaderFactory::kResponseDefault);
  auto [redirect_info, redirect_head] = on_receive_redirect.Take();

  prefetch_container->SimulatePrefetchRedirectedForTest(redirect_info.new_url);

  CHECK(weak_streaming_loader);
  weak_streaming_loader->HandleRedirect(PrefetchRedirectStatus::kFollow,
                                        redirect_info, std::move(redirect_head),
                                        /*headers_update_params=*/{});

  // GetResponseReaderForCurrentPrefetch() now points to a new ResponseReader
  // after `SimulatePrefetchRedirectedForTest()` above.
  CHECK(weak_streaming_loader);
  auto weak_second_response_reader =
      prefetch_container->GetResponseReaderForCurrentPrefetch();
  weak_streaming_loader->SetResponseReader(weak_second_response_reader);

  on_response_received_loop.Run();
  observer.WaitForComplete();

  CHECK(weak_streaming_loader);
  CHECK(weak_first_response_reader);
  CHECK(weak_second_response_reader);
  CHECK(weak_second_response_reader->Servable(base::TimeDelta::Max()));
  CHECK_EQ(prefetch_container->GetLoadState(),
           PrefetchContainer::LoadState::kCompleted);
}

void MakeServableStreamingURLLoadersWithNetworkTransitionRedirectForTest(
    PrefetchContainer* prefetch_container,
    const GURL& original_url,
    const GURL& redirect_url) {
  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();

  network::TestURLLoaderFactory test_url_loader_factory;
  std::unique_ptr<network::ResourceRequest> original_request =
      std::make_unique<network::ResourceRequest>();
  original_request->url = original_url;
  original_request->method = "GET";

  OnPrefetchReceiveRedirectTestFuture on_receive_redirect;

  // Simulate a PrefetchStreamingURLLoader that receives a redirect that
  // requires a change in a network context. When this happens, it will stop its
  // request, but can be used to serve the redirect. A new
  // PrefetchStreamingURLLoader will be started with a request to the redirect
  // URL.
  auto weak_first_streaming_loader = CreateStreamingURLLoaderForTests(
      prefetch_container->GetWeakPtr(),
      prefetch_container->GetResponseReaderForCurrentPrefetch(),
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory),
      *original_request, /*on_response_received=*/NotReachedTagForTests(),
      &on_receive_redirect);

  net::RedirectInfo original_redirect_info = SyntheticRedirect(redirect_url);

  network::TestURLLoaderFactory::Redirects redirects;
  redirects.emplace_back(original_redirect_info,
                         network::mojom::URLResponseHead::New());

  test_url_loader_factory.AddResponse(
      original_url, nullptr, "", network::URLLoaderCompletionStatus(),
      std::move(redirects),
      network::TestURLLoaderFactory::kResponseOnlyRedirectsNoDestination);
  auto [redirect_info, redirect_head] = on_receive_redirect.Take();

  prefetch_container->SimulatePrefetchRedirectedForTest(redirect_info.new_url);

  CHECK(weak_first_streaming_loader);
  weak_first_streaming_loader->HandleRedirect(
      PrefetchRedirectStatus::kSwitchNetworkContext, redirect_info,
      std::move(redirect_head), /*headers_update_params=*/{});

  base::RunLoop on_response_received_loop;
  TestPrefetchContainerObserver observer(*prefetch_container);

  // Starts the followup PrefetchStreamingURLLoader.
  // GetResponseReaderForCurrentPrefetch() now points to a new ResponseReader
  // after `SimulatePrefetchRedirectedForTest()` above.
  // Also `prefetch_container->GetResourceRequest()` is updated based on the
  // redirect.
  CHECK_EQ(prefetch_container->GetResourceRequest()->url, redirect_url);
  base::WeakPtr<PrefetchResponseReader> weak_second_response_reader =
      prefetch_container->GetResponseReaderForCurrentPrefetch();
  auto weak_second_streaming_loader = CreateStreamingURLLoaderForTests(
      prefetch_container->GetWeakPtr(), weak_second_response_reader,
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory),
      *prefetch_container->GetResourceRequest(), &on_response_received_loop,
      /*on_receive_redirect=*/NotReachedTagForTests());

  network::URLLoaderCompletionStatus status(net::OK);
  test_url_loader_factory.AddResponse(
      redirect_url, SuccessfulPrefetchResponseHeadForTesting(), "test body",
      status, network::TestURLLoaderFactory::Redirects(),
      network::TestURLLoaderFactory::kResponseDefault);

  on_response_received_loop.Run();
  observer.WaitForComplete();

  // `weak_first_streaming_loader` should be deleted after
  // `HandleRedirect(kSwitchNetworkContext)`. When
  // `kPrefetchResponseOnNavigationResponseQueue` is enabled, its `DeleteSoon`
  // task on the default UI queue may be preempted by
  // `weak_second_streaming_loader`'s navigation-response queue tasks, so allow
  // it to still be scheduled for deletion.
  CHECK(!weak_first_streaming_loader ||
        (base::FeatureList::IsEnabled(
             features::kPrefetchResponseOnNavigationResponseQueue) &&
         weak_first_streaming_loader->IsDeletionScheduledForCHECK()));

  CHECK(weak_second_streaming_loader);
  CHECK(weak_second_response_reader);
  CHECK(weak_second_response_reader->Servable(base::TimeDelta::Max()));
  CHECK_EQ(prefetch_container->GetLoadState(),
           PrefetchContainer::LoadState::kCompleted);
}

PrefetchTestURLLoaderClient::PrefetchTestURLLoaderClient() = default;
PrefetchTestURLLoaderClient::~PrefetchTestURLLoaderClient() = default;

mojo::PendingReceiver<network::mojom::URLLoader>
PrefetchTestURLLoaderClient::BindURLloaderAndGetReceiver() {
  return remote_.BindNewPipeAndPassReceiver();
}

mojo::PendingRemote<network::mojom::URLLoaderClient>
PrefetchTestURLLoaderClient::BindURLLoaderClientAndGetRemote() {
  return receiver_.BindNewPipeAndPassRemote();
}

void PrefetchTestURLLoaderClient::DisconnectMojoPipes() {
  remote_.reset();
  receiver_.reset();
}

void PrefetchTestURLLoaderClient::OnReceiveEarlyHints(
    network::mojom::EarlyHintsPtr early_hints) {
  NOTREACHED();
}

void PrefetchTestURLLoaderClient::OnReceiveResponse(
    network::mojom::URLResponseHeadPtr head,
    mojo::ScopedDataPipeConsumerHandle body,
    std::optional<mojo_base::BigBuffer> cached_metadata) {
  CHECK(!cached_metadata);
  CHECK(!head_);
  CHECK(!body_);
  head_ = std::move(head);
  body_ = std::move(body);

  if (auto_draining_) {
    StartDraining();
  }
}

void PrefetchTestURLLoaderClient::StartDraining() {
  // Drains |body_| into |body_content_|
  CHECK(body_);
  CHECK(!pipe_drainer_);
  pipe_drainer_ =
      std::make_unique<mojo::DataPipeDrainer>(this, std::move(body_));
}

void PrefetchTestURLLoaderClient::OnReceiveRedirect(
    const net::RedirectInfo& redirect_info,
    network::mojom::URLResponseHeadPtr head) {
  received_redirects_.emplace_back(redirect_info, std::move(head));
}

void PrefetchTestURLLoaderClient::OnUploadProgress(
    int64_t current_position,
    int64_t total_size,
    OnUploadProgressCallback callback) {
  NOTREACHED();
}

void PrefetchTestURLLoaderClient::OnTransferSizeUpdated(
    int32_t transfer_size_diff) {
  total_transfer_size_diff_ += transfer_size_diff;
}

void PrefetchTestURLLoaderClient::OnComplete(
    const network::URLLoaderCompletionStatus& status) {
  completion_status_ = status;
}

void PrefetchTestURLLoaderClient::OnDataAvailable(
    base::span<const uint8_t> data) {
  body_content_.append(base::as_string_view(data));
  total_bytes_read_ += data.size();
}

void PrefetchTestURLLoaderClient::OnDataComplete() {
  body_finished_ = true;
}

ScopedMockContentBrowserClient::ScopedMockContentBrowserClient() {
  old_browser_client_ = SetBrowserClientForTesting(this);

  // Ignore `WillCreateURLLoaderFactory(kDocumentSubResource)` calls (triggered
  // by e.g. `RenderFrameHostImpl::CommitNavigation()`) to suppress gmock
  // warning/failures. This is safe to ignore, because prefetch-related tests
  // are only for navigational prefetch and don't care about unrelated
  // subresource URLLoaderFactories.
  EXPECT_CALL(
      *this,
      WillCreateURLLoaderFactory(
          _, _, _,
          ContentBrowserClient::URLLoaderFactoryType::kDocumentSubResource, _,
          _, _, _, _, _, _, _, _, _, _))
      .Times(::testing::AnyNumber());
}

ScopedMockContentBrowserClient::~ScopedMockContentBrowserClient() {
  EXPECT_EQ(this, SetBrowserClientForTesting(old_browser_client_));
}

TestPrefetchService::TestPrefetchService(BrowserContext* browser_context)
    : PrefetchService(browser_context) {}

TestPrefetchService::~TestPrefetchService() = default;

void TestPrefetchService::PrefetchUrl(
    base::WeakPtr<PrefetchContainer> prefetch_container) {
  prefetches_.push_back(prefetch_container);
}

void TestPrefetchService::OnPrefetchCompletedOrFailed(
    const PrefetchContainer& prefetch_container) {
  // Skip `active_prefetch_` check and related prefetch queue processing in
  // `PrefetchService`, because it's not set/used in `TestPrefetchService`.
}

void TestPrefetchService::EvictPrefetch(size_t index) {
  ASSERT_LT(index, prefetches_.size());
  ASSERT_TRUE(prefetches_[index]);
  base::WeakPtr<PrefetchContainer> prefetch_container = prefetches_[index];
  prefetches_.erase(prefetches_.begin() + index);
  MayReleasePrefetch(prefetch_container,
                     /*prefetch_status_on_destruction=*/std::nullopt);
}

PrefetchingMetricsTestBase::PrefetchingMetricsTestBase()
    : RenderViewHostTestHarness(
          base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

PrefetchingMetricsTestBase::~PrefetchingMetricsTestBase() = default;

void PrefetchingMetricsTestBase::SetUp() {
  RenderViewHostTestHarness::SetUp();
  test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  attempt_entry_builder_ =
      std::make_unique<test::PreloadingAttemptUkmEntryBuilder>(
          content_preloading_predictor::kSpeculationRules);
  histogram_tester_ = std::make_unique<base::HistogramTester>();
}
void PrefetchingMetricsTestBase::TearDown() {
  histogram_tester_.reset();
  test_ukm_recorder_.reset();
  attempt_entry_builder_.reset();
  RenderViewHostTestHarness::TearDown();
}

RenderFrameHostImpl* PrefetchingMetricsTestBase::main_rfhi() {
  return static_cast<RenderFrameHostImpl*>(main_rfh());
}

blink::DocumentToken PrefetchingMetricsTestBase::MainDocumentToken() {
  return main_rfhi()->GetDocumentToken();
}

void PrefetchingMetricsTestBase::ExpectPrefetchResponseReceivedNotRecorded() {
  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.Prefetch.Mainframe.RespCode", 0);
  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.Prefetch.Mainframe.TotalTime", 0);
  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.Prefetch.Mainframe.ConnectTime", 0);
}

void PrefetchingMetricsTestBase::ExpectPrefetchResponseReceivedRecorded(
    net::HttpStatusCode response_code) {
  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Prefetch.Mainframe.RespCode", response_code, 1);
  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Prefetch.Mainframe.TotalTime", kTotalTimeDuration, 1);
  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Prefetch.Mainframe.ConnectTime", kConnectTimeDuration, 1);
}

void PrefetchingMetricsTestBase::ExpectPrefetchCompleteNotRecorded() {
  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.Prefetch.Mainframe.NetError", 0);
  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.Prefetch.Mainframe.BodyLength", 0);
}

void PrefetchingMetricsTestBase::ExpectPrefetchCompleteRecorded(
    std::optional<int> body_length,
    int net_error) {
  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Prefetch.Mainframe.NetError", -net_error, 1);
  if (body_length.has_value()) {
    histogram_tester().ExpectUniqueSample(
        "PrefetchProxy.Prefetch.Mainframe.BodyLength", *body_length, 1);
  } else {
    histogram_tester().ExpectTotalCount(
        "PrefetchProxy.Prefetch.Mainframe.BodyLength", 0);
  }
}

void PrefetchingMetricsTestBase::ExpectPrefetchNoNetErrorOrResponseReceived(
    bool is_eligible,
    bool browser_initiated_prefetch) {
  ExpectPrefetchResponseReceivedNotRecorded();
  ExpectPrefetchCompleteNotRecorded();

}

void PrefetchingMetricsTestBase::ExpectPrefetchNotEligible(
    PreloadingEligibility expected_eligibility,
    bool is_accurate,
    bool browser_initiated_prefetch) {
  ExpectPrefetchNoNetErrorOrResponseReceived(/*is_eligible=*/false,
                                             browser_initiated_prefetch);

  if (!browser_initiated_prefetch) {
    ExpectCorrectUkmLogs({.eligibility = expected_eligibility,
                          .holdback = PreloadingHoldbackStatus::kUnspecified,
                          .outcome = PreloadingTriggeringOutcome::kUnspecified,
                          .is_accurate = is_accurate});
  }
}

void PrefetchingMetricsTestBase::ExpectPrefetchFailedBeforeResponseReceived(
    PrefetchStatus expected_prefetch_status,
    bool is_accurate) {
  ExpectPrefetchNoNetErrorOrResponseReceived(/*is_eligible=*/true);
  histogram_tester().ExpectUniqueSample("Preloading.Prefetch.PrefetchStatus",
                                        expected_prefetch_status, 1);
  ExpectCorrectUkmLogs(
      {.outcome = PreloadingTriggeringOutcome::kFailure,
       .failure = ToPreloadingFailureReason(expected_prefetch_status),
       .is_accurate = is_accurate});
}

void PrefetchingMetricsTestBase::ExpectPrefetchFailedNetError(
    int expected_net_error_code,
    blink::mojom::SpeculationEagerness eagerness,
    bool is_accurate_triggering,
    bool browser_initiated_prefetch) {
  ExpectPrefetchResponseReceivedNotRecorded();
  ExpectPrefetchCompleteRecorded(/*body_length=*/std::nullopt,
                                 expected_net_error_code);

  histogram_tester().ExpectUniqueSample("Preloading.Prefetch.PrefetchStatus",
                                        PrefetchStatus::kPrefetchFailedNetError,
                                        1);

  if (!browser_initiated_prefetch) {
    ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kFailure,
                          .failure = ToPreloadingFailureReason(
                              PrefetchStatus::kPrefetchFailedNetError),
                          .is_accurate = is_accurate_triggering,
                          .eagerness = eagerness});
  }
}

void PrefetchingMetricsTestBase::ExpectPrefetchFailedAfterResponseReceived(
    net::HttpStatusCode expected_response_code,
    int expected_body_length,
    PrefetchStatus expected_prefetch_status) {
  ExpectPrefetchResponseReceivedRecorded(expected_response_code);
  ExpectPrefetchCompleteRecorded(expected_body_length);


  histogram_tester().ExpectUniqueSample("Preloading.Prefetch.PrefetchStatus",
                                        expected_prefetch_status, 1);
  ExpectCorrectUkmLogs(
      {.outcome = PreloadingTriggeringOutcome::kFailure,
       .failure = ToPreloadingFailureReason(expected_prefetch_status)});
}

void PrefetchingMetricsTestBase::ExpectPrefetchSuccess(
    int expected_body_length,
    blink::mojom::SpeculationEagerness eagerness,
    bool is_accurate) {
  ExpectPrefetchResponseReceivedRecorded();
  ExpectPrefetchCompleteRecorded(expected_body_length);


  ExpectCorrectUkmLogs({.is_accurate = is_accurate, .eagerness = eagerness});
}

ukm::SourceId PrefetchingMetricsTestBase::ForceLogsUploadAndGetUkmId(
    GURL navigate_url) {
  MockNavigationHandle mock_handle;
  mock_handle.set_is_in_primary_main_frame(true);
  mock_handle.set_is_same_document(false);
  mock_handle.set_has_committed(true);
  mock_handle.set_url(std::move(navigate_url));
  auto* preloading_data =
      PreloadingData::GetOrCreateForWebContents(web_contents());
  // Sets the accurate bit, and records `TimeToNextNavigation`.
  static_cast<PreloadingDataImpl*>(preloading_data)
      ->DidStartNavigation(&mock_handle);
  // Records the UKMs.
  static_cast<PreloadingDataImpl*>(preloading_data)
      ->DidFinishNavigation(&mock_handle);
  return mock_handle.GetNextPageUkmSourceId();
}

void PrefetchingMetricsTestBase::ExpectCorrectUkmLogs(
    ExpectCorrectUkmLogsArgs args,
    GURL navigate_url) {
  const auto source_id = ForceLogsUploadAndGetUkmId(std::move(navigate_url));
  auto actual_attempts = test_ukm_recorder()->GetEntries(
      ukm::builders::Preloading_Attempt::kEntryName,
      test::GetPreloadingAttemptUkmMetrics());
  EXPECT_EQ(actual_attempts.size(), 1u);

  std::optional<base::TimeDelta> ready_time = std::nullopt;
  if (args.outcome == PreloadingTriggeringOutcome::kReady ||
      args.outcome == PreloadingTriggeringOutcome::kSuccess ||
      args.expect_ready_time) {
    ready_time = base::ScopedMockElapsedTimersForTest::kMockElapsedTime;
  }

  const auto expected_attempts = {attempt_entry_builder()->BuildEntry(
      source_id, PreloadingType::kPrefetch, args.eligibility, args.holdback,
      args.outcome, args.failure, args.is_accurate, ready_time,
      args.eagerness)};

  EXPECT_THAT(actual_attempts,
              testing::UnorderedElementsAreArray(expected_attempts))
      << test::ActualVsExpectedUkmEntriesToString(actual_attempts,
                                                  expected_attempts);
  // We do not test the `PreloadingPrediction` as it is added in
  // `PreloadingDecider`.
}

network::mojom::CookieManager* PrefetchingMetricsTestBase::cookie_manager() {
  return browser_context()
      ->GetDefaultStoragePartition()
      ->GetCookieManagerForBrowserProcess();
}

bool PrefetchingMetricsTestBase::SetCookie(const GURL& url,
                                           const std::string& value) {
  std::unique_ptr<net::CanonicalCookie> cookie(
      net::CanonicalCookie::CreateForTesting(url, value, base::Time::Now(),
                                             net::CookieSourceType::kOther));

  EXPECT_TRUE(cookie.get());

  bool result = false;
  base::RunLoop run_loop;

  net::CookieOptions options;
  options.set_include_httponly();
  options.set_same_site_cookie_context(
      net::CookieOptions::SameSiteCookieContext::MakeInclusive());

  cookie_manager()->SetCanonicalCookie(
      *cookie, url, options,
      base::BindOnce(
          [](bool* result, base::RunLoop* run_loop,
             net::CookieAccessResult set_cookie_access_result) {
            *result = set_cookie_access_result.status.IsInclude();
            run_loop->Quit();
          },
          &result, &run_loop));

  // This will run until the cookie is set.
  run_loop.Run();

  // This will run until the cookie listener is updated.
  task_environment()->RunUntilIdle();

  return result;
}

WithPrefetchRearchParam::WithPrefetchRearchParam(PrefetchRearchParam param)
    : param_(param) {}
WithPrefetchRearchParam::~WithPrefetchRearchParam() = default;

// static
std::vector<PrefetchRearchParam> PrefetchRearchParam::Params() {
  // Write parameter combinations declaratively instead of using `for` loops.
  return {
      PrefetchRearchParam{
          .force_off_the_main_thread = false,
          .unblock_async_policy = std::nullopt,
      },
      PrefetchRearchParam{
          .force_off_the_main_thread = false,
          .unblock_async_policy =
              features::PrefetchMatchResolverUnblockAsyncPolicy::kAsyncBlocked,
      },
      PrefetchRearchParam{
          .force_off_the_main_thread = false,
          .unblock_async_policy = features::
              PrefetchMatchResolverUnblockAsyncPolicy::kAsyncBlockedUnmatch,
      },
      PrefetchRearchParam{
          .force_off_the_main_thread = true,
          .check_will_create_url_loader_factory = false,
          .unblock_async_policy = std::nullopt,
      },
      PrefetchRearchParam{
          .force_off_the_main_thread = true,
          .check_will_create_url_loader_factory = true,
          .unblock_async_policy = std::nullopt,
      },
  };
}

void WithPrefetchRearchParam::InitRearchFeatures() {
  if (param_.force_off_the_main_thread) {
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    enabled_features.push_back(
        {features::kPrefetchOffTheMainThread,
         {{features::kPrefetchOffTheMainThreadCheckWillCreateURLLoaderFactory
               .name,
           param_.check_will_create_url_loader_factory ? "true" : "false"}}});
    enabled_features.push_back(
        {features::kPrefetchOffTheMainThreadForceForTesting, {}});

    feature_list_force_off_the_main_thread_.InitWithFeaturesAndParameters(
        enabled_features, {});
  }
  if (param_.unblock_async_policy.has_value()) {
    const char* policy_str = nullptr;
    switch (*param_.unblock_async_policy) {
      case features::PrefetchMatchResolverUnblockAsyncPolicy::kAsyncBlocked:
        policy_str = "AsyncBlocked";
        break;
      case features::PrefetchMatchResolverUnblockAsyncPolicy::
          kAsyncBlockedUnmatch:
        policy_str = "AsyncBlockedUnmatch";
        break;
    }
    feature_list_unblock_async_.InitWithFeaturesAndParameters(
        {{features::kPrefetchMatchResolverUnblockAsync,
          {{"unblock_async_policy", policy_str}}}},
        {});
  } else {
    feature_list_unblock_async_.InitWithFeatures(
        {}, {features::kPrefetchMatchResolverUnblockAsync});
  }
}

PrefetchServiceInjectedEligibilityCheckFuture::
    PrefetchServiceInjectedEligibilityCheckFuture(
        PrefetchService& prefetch_service)
    : prefetch_service_(prefetch_service) {
  prefetch_service_->SetInjectedEligibilityCheckForTesting(base::BindRepeating(
      [](TestFutureType* result_callback_future,
         PrefetchService::InjectedEligibilityCheckResultCallbackForTesting
             callback) {
        result_callback_future->SetValue(std::move(callback));
      },
      base::Unretained(&result_callback_future_)));
}

PrefetchServiceInjectedEligibilityCheckFuture::
    ~PrefetchServiceInjectedEligibilityCheckFuture() {
  prefetch_service_->SetInjectedEligibilityCheckForTesting(
      base::NullCallback());
}

void VerifyIsolationInfo(const net::IsolationInfo& isolation_info) {
  EXPECT_FALSE(isolation_info.IsEmpty());
  EXPECT_FALSE(isolation_info.network_isolation_key().IsEmpty());
  EXPECT_FALSE(isolation_info.network_isolation_key().IsTransient());
  EXPECT_FALSE(isolation_info.site_for_cookies().IsNull());
}

void VerifyCommonRequestState(const GURL& url,
                              const VerifyCommonRequestStateOptions& options,
                              const network::ResourceRequest& request,
                              BrowserContext* browser_context) {
  EXPECT_EQ(request.url, url);
  EXPECT_EQ(request.method, "GET");
  EXPECT_TRUE(request.enable_load_timing);

  EXPECT_EQ(request.credentials_mode,
            network::mojom::CredentialsMode::kInclude);

  EXPECT_EQ(request.load_flags, net::LOAD_PREFETCH);

  std::string sec_purpose_header_value;
  if (options.sec_purpose_header_value) {
    sec_purpose_header_value = options.sec_purpose_header_value.value();
  } else {
    sec_purpose_header_value =
        options.use_prefetch_proxy
            ? blink::kSecPurposePrefetchAnonymousClientIpHeaderValue
            : blink::kSecPurposePrefetchHeaderValue;
  }

  EXPECT_EQ(request.headers.GetHeader(blink::kSecPurposeHeaderName),
            std::optional<std::string>(sec_purpose_header_value));

  EXPECT_EQ(request.headers.GetHeader(net::HttpRequestHeaders::kAccept),
            std::optional<std::string>(FrameAcceptHeaderValue(
                /*allow_sxg_responses=*/false, browser_context)));

  EXPECT_EQ(request.headers.GetHeader("Upgrade-Insecure-Requests"),
            std::optional<std::string>("1"));

  ASSERT_TRUE(request.trusted_params.has_value());
  VerifyIsolationInfo(request.trusted_params->isolation_info);

  EXPECT_EQ(request.priority, options.expected_priority);

  net::HttpRequestHeaders::Iterator header_it(options.additional_headers);
  while (header_it.GetNext()) {
    EXPECT_EQ(request.headers.GetHeader(header_it.name()),
              std::optional<std::string>(header_it.value()));
  }
}

std::unique_ptr<PrePrefetchHandle> PostStartPrePrefetchRequestAndWaitForTesting(
    PrePrefetchService& pre_prefetch_service,
    const GURL& url) {
  std::unique_ptr<PrePrefetchHandle> handle;
  base::TestWaitableEvent done_event;
  base::ThreadPool::PostTask(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(
          [](PrePrefetchService* service, const GURL& url,
             std::unique_ptr<PrePrefetchHandle>* out_handle,
             base::WaitableEvent* event) {
            base::ScopedAllowBaseSyncPrimitivesForTesting allow_blocking;
            *out_handle = service->StartPrePrefetchRequest(
                url, test::kPreloadingEmbedderHistogramSuffixForTesting,
                /*javascript_enabled=*/true,
                /*no_vary_search_hint=*/std::nullopt,
                /*priority=*/PrefetchPriority::kHighest,
                /*additional_headers=*/{},
                /*request_status_listener=*/nullptr, base::TimeDelta(),
                /*should_append_variations_header=*/false,
                /*should_disable_block_until_head_timeout=*/false,
                /*should_bypass_http_cache=*/false);
            event->Signal();
          },
          &pre_prefetch_service, url, &handle, &done_event));
  // Blocks the calling (UI) thread without running its tasks.
  done_event.Wait();
  return handle;
}

}  // namespace content
