// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/prefetch/prefetch_streaming_url_loader.h"

#include "base/containers/span.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "content/browser/preloading/prefetch/prefetch_features.h"
#include "content/browser/preloading/prefetch/prefetch_response_reader.h"
#include "content/browser/preloading/prefetch/prefetch_test_util_internal.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_main_resource_handle.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "net/cookies/cookie_util.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace content {
namespace {

class TestURLLoaderFactory : public network::mojom::URLLoaderFactory {
 public:
  class TestURLLoader : public network::mojom::URLLoader {
   public:
    explicit TestURLLoader(
        mojo::PendingReceiver<network::mojom::URLLoader> receiver)
        : receiver_(this, std::move(receiver)) {}
    ~TestURLLoader() override = default;

    void SetOnFollowRedirectClosure(base::OnceClosure closure) {
      on_follow_redirect_closure_ = std::move(closure);
    }

    // network::mojom::URLLoader
    void FollowRedirect(
        network::HttpRequestHeadersUpdateParams headers_update_params,
        const std::optional<GURL>& new_url) override {
      EXPECT_TRUE(headers_update_params.removed_headers.empty());
      EXPECT_TRUE(headers_update_params.modified_headers.IsEmpty());
      EXPECT_TRUE(headers_update_params.modified_cors_exempt_headers.IsEmpty());
      EXPECT_FALSE(new_url);

      ASSERT_TRUE(on_follow_redirect_closure_);
      std::move(on_follow_redirect_closure_).Run();
    }

    void SetPriority(net::RequestPriority priority,
                     int32_t intra_priority_value) override {}

   private:
    base::OnceClosure on_follow_redirect_closure_;
    mojo::Receiver<network::mojom::URLLoader> receiver_;
  };

  TestURLLoaderFactory() = default;
  ~TestURLLoaderFactory() override = default;

  TestURLLoaderFactory(const TestURLLoaderFactory&) = delete;
  TestURLLoaderFactory& operator=(const TestURLLoaderFactory&) = delete;

  void SimulateReceiveHead(
      net::HttpStatusCode http_status,
      uint32_t expected_total_body_size,
      net::cookie_util::ParsedRequestCookies request_cookies = {}) {
    ASSERT_TRUE(streaming_client_remote_);

    auto head = network::CreateURLResponseHead(http_status);
    head->request_cookies = std::move(request_cookies);

    mojo::ScopedDataPipeConsumerHandle body;
    if (expected_total_body_size > 0) {
      EXPECT_EQ(mojo::CreateDataPipe(expected_total_body_size, producer_handle_,
                                     body),
                MOJO_RESULT_OK);
    }

    streaming_client_remote_->OnReceiveResponse(std::move(head),
                                                std::move(body), std::nullopt);
  }

  void SimulateReceiveData(const std::string& data,
                           bool expected_successful = true) {
    ASSERT_TRUE(producer_handle_);
    MojoResult write_result =
        producer_handle_->WriteAllData(base::as_byte_span(data));

    if (expected_successful) {
      EXPECT_EQ(write_result, MOJO_RESULT_OK);
    } else {
      EXPECT_NE(write_result, MOJO_RESULT_OK);
    }
  }

  void SimulateResponseComplete(net::Error net_error) {
    producer_handle_.reset();

    network::URLLoaderCompletionStatus completion_status(net_error);
    streaming_client_remote_->OnComplete(completion_status);
  }

  void SimulateRedirect(
      const GURL& redirect_url,
      net::HttpStatusCode http_status,
      net::cookie_util::ParsedRequestCookies request_cookies = {}) {
    ASSERT_TRUE(streaming_client_remote_);

    net::RedirectInfo redirect_info;
    redirect_info.new_url = redirect_url;

    auto head = network::CreateURLResponseHead(http_status);
    head->request_cookies = std::move(request_cookies);

    streaming_client_remote_->OnReceiveRedirect(redirect_info, std::move(head));
  }

  void SimulateTransferSizeUpdated(int32_t transfer_size_diff) {
    ASSERT_TRUE(streaming_client_remote_);
    streaming_client_remote_->OnTransferSizeUpdated(transfer_size_diff);
  }

  bool IsURLLoaderClientConnected() {
    return streaming_client_remote_.is_connected();
  }

  void DisconnectMojoPipes() {
    EXPECT_TRUE(streaming_client_remote_);
    streaming_client_remote_.reset();
  }

  TestURLLoader* test_url_loader() { return test_url_loader_.get(); }

 private:
  // network::mojom::URLLoaderFactory
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> receiver,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& url_request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override {
    ASSERT_FALSE(streaming_client_remote_);
    ASSERT_FALSE(test_url_loader_);
    EXPECT_EQ(request_id, 0);
    EXPECT_EQ(options,
              network::mojom::kURLLoadOptionSendSSLInfoWithResponse |
                  network::mojom::kURLLoadOptionSniffMimeType |
                  network::mojom::kURLLoadOptionSendSSLInfoForCertificateError);

    streaming_client_remote_.Bind(std::move(client));
    test_url_loader_ = std::make_unique<TestURLLoader>(std::move(receiver));
  }

  void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver)
      override {
    receivers_.Add(this, std::move(receiver));
  }

  mojo::Remote<network::mojom::URLLoaderClient> streaming_client_remote_;
  mojo::ReceiverSet<network::mojom::URLLoaderFactory> receivers_;
  mojo::ScopedDataPipeProducerHandle producer_handle_;
  std::unique_ptr<TestURLLoader> test_url_loader_;
};

class PrefetchStreamingURLLoaderTest
    : public ::testing::Test,
      public WithPrefetchRearchParam,
      // 1st bool: `ShouldWaitForHeadReceived()`.
      // 2nd bool: `IsReusable()`.
      public ::testing::WithParamInterface<
          std::tuple<PrefetchRearchParam, bool, bool>> {
 public:
  PrefetchStreamingURLLoaderTest()
      : WithPrefetchRearchParam(std::get<0>(GetParam())) {}

  void SetUp() override {
    InitRearchFeatures();
    task_environment_ = std::make_unique<BrowserTaskEnvironment>(
        base::test::TaskEnvironment::TimeSource::MOCK_TIME);
    test_url_loader_factory_ = std::make_unique<TestURLLoaderFactory>();
  }

  void TearDown() override { scoped_feature_list_.Reset(); }

  BrowserTaskEnvironment* task_environment() { return task_environment_.get(); }

  TestURLLoaderFactory* test_url_loader_factory() {
    return test_url_loader_factory_.get();
  }

  scoped_refptr<network::SharedURLLoaderFactory>
  shared_test_url_loader_factory() {
    return base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
        test_url_loader_factory());
  }

  bool ShouldWaitForHeadReceived() const { return std::get<1>(GetParam()); }
  bool IsReusable() const { return std::get<2>(GetParam()); }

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
      std::optional<PrefetchErrorOnResponseReceived>
          error_on_response_received = std::nullopt,
      base::TimeDelta timeout_duration = {}) {
    return content::CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
        std::move(url_loader_factory), prefetch_request, on_response_received,
        on_complete, on_receive_redirect, on_head_received,
        error_on_response_received, timeout_duration, IsReusable());
  }

 private:
  std::unique_ptr<BrowserTaskEnvironment> task_environment_;
  std::unique_ptr<TestURLLoaderFactory> test_url_loader_factory_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    PrefetchStreamingURLLoaderTest,
    testing::Combine(testing::ValuesIn(PrefetchRearchParam::Params()),
                     ::testing::Bool(),
                     ::testing::Bool()));

TEST_P(PrefetchStreamingURLLoaderTest, SuccessfulServedAfterCompletion) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");
  const std::string kBodyContent = "example body";

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_response_received_loop;
  base::RunLoop on_head_received_loop;
  base::RunLoop on_complete;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          &on_response_received_loop, &on_complete,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          &on_head_received_loop);

  // Simulates receiving the head and body for the prefetch.
  test_url_loader_factory()->SimulateReceiveHead(net::HTTP_OK,
                                                 kBodyContent.size());
  on_response_received_loop.Run();
  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }

  EXPECT_TRUE(response_reader->Servable(base::TimeDelta::Max()));

  test_url_loader_factory()->SimulateReceiveData(kBodyContent);
  test_url_loader_factory()->SimulateResponseComplete(net::OK);
  on_complete.Run();

  EXPECT_TRUE(response_reader->Servable(base::TimeDelta::Max()));

  // Streaming loader deletes itself asynchronously on prefetch completion.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  // Gets handler to serve prefetch from |reseponse_reader|. After this
  // |response_reader| is self owned, so |weak_response_reader| should be used
  // after this point.
  base::WeakPtr<PrefetchResponseReader> weak_response_reader =
      response_reader->GetWeakPtr();
  EXPECT_EQ(weak_response_reader->GetBodyTeeForTesting() != nullptr,
            IsReusable());
  PrefetchRequestHandler request_handler =
      weak_response_reader->CreateRequestHandler().first;
  EXPECT_EQ(weak_response_reader->Servable(base::TimeDelta::Max()),
            IsReusable());
  response_reader.reset();

  // Set up URLLoaderClient to "serve" the prefetch.
  std::unique_ptr<PrefetchTestURLLoaderClient> serving_url_loader_client =
      std::make_unique<PrefetchTestURLLoaderClient>();

  network::ResourceRequest serving_request;
  serving_request.url = kTestUrl;
  serving_request.method = "GET";

  std::move(request_handler)
      .Run(serving_request,
           serving_url_loader_client->BindURLloaderAndGetReceiver(),
           serving_url_loader_client->BindURLLoaderClientAndGetRemote());

  // Wait for the data to be drained from the body pipe.
  task_environment()->RunUntilIdle();

  EXPECT_TRUE(serving_url_loader_client->body_finished());
  EXPECT_EQ(serving_url_loader_client->body_content(), kBodyContent);
  EXPECT_EQ(serving_url_loader_client->total_bytes_read(), kBodyContent.size());

  EXPECT_TRUE(serving_url_loader_client->completion_status());
  EXPECT_EQ(serving_url_loader_client->completion_status()->error_code,
            net::OK);
  EXPECT_EQ(serving_url_loader_client->received_redirects().size(), 0U);

  serving_url_loader_client->DisconnectMojoPipes();

  EXPECT_TRUE(weak_response_reader);
  task_environment()->RunUntilIdle();
  // Once the `PrefetchResponseReader` serves is finished (all prefetched data
  // served) and the serving mojo pipe is disconnected, it should delete
  // itself.
  EXPECT_FALSE(weak_response_reader);

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kSuccessfulServedAfterCompletion, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, SuccessfulServedBeforeCompletion) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");
  const std::string kBodyContent1 = "example";
  const std::string kBodyContent2 = " body";

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_response_received_loop;
  base::RunLoop on_head_received_loop;
  base::RunLoop on_complete;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          &on_response_received_loop, &on_complete,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          &on_head_received_loop);

  // Simulates receiving the head for the prefetch, receiving part of the body
  // data, start to serve the prefetch, and then getting the rest of the body
  // data. This should result in the data being streamed directly to the serving
  // URL loader.
  test_url_loader_factory()->SimulateReceiveHead(
      net::HTTP_OK, kBodyContent1.size() + kBodyContent2.size());
  on_response_received_loop.Run();
  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }

  EXPECT_TRUE(response_reader->Servable(base::TimeDelta::Max()));

  test_url_loader_factory()->SimulateReceiveData(kBodyContent1);

  // Gets handler to serve prefetch from |reseponse_reader|. After this
  // |response_reader| is self owned, so |weak_response_reader| should be used
  // after this point.
  base::WeakPtr<PrefetchResponseReader> weak_response_reader =
      response_reader->GetWeakPtr();
  EXPECT_EQ(weak_response_reader->GetBodyTeeForTesting() != nullptr,
            IsReusable());
  PrefetchRequestHandler request_handler =
      weak_response_reader->CreateRequestHandler().first;
  EXPECT_EQ(weak_response_reader->Servable(base::TimeDelta::Max()),
            IsReusable());
  response_reader.reset();

  // Set up URLLoaderClient to "serve" the prefetch.
  std::unique_ptr<PrefetchTestURLLoaderClient> serving_url_loader_client =
      std::make_unique<PrefetchTestURLLoaderClient>();

  network::ResourceRequest serving_request;
  serving_request.url = kTestUrl;
  serving_request.method = "GET";

  std::move(request_handler)
      .Run(serving_request,
           serving_url_loader_client->BindURLloaderAndGetReceiver(),
           serving_url_loader_client->BindURLLoaderClientAndGetRemote());
  task_environment()->RunUntilIdle();

  // The serving URL loader should immediately get the data that has been
  // received so far.
  EXPECT_FALSE(serving_url_loader_client->body_finished());
  EXPECT_EQ(serving_url_loader_client->body_content(), kBodyContent1);
  EXPECT_EQ(serving_url_loader_client->total_bytes_read(),
            kBodyContent1.size());

  EXPECT_FALSE(serving_url_loader_client->completion_status());

  // The rest of the data is received. This data should be directly streamed to
  // the serving URL loader.
  test_url_loader_factory()->SimulateReceiveData(kBodyContent2);
  test_url_loader_factory()->SimulateResponseComplete(net::OK);
  on_complete.Run();

  // Streaming loader deletes itself asynchronously on prefetch completion.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  EXPECT_TRUE(serving_url_loader_client->body_finished());
  EXPECT_EQ(serving_url_loader_client->body_content(),
            kBodyContent1 + kBodyContent2);
  EXPECT_EQ(serving_url_loader_client->total_bytes_read(),
            kBodyContent1.size() + kBodyContent2.size());

  EXPECT_TRUE(serving_url_loader_client->completion_status());
  EXPECT_EQ(serving_url_loader_client->completion_status()->error_code,
            net::OK);
  EXPECT_EQ(serving_url_loader_client->received_redirects().size(), 0U);

  serving_url_loader_client->DisconnectMojoPipes();

  EXPECT_TRUE(weak_response_reader);
  task_environment()->RunUntilIdle();
  // Once the `PrefetchResponseReader` serves is finished (all prefetched data
  // served) and the serving mojo pipe is disconnected, it should delete
  // itself.
  EXPECT_FALSE(weak_response_reader);

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kSuccessfulServedBeforeCompletion, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, SuccessfulNotServed) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");
  const std::string kBodyContent = "example body";

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_response_received_loop;
  base::RunLoop on_head_received_loop;
  base::RunLoop on_complete;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          &on_response_received_loop, &on_complete,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          &on_head_received_loop);

  // Simulates a successful prefetch that is not used.
  test_url_loader_factory()->SimulateReceiveHead(net::HTTP_OK,
                                                 kBodyContent.size());
  on_response_received_loop.Run();
  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }

  EXPECT_TRUE(response_reader->Servable(base::TimeDelta::Max()));

  test_url_loader_factory()->SimulateReceiveData(kBodyContent);
  test_url_loader_factory()->SimulateResponseComplete(net::OK);
  on_complete.Run();

  // Streaming loader deletes itself asynchronously on prefetch completion.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  response_reader.reset();

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kSuccessfulNotServed, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, FailedInvalidHead) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_response_received_loop;
  base::RunLoop on_head_received_loop;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          &on_response_received_loop,
          /*on_complete=*/NotReachedTagForTests(),
          /*on_receive_redirect=*/NotReachedTagForTests(),
          &on_head_received_loop);

  // Simulates a prefetch with a non-2XX response. This should be marked as not
  // servable.
  test_url_loader_factory()->SimulateReceiveHead(net::HTTP_NOT_FOUND, 0);
  on_response_received_loop.Run();
  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }

  EXPECT_FALSE(response_reader->Servable(base::TimeDelta::Max()));

  response_reader.reset();

  // Streaming loader deletes itself asynchronously once prefetching URL loader
  // is disconnected.
  test_url_loader_factory()->DisconnectMojoPipes();
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kFailedNon2XX, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, FailedNetError_HeadReceived) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");
  const std::string kBodyContent = "example body";

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_response_received_loop;
  base::RunLoop on_head_received_loop;
  base::RunLoop on_complete;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          &on_response_received_loop, &on_complete,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          &on_head_received_loop);

  // Simulates a prefetch with a non-OK net error.
  test_url_loader_factory()->SimulateReceiveHead(net::HTTP_OK,
                                                 kBodyContent.size());
  on_response_received_loop.Run();
  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }

  EXPECT_TRUE(response_reader->Servable(base::TimeDelta::Max()));

  test_url_loader_factory()->SimulateReceiveData(kBodyContent);
  test_url_loader_factory()->SimulateResponseComplete(net::ERR_FAILED);
  on_complete.Run();

  EXPECT_FALSE(response_reader->Servable(base::TimeDelta::Max()));

  // Streaming loader deletes itself asynchronously on prefetch completion.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  response_reader.reset();

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kFailedNetError, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, FailedNetError_HeadNotReveived) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_head_received_loop;
  base::RunLoop on_complete;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          /*on_response_received=*/NotReachedTagForTests(), &on_complete,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          &on_head_received_loop);

  // Simulate getting a non-OK net error.
  test_url_loader_factory()->SimulateResponseComplete(net::ERR_FAILED);
  on_complete.Run();

  // Streaming loader deletes itself asynchronously on prefetch completion.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }

  EXPECT_FALSE(response_reader->Servable(base::TimeDelta::Max()));

  response_reader.reset();

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kFailedNetError, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, FailedNetErrorButServed) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");
  const std::string kBodyContent = "example body";

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_response_received_loop;
  base::RunLoop on_head_received_loop;
  base::RunLoop on_complete;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          &on_response_received_loop, &on_complete,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          &on_head_received_loop);

  // Simulates receiving the head for the prefetch, receiving part of the body
  // data, start to serve the prefetch, and then getting a net error. The error
  // should be passed to the serving URL loader.
  test_url_loader_factory()->SimulateReceiveHead(net::HTTP_OK,
                                                 kBodyContent.size());
  on_response_received_loop.Run();
  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }

  EXPECT_TRUE(response_reader->Servable(base::TimeDelta::Max()));

  test_url_loader_factory()->SimulateReceiveData(kBodyContent);

  // Gets handler to serve prefetch from |reseponse_reader|. After this
  // |response_reader| is self owned, so |weak_response_reader| should be used
  // after this point.
  base::WeakPtr<PrefetchResponseReader> weak_response_reader =
      response_reader->GetWeakPtr();
  EXPECT_EQ(weak_response_reader->GetBodyTeeForTesting() != nullptr,
            IsReusable());
  PrefetchRequestHandler request_handler =
      weak_response_reader->CreateRequestHandler().first;
  EXPECT_EQ(weak_response_reader->Servable(base::TimeDelta::Max()),
            IsReusable());
  response_reader.reset();

  // Set up URLLoaderClient to "serve" the prefetch.
  std::unique_ptr<PrefetchTestURLLoaderClient> serving_url_loader_client =
      std::make_unique<PrefetchTestURLLoaderClient>();

  network::ResourceRequest serving_request;
  serving_request.url = kTestUrl;
  serving_request.method = "GET";

  std::move(request_handler)
      .Run(serving_request,
           serving_url_loader_client->BindURLloaderAndGetReceiver(),
           serving_url_loader_client->BindURLLoaderClientAndGetRemote());
  task_environment()->RunUntilIdle();

  // The serving URL loader should immediately get the data that has been
  // received so far.
  EXPECT_FALSE(serving_url_loader_client->body_finished());
  EXPECT_EQ(serving_url_loader_client->body_content(), kBodyContent);
  EXPECT_EQ(serving_url_loader_client->total_bytes_read(), kBodyContent.size());

  EXPECT_FALSE(serving_url_loader_client->completion_status());

  // Once the net error is received, the serving URL loader should be notified.
  test_url_loader_factory()->SimulateResponseComplete(net::ERR_FAILED);
  on_complete.Run();

  // Streaming loader deletes itself asynchronously on prefetch completion.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  EXPECT_TRUE(serving_url_loader_client->body_finished());
  EXPECT_EQ(serving_url_loader_client->body_content(), kBodyContent);
  EXPECT_EQ(serving_url_loader_client->total_bytes_read(), kBodyContent.size());

  EXPECT_TRUE(serving_url_loader_client->completion_status());
  EXPECT_EQ(serving_url_loader_client->completion_status()->error_code,
            net::ERR_FAILED);
  EXPECT_EQ(serving_url_loader_client->received_redirects().size(), 0U);

  serving_url_loader_client->DisconnectMojoPipes();

  EXPECT_TRUE(weak_response_reader);
  task_environment()->RunUntilIdle();
  // Once the `PrefetchResponseReader` serves is finished (all prefetched data
  // served) and the serving mojo pipe is disconnected, it should delete
  // itself.
  EXPECT_FALSE(weak_response_reader);

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kFailedNetErrorButServed, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, EligibleRedirect) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");
  const GURL kRedirectUrl = GURL("https://redirect.com");
  const std::string kBodyContent = "example body";

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  OnPrefetchReceiveRedirectTestFuture on_receive_redirect;
  base::RunLoop on_follow_redirect_loop;
  base::RunLoop on_response_received_loop;
  base::RunLoop on_head_received_loop;
  base::RunLoop on_complete;

  // `on_complete` and `on_head_received_loop` shouldn't be notified via
  // `redirect_response_reader`.
  auto [redirect_response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          &on_response_received_loop, /*on_complete=*/NotReachedTagForTests(),
          &on_receive_redirect,
          /*on_head_received=*/NotReachedTagForTests());

  ASSERT_TRUE(test_url_loader_factory()->test_url_loader());
  test_url_loader_factory()->test_url_loader()->SetOnFollowRedirectClosure(
      on_follow_redirect_loop.QuitClosure());

  // Simulate a redirect that should be followed by the URL loader.
  test_url_loader_factory()->SimulateRedirect(kRedirectUrl,
                                              net::HTTP_PERMANENT_REDIRECT);
  auto [redirect_info, redirect_head] = on_receive_redirect.Take();

  ASSERT_TRUE(streaming_loader);
  streaming_loader->HandleRedirect(PrefetchRedirectStatus::kFollow,
                                   redirect_info, std::move(redirect_head),
                                   /*headers_update_params=*/{});
  on_follow_redirect_loop.Run();

  // Switch to a new ResponseReader.
  // `on_complete` and `on_head_received_loop` should be notified via
  // `final_response_reader`.
  auto final_response_reader = base::MakeRefCounted<PrefetchResponseReader>(
      base::BindOnce([](base::RunLoop* on_head_received_loop,
                        bool is_success) { on_head_received_loop->Quit(); },
                     &on_head_received_loop),
      base::BindOnce(
          [](base::RunLoop* on_complete, bool is_success,
             const network::URLLoaderCompletionStatus& completion_status) {
            on_complete->Quit();
          },
          &on_complete),
      perfetto::Flow::ProcessScoped(0), IsReusable());
  ASSERT_TRUE(streaming_loader);
  streaming_loader->SetResponseReader(final_response_reader->GetWeakPtr());

  // Simulates receiving the prefetch after the redirect
  test_url_loader_factory()->SimulateReceiveHead(net::HTTP_OK,
                                                 kBodyContent.size());
  on_response_received_loop.Run();
  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }

  EXPECT_TRUE(final_response_reader->Servable(base::TimeDelta::Max()));

  test_url_loader_factory()->SimulateReceiveData(kBodyContent);
  test_url_loader_factory()->SimulateResponseComplete(net::OK);
  on_complete.Run();

  // Streaming loader deletes itself asynchronously on prefetch completion.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  EXPECT_TRUE(final_response_reader->Servable(base::TimeDelta::Max()));

  // Simulates serving the redirect.
  base::WeakPtr<PrefetchResponseReader> weak_redirect_response_reader =
      redirect_response_reader->GetWeakPtr();
  PrefetchRequestHandler redirect_handler =
      weak_redirect_response_reader->CreateRequestHandler().first;
  redirect_response_reader.reset();

  std::unique_ptr<PrefetchTestURLLoaderClient> redirect_url_loader_client =
      std::make_unique<PrefetchTestURLLoaderClient>();

  network::ResourceRequest serving_request;
  serving_request.url = kTestUrl;
  serving_request.method = "GET";

  ASSERT_TRUE(redirect_handler);
  std::move(redirect_handler)
      .Run(serving_request,
           redirect_url_loader_client->BindURLloaderAndGetReceiver(),
           redirect_url_loader_client->BindURLLoaderClientAndGetRemote());

  // Wait for the redirect to be sent to |redirect_url_loader_client|.
  task_environment()->RunUntilIdle();

  EXPECT_FALSE(redirect_url_loader_client->body_finished());
  EXPECT_EQ(redirect_url_loader_client->body_content(), "");
  EXPECT_EQ(redirect_url_loader_client->total_bytes_read(), 0U);

  EXPECT_FALSE(redirect_url_loader_client->completion_status());
  EXPECT_EQ(redirect_url_loader_client->received_redirects().size(), 1U);

  redirect_url_loader_client->DisconnectMojoPipes();

  EXPECT_TRUE(weak_redirect_response_reader);
  task_environment()->RunUntilIdle();
  // Once the `PrefetchResponseReader` serves is finished (the redirect is
  // served) and the serving mojo pipe is disconnected, it should delete
  // itself while the streaming loader is still alive.
  EXPECT_FALSE(weak_redirect_response_reader);

  // Simulates serving the final response.
  base::WeakPtr<PrefetchResponseReader> weak_final_response_reader =
      final_response_reader->GetWeakPtr();
  PrefetchRequestHandler final_response_handler =
      weak_final_response_reader->CreateRequestHandler().first;
  final_response_reader.reset();

  // Set up URLLoaderClient to "serve" the prefetch.
  std::unique_ptr<PrefetchTestURLLoaderClient> serving_url_loader_client =
      std::make_unique<PrefetchTestURLLoaderClient>();

  std::move(final_response_handler)
      .Run(serving_request,
           serving_url_loader_client->BindURLloaderAndGetReceiver(),
           serving_url_loader_client->BindURLLoaderClientAndGetRemote());

  // Wait for the data to be drained from the body pipe.
  task_environment()->RunUntilIdle();

  EXPECT_TRUE(serving_url_loader_client->body_finished());
  EXPECT_EQ(serving_url_loader_client->body_content(), kBodyContent);
  EXPECT_EQ(serving_url_loader_client->total_bytes_read(), kBodyContent.size());

  EXPECT_TRUE(serving_url_loader_client->completion_status());
  EXPECT_EQ(serving_url_loader_client->completion_status()->error_code,
            net::OK);
  EXPECT_EQ(serving_url_loader_client->received_redirects().size(), 0U);

  serving_url_loader_client->DisconnectMojoPipes();

  EXPECT_TRUE(weak_final_response_reader);
  task_environment()->RunUntilIdle();
  // Once the `PrefetchResponseReader` serves is finished (all prefetched data
  // served) and the serving mojo pipe is disconnected, it should delete
  // itself.
  EXPECT_FALSE(weak_final_response_reader);

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kSuccessfulServedAfterCompletion, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, IneligibleRedirect) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  OnPrefetchReceiveRedirectTestFuture on_receive_redirect;
  base::RunLoop on_head_received_loop;

  // TODO(https://crbug.com/400761083): `on_complete` isn't called upon failed
  // redirects, but for completeness we might want to call the callbacks (or
  // another new callback).
  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          /*on_response_received=*/NotReachedTagForTests(),
          /*on_complete=*/NotReachedTagForTests(), &on_receive_redirect,
          &on_head_received_loop);

  // Simulate a redirect that should not be followed by the URL loader.
  test_url_loader_factory()->SimulateRedirect(GURL("https://redirect.com"),
                                              net::HTTP_PERMANENT_REDIRECT);
  auto [redirect_info, redirect_head] = on_receive_redirect.Take();

  ASSERT_TRUE(streaming_loader);
  streaming_loader->HandleRedirect(PrefetchRedirectStatus::kFail, redirect_info,
                                   std::move(redirect_head),
                                   /*headers_update_params=*/{});

  // Streaming loader deletes itself asynchronously on redirect failure.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }

  EXPECT_FALSE(response_reader->Servable(base::TimeDelta::Max()));

  response_reader.reset();

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kFailedInvalidRedirect, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, RedirectSwitchInNetworkContext) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  OnPrefetchReceiveRedirectTestFuture on_receive_redirect;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          /*on_response_received=*/NotReachedTagForTests(),
          /*on_complete=*/NotReachedTagForTests(), &on_receive_redirect,
          // When a redirect causes a change in network context, the
          // on_receive_head_callback_ is not called, and is passed to the
          // follow up PrefetchStreamingURLLoader that will follow the redirect
          // in the other network context.
          /*on_head_received=*/NotReachedTagForTests());

  // Simulate a redirect that should not be followed by the URL loader.
  test_url_loader_factory()->SimulateRedirect(GURL("https://redirect.com"),
                                              net::HTTP_PERMANENT_REDIRECT);
  auto [redirect_info, redirect_head] = on_receive_redirect.Take();

  // Simulate an eligible redirect that requires a change in the network
  // context. When this happens the streaming_loader will stop the fetch, and a
  // new streaming URL loader would start to fetch the redirect URL.
  ASSERT_TRUE(streaming_loader);
  streaming_loader->HandleRedirect(
      PrefetchRedirectStatus::kSwitchNetworkContext, redirect_info,
      std::move(redirect_head), /*headers_update_params=*/{});

  // Streaming loader deletes itself asynchronously on a switching redirect.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  EXPECT_FALSE(test_url_loader_factory()->IsURLLoaderClientConnected());

  // The response_reader is marked as not servable, but it can serve the
  // redirect. The follow up streaming URL loader would then continue serving
  // the prefetch.
  EXPECT_FALSE(response_reader->Servable(base::TimeDelta::Max()));
  base::WeakPtr<PrefetchResponseReader> weak_response_reader =
      response_reader->GetWeakPtr();
  PrefetchRequestHandler redirect_handler =
      weak_response_reader->CreateRequestHandler().first;
  response_reader.reset();

  std::unique_ptr<PrefetchTestURLLoaderClient> serving_url_loader_client =
      std::make_unique<PrefetchTestURLLoaderClient>();

  network::ResourceRequest serving_request;
  serving_request.url = kTestUrl;
  serving_request.method = "GET";

  std::move(redirect_handler)
      .Run(serving_request,
           serving_url_loader_client->BindURLloaderAndGetReceiver(),
           serving_url_loader_client->BindURLLoaderClientAndGetRemote());

  task_environment()->RunUntilIdle();

  // The response_reader should only serve a redirect.
  EXPECT_FALSE(serving_url_loader_client->body_finished());
  EXPECT_EQ(serving_url_loader_client->body_content(), "");
  EXPECT_EQ(serving_url_loader_client->total_bytes_read(), 0U);
  EXPECT_FALSE(serving_url_loader_client->completion_status());
  EXPECT_EQ(serving_url_loader_client->received_redirects().size(), 1U);

  serving_url_loader_client->DisconnectMojoPipes();

  EXPECT_TRUE(weak_response_reader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(weak_response_reader);

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::
          kServedSwitchInNetworkContextForRedirect,
      1);
}

TEST_P(PrefetchStreamingURLLoaderTest,
       PausedEligibleRedirect_UrlLoaderDisconnect) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_complete;
  OnPrefetchReceiveRedirectTestFuture on_receive_redirect;
  base::RunLoop on_head_received_loop;
  base::RunLoop on_deletion_scheduled_loop;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          /*on_response_received=*/NotReachedTagForTests(), &on_complete,
          &on_receive_redirect, &on_head_received_loop);
  streaming_loader->SetOnDeletionScheduledForTests(
      on_deletion_scheduled_loop.QuitClosure());

  // Simulate a redirect that should be followed by the URL loader. The URL
  // loader needs to pause until the eligibility check is complete.
  test_url_loader_factory()->SimulateRedirect(GURL("https://redirect.com"),
                                              net::HTTP_PERMANENT_REDIRECT);
  ASSERT_TRUE(on_receive_redirect.Wait());

  // Simulate the result of the eligibility check is done after the network URL
  // loader stops and before streaming loader is deleted.
  test_url_loader_factory()->DisconnectMojoPipes();
  on_deletion_scheduled_loop.Run();
  ASSERT_TRUE(streaming_loader);
  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }
  on_complete.Run();
  task_environment()->RunUntilIdle();

  // Streaming loader deletes itself asynchronously once prefetching URL loader
  // is disconnected.
  EXPECT_FALSE(streaming_loader);

  // Since the network URL loader was disconnected, then redirect cannot be
  // followed and the prefetch should not be servable.
  EXPECT_FALSE(response_reader->Servable(base::TimeDelta::Max()));

  response_reader.reset();

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kFailedNetError, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, UnexpectedUrlLoaderDisconnect) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_head_received_loop;
  base::RunLoop on_complete;
  base::RunLoop on_deletion_scheduled_loop;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          /*on_response_received=*/NotReachedTagForTests(), &on_complete,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          &on_head_received_loop);

  streaming_loader->SetOnDeletionScheduledForTests(
      on_deletion_scheduled_loop.QuitClosure());

  // Simulate unexpected mojo disconnection before receiving any responses.
  test_url_loader_factory()->DisconnectMojoPipes();
  on_deletion_scheduled_loop.Run();
  ASSERT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();

  // Streaming loader deletes itself asynchronously once prefetching URL loader
  // is disconnected.
  EXPECT_FALSE(streaming_loader);

  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }

  // Since the network URL loader was disconnected, then prefetch should not be
  // servable.
  EXPECT_FALSE(response_reader->Servable(base::TimeDelta::Max()));

  response_reader.reset();

  // Unexpected disconnection is considered as a network failure.
  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kFailedNetError, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, Decoy) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");
  const std::string kBodyContent = "example body";

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_response_received_loop;
  base::RunLoop on_head_received_loop;
  base::RunLoop on_complete;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          &on_response_received_loop, &on_complete,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          &on_head_received_loop,
          PrefetchErrorOnResponseReceived::kPrefetchWasDecoy);

  // Simulates a successful prefetch that is not used. However, since the
  // prefetch is marked as a decoy, it cannot be served.
  test_url_loader_factory()->SimulateReceiveHead(net::HTTP_OK,
                                                 kBodyContent.size());
  on_response_received_loop.Run();

  EXPECT_FALSE(response_reader->Servable(base::TimeDelta::Max()));

  // On a decoy, the body pipe is closed since the data should not be stored.
  test_url_loader_factory()->SimulateReceiveData(kBodyContent,
                                                 /*expected_successful=*/false);
  test_url_loader_factory()->SimulateResponseComplete(net::OK);
  on_complete.Run();

  response_reader.reset();

  // Streaming loader deletes itself asynchronously on prefetch completion.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kPrefetchWasDecoy, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, Timeout) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_complete;
  base::RunLoop on_head_received_loop;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          /*on_response_received=*/NotReachedTagForTests(), &on_complete,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          &on_head_received_loop, std::nullopt,
          /*timeout_duration=*/base::Seconds(1));

  task_environment()->FastForwardBy(base::Seconds(1));
  on_complete.Run();
  EXPECT_EQ(response_reader->completion_status()->error_code,
            net::ERR_TIMED_OUT);
  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }

  // Disconnected due to timeout.
  EXPECT_FALSE(test_url_loader_factory()->IsURLLoaderClientConnected());

  // Streaming loader deletes itself asynchronously once prefetching URL loader
  // is disconnected.
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  EXPECT_FALSE(response_reader->Servable(base::TimeDelta::Max()));

  response_reader.reset();

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kFailedNetError, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, StopTimeoutTimerAfterBeingServed) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");
  const std::string kBodyContent = "example body";

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_response_received_loop;
  base::RunLoop on_complete;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          &on_response_received_loop, &on_complete,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          /*on_head_received=*/nullptr, std::nullopt,
          /*timeout_duration=*/base::Seconds(1));

  // Simulates receiving the head of the prefetch response.
  test_url_loader_factory()->SimulateReceiveHead(net::HTTP_OK,
                                                 kBodyContent.size());
  on_response_received_loop.Run();

  EXPECT_TRUE(response_reader->Servable(base::TimeDelta::Max()));

  // Simulate serving the prefetch. This should stop the timeout timer.
  base::WeakPtr<PrefetchResponseReader> weak_response_reader =
      response_reader->GetWeakPtr();
  EXPECT_EQ(weak_response_reader->GetBodyTeeForTesting() != nullptr,
            IsReusable());
  PrefetchRequestHandler request_handler =
      weak_response_reader->CreateRequestHandler().first;
  EXPECT_EQ(weak_response_reader->Servable(base::TimeDelta::Max()),
            IsReusable());
  response_reader.reset();

  std::unique_ptr<PrefetchTestURLLoaderClient> serving_url_loader_client =
      std::make_unique<PrefetchTestURLLoaderClient>();

  network::ResourceRequest serving_request;
  serving_request.url = kTestUrl;
  serving_request.method = "GET";

  std::move(request_handler)
      .Run(serving_request,
           serving_url_loader_client->BindURLloaderAndGetReceiver(),
           serving_url_loader_client->BindURLLoaderClientAndGetRemote());

  // Since the prefetch has been served, the timeout trigger should not be
  // triggered.
  task_environment()->FastForwardBy(base::Seconds(10));

  // Simulate receiving the body of the response.
  test_url_loader_factory()->SimulateReceiveData(kBodyContent);
  test_url_loader_factory()->SimulateResponseComplete(net::OK);

  on_complete.Run();
  ASSERT_TRUE(weak_response_reader);
  EXPECT_EQ(weak_response_reader->completion_status()->error_code, net::OK);
  EXPECT_EQ(weak_response_reader->Servable(base::TimeDelta::Max()),
            IsReusable());

  // Wait for the data to be drained from the body pipe.
  // Streaming loader deletes itself asynchronously on prefetch completion.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  EXPECT_TRUE(serving_url_loader_client->body_finished());
  EXPECT_EQ(serving_url_loader_client->body_content(), kBodyContent);
  EXPECT_EQ(serving_url_loader_client->total_bytes_read(), kBodyContent.size());

  EXPECT_TRUE(serving_url_loader_client->completion_status());
  EXPECT_EQ(serving_url_loader_client->completion_status()->error_code,
            net::OK);

  ASSERT_TRUE(weak_response_reader);
  EXPECT_EQ(weak_response_reader->Servable(base::TimeDelta::Max()),
            IsReusable());

  serving_url_loader_client->DisconnectMojoPipes();

  EXPECT_TRUE(weak_response_reader);
  task_environment()->RunUntilIdle();
  // Once the `PrefetchResponseReader` serves is finished (all prefetched data
  // served) and the serving mojo pipe is disconnected, it should delete
  // itself.
  EXPECT_FALSE(weak_response_reader);

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kSuccessfulServedBeforeCompletion, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, StaleResponse) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");
  const std::string kBodyContent = "example body";

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_response_received_loop;
  base::RunLoop on_complete;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          &on_response_received_loop, &on_complete,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          /*on_head_received=*/nullptr);

  // Simulates a successful prefetch that is not used.
  test_url_loader_factory()->SimulateReceiveHead(net::HTTP_OK,
                                                 kBodyContent.size());
  on_response_received_loop.Run();

  task_environment()->FastForwardBy(base::Seconds(2));

  // The staleness of the streaming URL loader response is measured from when
  // the response is complete, not when the head is received.
  EXPECT_TRUE(response_reader->Servable(base::TimeDelta()));

  test_url_loader_factory()->SimulateReceiveData(kBodyContent);
  test_url_loader_factory()->SimulateResponseComplete(net::OK);
  on_complete.Run();

  // Streaming loader deletes itself asynchronously on prefetch completion.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  task_environment()->FastForwardBy(base::Seconds(4));

  // The response should not be servable if its been too long since it has
  // completed.
  EXPECT_FALSE(response_reader->Servable(base::Seconds(3)));
  EXPECT_FALSE(response_reader->Servable(base::Seconds(4)));
  EXPECT_TRUE(response_reader->Servable(base::Seconds(5)));

  response_reader.reset();

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kSuccessfulNotServed, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, TransferSizeUpdated) {
  base::HistogramTester histogram_tester;
  const GURL kTestUrl = GURL("https://example.com");
  const std::string kBodyContent = "example body";

  std::unique_ptr<network::ResourceRequest> prefetch_request =
      std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  base::RunLoop on_response_received_loop;
  base::RunLoop on_complete;

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          &on_response_received_loop, &on_complete,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          /*on_head_received=*/nullptr);

  // Simulates receiving the head for the prefetch, receiving part of the body
  // data, start to serve the prefetch, and then getting the rest of the body
  // data. This should result in the data being streamed directly to the serving
  // URL loader.
  test_url_loader_factory()->SimulateReceiveHead(net::HTTP_OK,
                                                 kBodyContent.size());
  on_response_received_loop.Run();

  EXPECT_TRUE(response_reader->Servable(base::TimeDelta::Max()));

  // Simulates updating the transfer size. This event will be queued in the
  // streaming URL loader and sent to the serving URL loader once bound.
  test_url_loader_factory()->SimulateTransferSizeUpdated(100);

  // Gets handler to serve prefetch from |reseponse_reader|. After this
  // |response_reader| is self owned, so |weak_response_reader| should be used
  // after this point.
  base::WeakPtr<PrefetchResponseReader> weak_response_reader =
      response_reader->GetWeakPtr();
  EXPECT_EQ(weak_response_reader->GetBodyTeeForTesting() != nullptr,
            IsReusable());
  PrefetchRequestHandler request_handler =
      weak_response_reader->CreateRequestHandler().first;
  EXPECT_EQ(weak_response_reader->Servable(base::TimeDelta::Max()),
            IsReusable());
  response_reader.reset();

  // Set up URLLoaderClient to "serve" the prefetch.
  std::unique_ptr<PrefetchTestURLLoaderClient> serving_url_loader_client =
      std::make_unique<PrefetchTestURLLoaderClient>();

  network::ResourceRequest serving_request;
  serving_request.url = kTestUrl;
  serving_request.method = "GET";

  std::move(request_handler)
      .Run(serving_request,
           serving_url_loader_client->BindURLloaderAndGetReceiver(),
           serving_url_loader_client->BindURLLoaderClientAndGetRemote());
  task_environment()->RunUntilIdle();

  // The serving URL loader should immediately get the queued events.
  EXPECT_EQ(serving_url_loader_client->total_transfer_size_diff(), 100);

  EXPECT_FALSE(serving_url_loader_client->completion_status());

  // Simulates another transfer size update. Since the serving URL loader is
  // bound, it should be immediately sent to it.
  test_url_loader_factory()->SimulateTransferSizeUpdated(200);
  task_environment()->RunUntilIdle();
  EXPECT_EQ(serving_url_loader_client->total_transfer_size_diff(), 300);

  // The rest of the data is received. This data should be directly streamed to
  // the serving URL loader.
  test_url_loader_factory()->SimulateReceiveData(kBodyContent);
  test_url_loader_factory()->SimulateResponseComplete(net::OK);
  on_complete.Run();

  // Streaming loader deletes itself asynchronously on prefetch completion.
  EXPECT_TRUE(streaming_loader);
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(streaming_loader);

  EXPECT_TRUE(serving_url_loader_client->body_finished());
  EXPECT_EQ(serving_url_loader_client->body_content(), kBodyContent);
  EXPECT_EQ(serving_url_loader_client->total_bytes_read(), kBodyContent.size());

  EXPECT_TRUE(serving_url_loader_client->completion_status());
  EXPECT_EQ(serving_url_loader_client->completion_status()->error_code,
            net::OK);
  EXPECT_EQ(serving_url_loader_client->received_redirects().size(), 0U);

  serving_url_loader_client->DisconnectMojoPipes();

  EXPECT_TRUE(weak_response_reader);
  task_environment()->RunUntilIdle();
  // Once the `PrefetchResponseReader` serves is finished (all prefetched data
  // served) and the serving mojo pipe is disconnected, it should delete
  // itself.
  EXPECT_FALSE(weak_response_reader);

  histogram_tester.ExpectUniqueSample(
      "PrefetchProxy.Prefetch.StreamingURLLoaderFinalStatus",
      PrefetchStreamingURLLoaderStatus::kSuccessfulServedBeforeCompletion, 1);
}

TEST_P(PrefetchStreamingURLLoaderTest, DoesNotTakeDevToolsObserver) {
  // These Mojo interfaces aren't actually hooked up to anything, but they
  // suffice to trigger the same serialization code as in production.
  mojo::PendingReceiver<network::mojom::URLLoaderFactory> url_loader_factory;
  mojo::Remote<network::mojom::URLLoaderFactory> url_loader_factory_remote(
      url_loader_factory.InitWithNewPipeAndPassRemote());
  mojo::PendingReceiver<network::mojom::DevToolsObserver> observer;

  network::ResourceRequest request;
  request.method = "GET";
  request.url = GURL("https://example.com");
  request.trusted_params.emplace().devtools_observer =
      observer.InitWithNewPipeAndPassRemote();

  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
              url_loader_factory_remote.get()),
          request,
          /*on_response_received=*/NotReachedTagForTests(),
          /*on_complete=*/NotReachedTagForTests(),
          /*on_receive_redirect=*/NotReachedTagForTests(),
          /*on_head_received=*/NotReachedTagForTests());

  EXPECT_TRUE(request.trusted_params->devtools_observer.is_valid());
}

TEST_P(PrefetchStreamingURLLoaderTest, StoreRequestCookiesInResponseReader) {
  const GURL kTestUrl = GURL("https://example.com");
  const GURL kRedirectUrl = GURL("https://redirect.com");
  const std::string kBodyContent = "example body";

  auto prefetch_request = std::make_unique<network::ResourceRequest>();
  prefetch_request->url = kTestUrl;
  prefetch_request->method = "GET";

  OnPrefetchReceiveRedirectTestFuture on_receive_redirect;
  base::RunLoop on_follow_redirect_loop;
  base::RunLoop on_response_received_loop;
  base::RunLoop on_head_received_loop;
  base::RunLoop on_complete;

  auto [redirect_response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          shared_test_url_loader_factory(), *prefetch_request,
          &on_response_received_loop, /*on_complete=*/NotReachedTagForTests(),
          &on_receive_redirect,
          /*on_head_received=*/NotReachedTagForTests());

  ASSERT_TRUE(test_url_loader_factory()->test_url_loader());
  test_url_loader_factory()->test_url_loader()->SetOnFollowRedirectClosure(
      on_follow_redirect_loop.QuitClosure());

  // Simulate a redirect hop with redirect `request_cookies`.
  test_url_loader_factory()->SimulateRedirect(
      kRedirectUrl, net::HTTP_PERMANENT_REDIRECT, {{"redirect_cookie", "1"}});
  auto [redirect_info, redirect_head] = on_receive_redirect.Take();

  ASSERT_TRUE(streaming_loader);
  streaming_loader->HandleRedirect(PrefetchRedirectStatus::kFollow,
                                   redirect_info, std::move(redirect_head),
                                   /*headers_update_params=*/{});
  on_follow_redirect_loop.Run();

  // Redirect `PrefetchResponseReader` should not retain `head_` or
  // `request_cookies`.
  EXPECT_FALSE(redirect_response_reader->GetHead());

  auto final_response_reader = base::MakeRefCounted<PrefetchResponseReader>(
      base::BindOnce([](base::RunLoop* on_head_received_loop,
                        bool is_success) { on_head_received_loop->Quit(); },
                     &on_head_received_loop),
      base::BindOnce(
          [](base::RunLoop* on_complete, bool is_success,
             const network::URLLoaderCompletionStatus& completion_status) {
            on_complete->Quit();
          },
          &on_complete),
      perfetto::Flow::ProcessScoped(0), IsReusable());
  ASSERT_TRUE(streaming_loader);
  streaming_loader->SetResponseReader(final_response_reader->GetWeakPtr());

  // Simulate receiving the final non-redirect response with final
  // `request_cookies`.
  const net::cookie_util::ParsedRequestCookies kExpectedCookies = {
      {"final_cookie", "2"}};
  test_url_loader_factory()->SimulateReceiveHead(
      net::HTTP_OK, kBodyContent.size(), kExpectedCookies);
  on_response_received_loop.Run();
  if (ShouldWaitForHeadReceived()) {
    on_head_received_loop.Run();
  }

  ASSERT_TRUE(final_response_reader->GetHead());
  EXPECT_EQ(final_response_reader->GetHead()->request_cookies,
            kExpectedCookies);

  test_url_loader_factory()->SimulateReceiveData(kBodyContent);
  test_url_loader_factory()->SimulateResponseComplete(net::OK);
  on_complete.Run();

  // Serve the redirect response and verify `request_cookies` is empty.
  base::WeakPtr<PrefetchResponseReader> weak_redirect_response_reader =
      redirect_response_reader->GetWeakPtr();
  PrefetchRequestHandler redirect_handler =
      weak_redirect_response_reader->CreateRequestHandler().first;
  redirect_response_reader.reset();

  auto redirect_url_loader_client =
      std::make_unique<PrefetchTestURLLoaderClient>();
  network::ResourceRequest serving_request;
  serving_request.url = kTestUrl;
  serving_request.method = "GET";

  ASSERT_TRUE(redirect_handler);
  std::move(redirect_handler)
      .Run(serving_request,
           redirect_url_loader_client->BindURLloaderAndGetReceiver(),
           redirect_url_loader_client->BindURLLoaderClientAndGetRemote());
  ASSERT_TRUE(base::test::RunUntil([&redirect_url_loader_client]() {
    return redirect_url_loader_client->received_redirects().size() == 1U;
  }));

  EXPECT_TRUE(redirect_url_loader_client->received_redirects()[0]
                  .second->request_cookies.empty());
  redirect_url_loader_client->DisconnectMojoPipes();

  // Serve the final response and verify `serving_url_loader_client` receives
  // `request_cookies`.
  base::WeakPtr<PrefetchResponseReader> weak_final_response_reader =
      final_response_reader->GetWeakPtr();
  PrefetchRequestHandler final_response_handler =
      weak_final_response_reader->CreateRequestHandler().first;
  final_response_reader.reset();

  auto serving_url_loader_client =
      std::make_unique<PrefetchTestURLLoaderClient>();
  ASSERT_TRUE(final_response_handler);
  std::move(final_response_handler)
      .Run(serving_request,
           serving_url_loader_client->BindURLloaderAndGetReceiver(),
           serving_url_loader_client->BindURLLoaderClientAndGetRemote());
  ASSERT_TRUE(base::test::RunUntil([&serving_url_loader_client]() {
    return serving_url_loader_client->completion_status().has_value();
  }));

  ASSERT_TRUE(serving_url_loader_client->head());
  EXPECT_EQ(serving_url_loader_client->head()->request_cookies,
            kExpectedCookies);
  serving_url_loader_client->DisconnectMojoPipes();
  ASSERT_TRUE(base::test::RunUntil(
      [&weak_final_response_reader]() { return !weak_final_response_reader; }));
}

class PrefetchResponseReaderTest : public ::testing::Test {
 protected:
  BrowserTaskEnvironment task_environment_;
};

// Verifies null ServiceWorker client drops cleanly when `!is_reusable`.
//
// Scenario:
//
// - Construct a `PrefetchResponseReader` with `is_reusable = false` and deliver
//   headers + body alongside a `ServiceWorkerMainResourceHandle` whose
//   `service_worker_client()` is `nullptr`.
// - Call `CreateRequestHandler()` and verify `sw_client` is `nullptr`,
//   `InvalidBody` UMA has 0 samples, and `Servable()` immediately flips to
//   `false` so `PrefetchURLLoaderInterceptor` can drop the handler cleanly.
TEST_F(
    PrefetchResponseReaderTest,
    BypassDataPipeTee_InvalidatedServiceWorkerClientBecomesNonServableWithoutInvalidBodyUma) {
  base::HistogramTester histogram_tester;

  bool head_determined = false;
  auto reader = base::MakeRefCounted<PrefetchResponseReader>(
      base::BindLambdaForTesting([&](bool is_successful) {
        EXPECT_TRUE(is_successful);
        head_determined = true;
      }),
      base::BindOnce([](bool, const network::URLLoaderCompletionStatus&) {}),
      perfetto::Flow::ProcessScoped(0),
      /*is_reusable=*/false);

  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(mojo::CreateDataPipe(1024, producer, consumer), MOJO_RESULT_OK);

  auto head = SuccessfulPrefetchResponseHeadForTesting();
  auto sw_handle_without_client =
      std::make_unique<ServiceWorkerMainResourceHandle>(
          /*context_wrapper=*/nullptr, base::DoNothing(),
          /*fetch_event_client_id=*/"");
  ASSERT_FALSE(sw_handle_without_client->service_worker_client());

  reader->OnReceiveResponse(/*status=*/std::nullopt, std::move(head),
                            std::move(consumer),
                            std::move(sw_handle_without_client));
  EXPECT_TRUE(head_determined);
  EXPECT_TRUE(reader->Servable(base::Minutes(5)));
  histogram_tester.ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchResponseReaderBypassedDataPipeTee", true, 1);

  auto [request_handler, sw_client] = reader->CreateRequestHandler();
  EXPECT_TRUE(request_handler);
  EXPECT_FALSE(sw_client);
  EXPECT_FALSE(reader->Servable(base::Minutes(5)));
  histogram_tester.ExpectTotalCount(
      "Preloading.Prefetch."
      "PrefetchResponseReaderCreateRequestHandlerInvalidBody",
      0);

  request_handler.Reset();
  producer.reset();
}

// Verifies a `!is_reusable` redirect hop allows overlapping clients.
//
// Scenario:
//
// - Construct a `PrefetchResponseReader` with `is_reusable = false` and handle
//   a followed redirect (`LoadState::kRedirectHandled`).
// - Call `CreateRequestHandler()` twice and bind both clients concurrently
//   while the first client is still connected in `serving_url_loader_clients_`.
// - Verify `BindAndStart()` does not crash and both clients receive the
//   redirect.
TEST_F(PrefetchResponseReaderTest,
       BypassDataPipeTee_RedirectHopAllowsOverlappingClients) {
  auto reader = base::MakeRefCounted<PrefetchResponseReader>(
      base::BindOnce([](bool) { NOTREACHED(); }),
      base::BindOnce([](bool, const network::URLLoaderCompletionStatus&) {
        NOTREACHED();
      }),
      perfetto::Flow::ProcessScoped(0),
      /*is_reusable=*/false);

  const GURL kInitialUrl("https://example.com/start");
  const GURL kRedirectUrl("https://example.com/final");
  net::RedirectInfo redirect_info;
  redirect_info.status_code = net::HTTP_FOUND;
  redirect_info.new_method = "GET";
  redirect_info.new_url = kRedirectUrl;
  auto redirect_head = network::CreateURLResponseHead(net::HTTP_FOUND);

  reader->HandleRedirect(PrefetchRedirectStatus::kFollow, redirect_info,
                         std::move(redirect_head));
  ASSERT_TRUE(reader->load_state() ==
              PrefetchResponseReader::LoadState::kRedirectHandled);

  auto [handler_1, sw_client_1] = reader->CreateRequestHandler();
  auto [handler_2, sw_client_2] = reader->CreateRequestHandler();
  ASSERT_TRUE(handler_1);
  ASSERT_TRUE(handler_2);
  EXPECT_FALSE(sw_client_1);
  EXPECT_FALSE(sw_client_2);

  network::ResourceRequest serving_request;
  serving_request.url = kInitialUrl;
  serving_request.method = "GET";

  PrefetchTestURLLoaderClient client_1;
  std::move(handler_1).Run(serving_request,
                           client_1.BindURLloaderAndGetReceiver(),
                           client_1.BindURLLoaderClientAndGetRemote());

  // Bind a second client while `client_1` is still connected in
  // `serving_url_loader_clients_`.
  PrefetchTestURLLoaderClient client_2;
  std::move(handler_2).Run(serving_request,
                           client_2.BindURLloaderAndGetReceiver(),
                           client_2.BindURLLoaderClientAndGetRemote());

  task_environment_.RunUntilIdle();

  ASSERT_EQ(client_1.received_redirects().size(), 1u);
  EXPECT_EQ(client_1.received_redirects()[0].first.new_url, kRedirectUrl);
  ASSERT_EQ(client_2.received_redirects().size(), 1u);
  EXPECT_EQ(client_2.received_redirects()[0].first.new_url, kRedirectUrl);

  client_1.DisconnectMojoPipes();
  client_2.DisconnectMojoPipes();
  task_environment_.RunUntilIdle();
}

// Verifies a second `CreateRequestHandler()` call returns empty when
// `!is_reusable`.
//
// Scenario:
//
// - Construct a `PrefetchResponseReader` with `is_reusable = false` and enter
//   `LoadState::kResponseReceived`.
// - Call `CreateRequestHandler()` once (succeeds, `Servable()` flips to
//   `false`) and a second time while still in `kResponseReceived` (returns
//   empty, `Servable()` stays `false`, `InvalidBody` UMA increments).
// - Complete the response (`OnComplete(net::OK)` -> `LoadState::kCompleted`)
//   and call `CreateRequestHandler()` again (returns empty, `Servable()` stays
//   `false`, `InvalidBody` UMA increments).
// - Repeat with a second reader that completes (`LoadState::kCompleted`) before
//   its first `CreateRequestHandler()` call, verifying the first call succeeds
//   and the second call returns empty while `Servable()` stays `false`.
TEST_F(PrefetchResponseReaderTest,
       BypassDataPipeTee_SecondCreateRequestHandlerReturnsEmpty) {
  // Case 1: Consumed in `kResponseReceived`, then retried in both
  // `kResponseReceived` and `kCompleted`.
  {
    base::HistogramTester histogram_tester;

    bool head_determined = false;
    bool completed = false;
    auto reader = base::MakeRefCounted<PrefetchResponseReader>(
        base::BindLambdaForTesting([&](bool is_successful) {
          EXPECT_TRUE(is_successful);
          head_determined = true;
        }),
        base::BindLambdaForTesting(
            [&](bool is_successful,
                const network::URLLoaderCompletionStatus& status) {
              EXPECT_TRUE(is_successful);
              EXPECT_EQ(status.error_code, net::OK);
              completed = true;
            }),
        perfetto::Flow::ProcessScoped(0),
        /*is_reusable=*/false);

    mojo::ScopedDataPipeProducerHandle producer;
    mojo::ScopedDataPipeConsumerHandle consumer;
    ASSERT_EQ(mojo::CreateDataPipe(1024, producer, consumer), MOJO_RESULT_OK);

    auto head = SuccessfulPrefetchResponseHeadForTesting();
    reader->OnReceiveResponse(/*status=*/std::nullopt, std::move(head),
                              std::move(consumer),
                              /*service_worker_handle=*/nullptr);
    EXPECT_TRUE(head_determined);
    ASSERT_TRUE(reader->load_state() ==
                PrefetchResponseReader::LoadState::kResponseReceived);
    EXPECT_TRUE(reader->Servable(base::Minutes(5)));

    auto [handler_1, sw_client_1] = reader->CreateRequestHandler();
    EXPECT_TRUE(handler_1);
    EXPECT_FALSE(sw_client_1);
    EXPECT_FALSE(reader->Servable(base::Minutes(5)));
    histogram_tester.ExpectTotalCount(
        "Preloading.Prefetch."
        "PrefetchResponseReaderCreateRequestHandlerInvalidBody",
        0);

    auto [handler_2, sw_client_2] = reader->CreateRequestHandler();
    EXPECT_FALSE(handler_2);
    EXPECT_FALSE(sw_client_2);
    EXPECT_FALSE(reader->Servable(base::Minutes(5)));
    histogram_tester.ExpectUniqueSample(
        "Preloading.Prefetch."
        "PrefetchResponseReaderCreateRequestHandlerInvalidBody",
        true, 1);

    reader->OnComplete(network::URLLoaderCompletionStatus(net::OK));
    EXPECT_TRUE(completed);
    ASSERT_TRUE(reader->load_state() ==
                PrefetchResponseReader::LoadState::kCompleted);
    EXPECT_FALSE(reader->Servable(base::Minutes(5)));

    auto [handler_3, sw_client_3] = reader->CreateRequestHandler();
    EXPECT_FALSE(handler_3);
    EXPECT_FALSE(sw_client_3);
    EXPECT_FALSE(reader->Servable(base::Minutes(5)));
    histogram_tester.ExpectUniqueSample(
        "Preloading.Prefetch."
        "PrefetchResponseReaderCreateRequestHandlerInvalidBody",
        true, 2);

    handler_1.Reset();
    producer.reset();
  }

  // Case 2: Completed (`kCompleted`) before the first `CreateRequestHandler()`,
  // then retried in `kCompleted`.
  {
    base::HistogramTester histogram_tester;

    bool head_determined = false;
    bool completed = false;
    auto reader = base::MakeRefCounted<PrefetchResponseReader>(
        base::BindLambdaForTesting([&](bool is_successful) {
          EXPECT_TRUE(is_successful);
          head_determined = true;
        }),
        base::BindLambdaForTesting(
            [&](bool is_successful,
                const network::URLLoaderCompletionStatus& status) {
              EXPECT_TRUE(is_successful);
              EXPECT_EQ(status.error_code, net::OK);
              completed = true;
            }),
        perfetto::Flow::ProcessScoped(0),
        /*is_reusable=*/false);

    mojo::ScopedDataPipeProducerHandle producer;
    mojo::ScopedDataPipeConsumerHandle consumer;
    ASSERT_EQ(mojo::CreateDataPipe(1024, producer, consumer), MOJO_RESULT_OK);

    auto head = SuccessfulPrefetchResponseHeadForTesting();
    reader->OnReceiveResponse(/*status=*/std::nullopt, std::move(head),
                              std::move(consumer),
                              /*service_worker_handle=*/nullptr);
    reader->OnComplete(network::URLLoaderCompletionStatus(net::OK));
    EXPECT_TRUE(head_determined);
    EXPECT_TRUE(completed);
    ASSERT_TRUE(reader->load_state() ==
                PrefetchResponseReader::LoadState::kCompleted);
    EXPECT_TRUE(reader->Servable(base::Minutes(5)));

    auto [handler_1, sw_client_1] = reader->CreateRequestHandler();
    EXPECT_TRUE(handler_1);
    EXPECT_FALSE(sw_client_1);
    EXPECT_FALSE(reader->Servable(base::Minutes(5)));
    histogram_tester.ExpectTotalCount(
        "Preloading.Prefetch."
        "PrefetchResponseReaderCreateRequestHandlerInvalidBody",
        0);

    auto [handler_2, sw_client_2] = reader->CreateRequestHandler();
    EXPECT_FALSE(handler_2);
    EXPECT_FALSE(sw_client_2);
    EXPECT_FALSE(reader->Servable(base::Minutes(5)));
    histogram_tester.ExpectUniqueSample(
        "Preloading.Prefetch."
        "PrefetchResponseReaderCreateRequestHandlerInvalidBody",
        true, 1);

    handler_1.Reset();
    producer.reset();
  }
}

// Returns whether `PrefetchStreamingURLLoader::OnReceiveResponse()` ran ahead
// of a default-priority UI task posted just before the response head arrived.
bool RunHeadPreemptsDefaultTaskTest(bool enable_navigation_response_queue) {
  base::test::ScopedFeatureList feature_list;
  if (enable_navigation_response_queue) {
    feature_list.InitWithFeatures(
        {features::kNavigationNetworkResponseQueue,
         features::kPrefetchResponseOnNavigationResponseQueue},
        {});
  } else {
    feature_list.InitAndDisableFeature(
        features::kPrefetchResponseOnNavigationResponseQueue);
  }

  BrowserTaskEnvironment task_environment;
  TestURLLoaderFactory test_url_loader_factory;
  auto shared_factory =
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory);

  const std::string kBodyContent = "example body";
  network::ResourceRequest prefetch_request;
  prefetch_request.url = GURL("https://example.com");
  prefetch_request.method = "GET";

  base::RunLoop on_response_received_loop;
  base::RunLoop on_complete_loop;
  auto [response_reader, streaming_loader] =
      CreateStreamingURLLoaderWithoutPrefetchContainerForTests(
          std::move(shared_factory), prefetch_request,
          &on_response_received_loop, &on_complete_loop,
          /*on_receive_redirect=*/NotReachedTagForTests(),
          /*on_head_received=*/nullptr);

  bool default_ui_task_ran = false;
  base::RunLoop default_ui_task_loop;
  GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(
                     [](bool* ran, base::OnceClosure quit) {
                       *ran = true;
                       std::move(quit).Run();
                     },
                     &default_ui_task_ran, default_ui_task_loop.QuitClosure()));
  test_url_loader_factory.SimulateReceiveHead(net::HTTP_OK,
                                              kBodyContent.size());
  on_response_received_loop.Run();
  bool head_preempted_default_task = !default_ui_task_ran;

  default_ui_task_loop.Run();
  EXPECT_TRUE(default_ui_task_ran);

  test_url_loader_factory.SimulateReceiveData(kBodyContent);
  test_url_loader_factory.SimulateResponseComplete(net::OK);
  on_complete_loop.Run();
  EXPECT_TRUE(base::test::RunUntil([&]() { return !streaming_loader; }));
  return head_preempted_default_task;
}

// Without the feature, prefetch response callbacks run on the default UI queue
// and follow an earlier default-priority task in FIFO order.
TEST(PrefetchStreamingURLLoaderQueuePriorityTest,
     HeadFollowsDefaultQueueTaskWhenDisabled) {
  EXPECT_FALSE(RunHeadPreemptsDefaultTaskTest(
      /*enable_navigation_response_queue=*/false));
}

// With the feature, prefetch response callbacks run on the navigation-response
// UI queue and preempt an earlier default-priority UI task.
TEST(PrefetchStreamingURLLoaderQueuePriorityTest,
     HeadPreemptsDefaultQueueTaskWhenEnabled) {
  EXPECT_TRUE(RunHeadPreemptsDefaultTaskTest(
      /*enable_navigation_response_queue=*/true));
}

}  // namespace
}  // namespace content
