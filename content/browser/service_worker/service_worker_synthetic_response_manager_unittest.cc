// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/service_worker/service_worker_synthetic_response_manager.h"

#include <memory>
#include <string>
#include <tuple>
#include <utility>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/services/storage/public/mojom/service_worker_database.mojom.h"
#include "components/services/storage/public/mojom/service_worker_storage_control.mojom.h"
#include "content/browser/service_worker/embedded_worker_test_helper.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_fetch_dispatcher.h"
#include "content/browser/service_worker/service_worker_registration.h"
#include "content/browser/service_worker/service_worker_registry.h"
#include "content/browser/service_worker/service_worker_test_utils.h"
#include "content/browser/service_worker/service_worker_version.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_utils.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/system/data_pipe_utils.h"
#include "net/base/net_errors.h"
#include "net/cookies/cookie_util.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "net/ssl/ssl_info.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/parsed_headers.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/parsed_headers.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/service_worker/service_worker_status_code.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_response.mojom.h"
#include "third_party/blink/public/mojom/script/script_type.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_fetch_response_callback.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_registration_options.mojom.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_stream_handle.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

class MockServiceWorkerStreamCallback
    : public blink::mojom::ServiceWorkerStreamCallback {
 public:
  MockServiceWorkerStreamCallback() = default;
  ~MockServiceWorkerStreamCallback() override = default;

  void OnCompleted() override {
    is_aborted_ = false;
    run_loop_.Quit();
  }

  void OnAborted() override {
    is_aborted_ = true;
    run_loop_.Quit();
  }

  void Wait() { run_loop_.Run(); }

  mojo::PendingRemote<blink::mojom::ServiceWorkerStreamCallback>
  GetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void Bind(mojo::PendingReceiver<blink::mojom::ServiceWorkerStreamCallback>
                receiver) {
    receiver_.Bind(std::move(receiver));
  }

  bool is_aborted() const { return is_aborted_; }

 private:
  base::RunLoop run_loop_;
  mojo::Receiver<blink::mojom::ServiceWorkerStreamCallback> receiver_{this};
  bool is_aborted_ = false;
};

class AllowAllSyntheticResponseBrowserClient : public TestContentBrowserClient {
 public:
  bool IsServiceWorkerSyntheticResponseAllowed(BrowserContext* browser_context,
                                               const GURL& url) override {
    return true;
  }
};

class ServiceWorkerSyntheticResponseManagerTest : public testing::Test {
 public:
  // Receives the arguments of
  // `ServiceWorkerSyntheticResponseManager::FetchCallback`.
  using FetchFuture =
      base::test::TestFuture<blink::ServiceWorkerStatusCode,
                             ServiceWorkerFetchDispatcher::FetchEventResult,
                             blink::mojom::FetchAPIResponsePtr,
                             blink::mojom::ServiceWorkerStreamHandlePtr,
                             blink::mojom::ServiceWorkerFetchEventTimingPtr,
                             blink::mojom::ServiceWorkerFetchHandlerErrorsPtr,
                             scoped_refptr<ServiceWorkerVersion>>;
  // Receives the header parse request that a manager sends to the network
  // service when it runs out of process.
  using ParseHeadersReply =
      base::OnceCallback<void(network::mojom::ParsedHeadersPtr)>;
  using ParseHeadersFuture =
      base::test::TestFuture<GURL,
                             scoped_refptr<net::HttpResponseHeaders>,
                             ParseHeadersReply>;

  ServiceWorkerSyntheticResponseManagerTest()
      : task_environment_(BrowserTaskEnvironment::IO_MAINLOOP,
                          base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    helper_ = std::make_unique<EmbeddedWorkerTestHelper>(base::FilePath());
    // Create a ServiceWorkerVersion.
    scoped_refptr<ServiceWorkerRegistration> registration =
        CreateNewServiceWorkerRegistration(
            helper_->context()->registry(),
            blink::mojom::ServiceWorkerRegistrationOptions(
                GURL("https://example.com/scope"),
                blink::mojom::ScriptType::kClassic,
                blink::mojom::ServiceWorkerUpdateViaCache::kImports),
            blink::StorageKey::CreateFirstParty(
                url::Origin::Create(GURL("https://example.com/scope"))));
    version_ = CreateNewServiceWorkerVersion(
        helper_->context()->registry(), registration.get(),
        GURL("https://example.com/script.js"),
        blink::mojom::ScriptType::kClassic);
  }

  void TearDown() override {
    version_ = nullptr;
    helper_.reset();
  }

  void InitializeWriteBufferManager(
      ServiceWorkerSyntheticResponseManager* manager) {
    manager->write_buffer_manager_.emplace();
  }

  void CloseConsumerHandle(ServiceWorkerSyntheticResponseManager* manager) {
    mojo::ScopedDataPipeConsumerHandle consumer =
        manager->write_buffer_manager_->ReleaseConsumerHandle();
    consumer.reset();
  }

  void SetStreamCallback(
      ServiceWorkerSyntheticResponseManager* manager,
      mojo::PendingRemote<blink::mojom::ServiceWorkerStreamCallback> callback) {
    manager->stream_callback_.Bind(std::move(callback));
  }

  void CallNotifyReloading(ServiceWorkerSyntheticResponseManager* manager) {
    manager->NotifyReloading(
        manager->write_buffer_manager_->ReleaseProducerHandle());
  }

  void CallMaybeSetResponseHead(
      ServiceWorkerSyntheticResponseManager* manager,
      const network::mojom::URLResponseHead& response_head) {
    manager->MaybeSetResponseHead(response_head);
  }

  void CallOnReceiveResponse(ServiceWorkerSyntheticResponseManager* manager,
                             network::mojom::URLResponseHeadPtr response_head,
                             mojo::ScopedDataPipeConsumerHandle body = {}) {
    manager->OnReceiveResponse(std::move(response_head), std::move(body));
  }

  void CallOnReceiveRedirect(ServiceWorkerSyntheticResponseManager* manager) {
    manager->OnReceiveRedirect(net::RedirectInfo(),
                               network::mojom::URLResponseHead::New());
  }

  void CallOnComplete(ServiceWorkerSyntheticResponseManager* manager,
                      const network::URLLoaderCompletionStatus& status) {
    manager->OnComplete(status);
  }

  void SetCompleteCallback(
      ServiceWorkerSyntheticResponseManager* manager,
      ServiceWorkerSyntheticResponseManager::OnCompleteCallback callback) {
    manager->complete_callback_ = std::move(callback);
  }

  bool IsStreamCallbackBound(ServiceWorkerSyntheticResponseManager* manager) {
    return manager->stream_callback_.is_bound();
  }

  void SetRequestUrl(ServiceWorkerSyntheticResponseManager* manager,
                     const GURL& url) {
    manager->request_url_ = url;
  }

  // Makes `manager` send its header parse requests to `parse_future`, which
  // stands in for an out-of-process network service. Unit tests always run the
  // network service in process.
  void InterceptParseHeaders(ServiceWorkerSyntheticResponseManager* manager,
                             ParseHeadersFuture& parse_future) {
    manager->parse_headers_for_testing_ = parse_future.GetRepeatingCallback<
        const GURL&, scoped_refptr<net::HttpResponseHeaders>,
        ParseHeadersReply>();
  }

  // Starts a synthetic response that waits for the reply to the header parse
  // request in `parse_future`. The stored head has no `parsed_headers`, as
  // after being restored from storage.
  std::unique_ptr<ServiceWorkerSyntheticResponseManager>
  StartSyntheticResponseWaitingForParsedHeaders(
      ParseHeadersFuture& parse_future,
      FetchFuture& fetch_future) {
    version_->SetResponseHeadForSyntheticResponse(
        MakeResponseHead("default-src 'self'"));
    auto manager =
        std::make_unique<ServiceWorkerSyntheticResponseManager>(version_);
    SetRequestUrl(manager.get(), GURL("https://example.com/scope/page"));
    InterceptParseHeaders(manager.get(), parse_future);
    EXPECT_TRUE(
        manager->MaybeStartSyntheticResponse(fetch_future.GetCallback()));
    EXPECT_TRUE(parse_future.IsReady());
    EXPECT_FALSE(fetch_future.IsReady());
    return manager;
  }

  // Replies to the request in `parse_future` as the network service would.
  static void ReplyToParseHeaders(ParseHeadersFuture& parse_future) {
    auto [url, headers, reply] = parse_future.Take();
    std::move(reply).Run(network::PopulateParsedHeaders(headers.get(), url));
  }

  // Precondition: `ContentBrowserClient` must allow synthetic responses for
  // `client_url`.
  scoped_refptr<ServiceWorkerRegistration> FindSyntheticRegistration(
      ServiceWorkerContextCore* context,
      const GURL& client_url,
      const blink::StorageKey& key) {
    base::test::TestFuture<blink::ServiceWorkerStatusCode,
                           scoped_refptr<ServiceWorkerRegistration>>
        future;
    context->registry().FindRegistrationForClientUrl(
        ServiceWorkerRegistry::Purpose::kNotForNavigation, client_url, key,
        future.GetCallback());
    EXPECT_EQ(future.Get<0>(), blink::ServiceWorkerStatusCode::kOk);
    return std::get<1>(future.Take());
  }

  network::mojom::URLResponseHeadPtr GetPersistedResponseHead(
      ServiceWorkerContextCore* context,
      const blink::StorageKey& key,
      const GURL& scope) {
    base::test::TestFuture<
        storage::mojom::ServiceWorkerDatabaseStatus,
        storage::mojom::ServiceWorkerSyntheticResponseEntryPtr>
        future;
    context->registry().GetRemoteStorageControl()->GetSyntheticResponseEntry(
        key, future.GetCallback());
    storage::mojom::ServiceWorkerSyntheticResponseEntryPtr entry =
        std::get<1>(future.Take());
    if (!entry || entry->scope != scope) {
      return nullptr;
    }
    return std::move(entry->response_head);
  }

  static network::mojom::URLResponseHeadPtr MakeResponseHeadWithCert() {
    network::mojom::URLResponseHeadPtr response_head =
        MakeResponseHead("default-src 'self'");
    net::SSLInfo ssl_info;
    ssl_info.cert =
        net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
    response_head->ssl_info = ssl_info;
    return response_head;
  }

  void CapturePersistedHeader(ServiceWorkerContextCore* context,
                              const GURL& client_url,
                              const blink::StorageKey& key) {
    scoped_refptr<ServiceWorkerRegistration> registration =
        FindSyntheticRegistration(context, client_url, key);
    ASSERT_TRUE(registration);
    ServiceWorkerSyntheticResponseManager manager(
        registration->active_version());
    CallMaybeSetResponseHead(&manager, *MakeResponseHeadWithCert());
    ASSERT_TRUE(
        registration->active_version()->GetResponseHeadForSyntheticResponse());
    context->registry().GetRemoteStorageControl().FlushForTesting();
  }

  static network::mojom::URLResponseHeadPtr MakeResponseHead(
      std::string_view csp) {
    auto response_head = network::mojom::URLResponseHead::New();
    response_head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
        net::HttpUtil::AssembleRawHeaders(
            base::StrCat({"HTTP/1.1 200 OK\r\n"
                          "Content-Type: text/html\r\n"
                          "Service-Worker-Synthetic-Response: ?1\r\n"
                          "Set-Cookie: sid=secret; Secure; HttpOnly\r\n"
                          "Content-Security-Policy: ",
                          csp, "\r\n\r\n"})));
    return response_head;
  }

 protected:
  BrowserTaskEnvironment task_environment_;
  std::unique_ptr<EmbeddedWorkerTestHelper> helper_;
  scoped_refptr<ServiceWorkerVersion> version_;
};

TEST_F(ServiceWorkerSyntheticResponseManagerTest, Status) {
  // Set a response head without headers (simulating the crash condition).
  // Verify status is kNotReady.
  auto response_head = network::mojom::URLResponseHead::New();
  ASSERT_FALSE(response_head->headers);
  version_->SetResponseHeadForSyntheticResponse(std::move(response_head));
  ServiceWorkerSyntheticResponseManager manager(version_);
  EXPECT_EQ(manager.Status(), ServiceWorkerSyntheticResponseManager::
                                  SyntheticResponseStatus::kNotReady);

  // Update the response head with valid headers, and verify status is still
  // kNotReady, since the manager determines the status at the construction.
  auto valid_head = network::mojom::URLResponseHead::New();
  valid_head->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK\n\n");
  version_->SetResponseHeadForSyntheticResponse(std::move(valid_head));
  EXPECT_EQ(manager.Status(), ServiceWorkerSyntheticResponseManager::
                                  SyntheticResponseStatus::kNotReady);

  // Create a new manager, and verify the status is kReady, since the version
  // has a valid response head.
  ServiceWorkerSyntheticResponseManager manager_with_ready_status(version_);
  EXPECT_EQ(
      manager_with_ready_status.Status(),
      ServiceWorkerSyntheticResponseManager::SyntheticResponseStatus::kReady);
}

TEST_F(ServiceWorkerSyntheticResponseManagerTest, NotifyReloading_PipeClosed) {
  base::HistogramTester histogram_tester;

  // Set a valid response head.
  auto valid_head = network::mojom::URLResponseHead::New();
  valid_head->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK\n\n");
  version_->SetResponseHeadForSyntheticResponse(std::move(valid_head));
  ServiceWorkerSyntheticResponseManager manager(version_);

  // Initialize the write buffer manager (which creates a data pipe).
  InitializeWriteBufferManager(&manager);

  // Close the consumer end of the pipe to simulate a cancelled navigation.
  CloseConsumerHandle(&manager);

  // Set up the stream callback.
  auto stream_callback = std::make_unique<MockServiceWorkerStreamCallback>();
  SetStreamCallback(&manager, stream_callback->GetRemote());

  // Call NotifyReloading. This should detect the closed pipe and call OnAborted.
  CallNotifyReloading(&manager);

  stream_callback->Wait();
  EXPECT_TRUE(stream_callback->is_aborted());

  // Verify that the write failure was recorded in UMA.
  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.SyntheticResponse.WriteFallbackBodyResult",
      MOJO_RESULT_FAILED_PRECONDITION, 1);
}

TEST_F(ServiceWorkerSyntheticResponseManagerTest, MaybeSetResponseHead) {
  ServiceWorkerSyntheticResponseManager manager(version_);

  // 1. Successful response with BOTH opt-in and CSP headers -> header is
  // stored.
  auto head_with_both = network::mojom::URLResponseHead::New();
  head_with_both->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  head_with_both->headers->AddHeader("Service-Worker-Synthetic-Response", "?1");
  head_with_both->headers->AddHeader("Content-Security-Policy",
                                     "default-src 'none'");
  CallMaybeSetResponseHead(&manager, *head_with_both);
  EXPECT_TRUE(version_->GetResponseHeadForSyntheticResponse());
  version_->ResetResponseHeadForSyntheticResponse();

  // 2. Successful response with ONLY opt-in header -> header is NOT stored.
  auto head_with_opt_in = network::mojom::URLResponseHead::New();
  head_with_opt_in->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  head_with_opt_in->headers->AddHeader("Service-Worker-Synthetic-Response",
                                       "?1");
  CallMaybeSetResponseHead(&manager, *head_with_opt_in);
  EXPECT_FALSE(version_->GetResponseHeadForSyntheticResponse());

  // 3. Successful response with ONLY CSP header -> header is NOT stored.
  auto head_with_csp = network::mojom::URLResponseHead::New();
  head_with_csp->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  head_with_csp->headers->AddHeader("Content-Security-Policy",
                                    "default-src 'none'");
  CallMaybeSetResponseHead(&manager, *head_with_csp);
  EXPECT_FALSE(version_->GetResponseHeadForSyntheticResponse());

  // 4. Successful response with NO headers -> header is NOT stored.
  auto head_with_no_headers = network::mojom::URLResponseHead::New();
  head_with_no_headers->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  CallMaybeSetResponseHead(&manager, *head_with_no_headers);
  EXPECT_FALSE(version_->GetResponseHeadForSyntheticResponse());
}

TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       MaybeStartSyntheticResponse_TimingAllowPassed) {
  for (bool expected_timing_allow_passed : {false, true}) {
    auto valid_head = network::mojom::URLResponseHead::New();
    valid_head->headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK\n\n");
    valid_head->headers->AddHeader("Service-Worker-Synthetic-Response", "?1");
    valid_head->headers->AddHeader("Content-Security-Policy",
                                   "default-src 'none'");
    valid_head->timing_allow_passed = expected_timing_allow_passed;
    version_->SetResponseHeadForSyntheticResponse(std::move(valid_head));

    ServiceWorkerSyntheticResponseManager manager(version_);

    blink::mojom::FetchAPIResponsePtr received_response;
    EXPECT_TRUE(manager.MaybeStartSyntheticResponse(base::BindLambdaForTesting(
        [&](blink::ServiceWorkerStatusCode status,
            ServiceWorkerFetchDispatcher::FetchEventResult result,
            blink::mojom::FetchAPIResponsePtr response,
            blink::mojom::ServiceWorkerStreamHandlePtr body_as_stream,
            blink::mojom::ServiceWorkerFetchEventTimingPtr timing,
            blink::mojom::ServiceWorkerFetchHandlerErrorsPtr errors,
            scoped_refptr<ServiceWorkerVersion> version) {
          received_response = std::move(response);
        })));
    ASSERT_TRUE(received_response);
    EXPECT_EQ(expected_timing_allow_passed,
              received_response->timing_allow_passed);
  }
}

TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       MaybeStartSyntheticResponse_ResponseSourceIsNetwork) {
  auto valid_head = network::mojom::URLResponseHead::New();
  valid_head->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  valid_head->headers->AddHeader("Service-Worker-Synthetic-Response", "?1");
  valid_head->headers->AddHeader("Content-Security-Policy",
                                 "default-src 'none'");
  version_->SetResponseHeadForSyntheticResponse(std::move(valid_head));

  ServiceWorkerSyntheticResponseManager manager(version_);
  ASSERT_EQ(
      manager.Status(),
      ServiceWorkerSyntheticResponseManager::SyntheticResponseStatus::kReady);

  blink::mojom::FetchAPIResponsePtr received_response;
  bool started = manager.MaybeStartSyntheticResponse(base::BindOnce(
      [](blink::mojom::FetchAPIResponsePtr* out_response,
         blink::ServiceWorkerStatusCode status,
         ServiceWorkerFetchDispatcher::FetchEventResult fetch_result,
         blink::mojom::FetchAPIResponsePtr response,
         blink::mojom::ServiceWorkerStreamHandlePtr body_as_stream,
         blink::mojom::ServiceWorkerFetchEventTimingPtr timing,
         blink::mojom::ServiceWorkerFetchHandlerErrorsPtr errors,
         scoped_refptr<ServiceWorkerVersion> version) {
        *out_response = std::move(response);
      },
      &received_response));
  EXPECT_TRUE(started);
  ASSERT_TRUE(received_response);
  EXPECT_EQ(received_response->response_source,
            network::mojom::FetchResponseSource::kNetwork);
}

// A stored head without `parsed_headers`, such as one restored from storage,
// is parsed before the synthetic response is dispatched, because
// `URLLoaderThrottle`s read `parsed_headers` from the dispatched response.
TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       MaybeStartSyntheticResponse_ParsesStoredHeaders) {
  version_->SetResponseHeadForSyntheticResponse(
      MakeResponseHead("default-src 'self'"));
  ASSERT_FALSE(version_->GetResponseHeadForSyntheticResponse()->parsed_headers);
  ServiceWorkerSyntheticResponseManager manager(version_);
  SetRequestUrl(&manager, GURL("https://example.com/scope/page"));

  FetchFuture future;
  ASSERT_TRUE(manager.MaybeStartSyntheticResponse(future.GetCallback()));
  ASSERT_TRUE(future.IsReady());
  const blink::mojom::FetchAPIResponsePtr& response =
      future.Get<blink::mojom::FetchAPIResponsePtr>();
  ASSERT_TRUE(response->parsed_headers);
  EXPECT_FALSE(response->parsed_headers->content_security_policy.empty());
  // The version keeps the result for later navigations.
  EXPECT_TRUE(version_->GetResponseHeadForSyntheticResponse()->parsed_headers);
}

// When the network service runs out of process, the synthetic response is
// dispatched only after the network service has parsed the stored headers.
TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       MaybeStartSyntheticResponse_WaitsForParsedHeaders) {
  base::HistogramTester histogram_tester;
  ParseHeadersFuture parse_future;
  FetchFuture fetch_future;
  std::unique_ptr<ServiceWorkerSyntheticResponseManager> manager =
      StartSyntheticResponseWaitingForParsedHeaders(parse_future, fetch_future);
  // Relative URLs in the headers resolve against the request URL.
  EXPECT_EQ(parse_future.Get<GURL>(), GURL("https://example.com/scope/page"));
  EXPECT_EQ(parse_future.Get<scoped_refptr<net::HttpResponseHeaders>>(),
            version_->GetResponseHeadForSyntheticResponse()->headers);

  task_environment_.FastForwardBy(base::Milliseconds(5));
  EXPECT_FALSE(fetch_future.IsReady());
  ReplyToParseHeaders(parse_future);
  ASSERT_TRUE(fetch_future.IsReady());
  const blink::mojom::FetchAPIResponsePtr& response =
      fetch_future.Get<blink::mojom::FetchAPIResponsePtr>();
  ASSERT_TRUE(response->parsed_headers);
  EXPECT_FALSE(response->parsed_headers->content_security_policy.empty());
  // `base::UmaHistogramMicrosecondsTimes()` drops samples on clients with a
  // low-resolution clock.
  if (base::TimeTicks::IsHighResolution()) {
    histogram_tester.ExpectUniqueSample(
        "ServiceWorker.SyntheticResponse.ParseHeadersRoundTripTime",
        base::Milliseconds(5).InMicroseconds(), 1);
  }

  // The version keeps the result, so the next synthetic response neither asks
  // the network service nor waits.
  EXPECT_TRUE(version_->GetResponseHeadForSyntheticResponse()->parsed_headers);
  ServiceWorkerSyntheticResponseManager next_manager(version_);
  InterceptParseHeaders(&next_manager, parse_future);
  FetchFuture next_fetch_future;
  EXPECT_TRUE(next_manager.MaybeStartSyntheticResponse(
      next_fetch_future.GetCallback()));
  EXPECT_TRUE(next_fetch_future.IsReady());
  EXPECT_FALSE(parse_future.IsReady());
}

// The network request can complete while the synthetic response waits for the
// parsed headers. The client cannot complete before it has the response, so
// the completion is held back until the response is dispatched.
TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       CompletionWhileWaitingForParsedHeaders) {
  for (int error_code : {net::OK, net::ERR_FAILED}) {
    SCOPED_TRACE(error_code);
    ParseHeadersFuture parse_future;
    FetchFuture fetch_future;
    std::unique_ptr<ServiceWorkerSyntheticResponseManager> manager =
        StartSyntheticResponseWaitingForParsedHeaders(parse_future,
                                                      fetch_future);
    base::test::TestFuture<network::URLLoaderCompletionStatus> complete_future;
    SetCompleteCallback(
        manager.get(),
        base::BindLambdaForTesting(
            [&](const network::URLLoaderCompletionStatus& status) {
              EXPECT_TRUE(fetch_future.IsReady());
              complete_future.SetValue(status);
            }));

    CallOnComplete(manager.get(),
                   network::URLLoaderCompletionStatus(error_code));
    EXPECT_FALSE(complete_future.IsReady());
    ReplyToParseHeaders(parse_future);
    ASSERT_TRUE(complete_future.IsReady());
    EXPECT_EQ(complete_future.Get().error_code, error_code);
  }
}

// A redirect received while the synthetic response waits for the parsed headers
// is handled like one received after the dispatch: the client is told to
// reload instead of being sent a redirect after a response.
TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       RedirectWhileWaitingForParsedHeaders) {
  // Default parameters, so that the browser process handles the redirect.
  base::test::ScopedFeatureList feature_list(
      blink::features::kServiceWorkerSyntheticResponse);
  base::HistogramTester histogram_tester;
  ParseHeadersFuture parse_future;
  FetchFuture fetch_future;
  std::unique_ptr<ServiceWorkerSyntheticResponseManager> manager =
      StartSyntheticResponseWaitingForParsedHeaders(parse_future, fetch_future);

  CallOnReceiveRedirect(manager.get());
  histogram_tester.ExpectUniqueSample(
      "ServiceWorker.SyntheticResponse.ReloadReason", /*kRedirect*/ 2, 1);
  EXPECT_FALSE(version_->GetResponseHeadForSyntheticResponse());

  ReplyToParseHeaders(parse_future);
  ASSERT_TRUE(fetch_future.IsReady());
  blink::mojom::ServiceWorkerStreamHandlePtr stream_handle =
      std::get<blink::mojom::ServiceWorkerStreamHandlePtr>(fetch_future.Take());
  std::string reload_body;
  EXPECT_TRUE(mojo::BlockingCopyToString(std::move(stream_handle->stream),
                                         &reload_body));
  EXPECT_FALSE(reload_body.empty());
}

// The network response and its body can arrive in full while the synthetic
// response waits for the parsed headers. The stream completion reported before
// the client holds the stream callback must still reach it.
TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       NetworkResponseWhileWaitingForParsedHeaders) {
  // Default parameters, so that the browser process transfers the body.
  base::test::ScopedFeatureList feature_list(
      blink::features::kServiceWorkerSyntheticResponse);
  ParseHeadersFuture parse_future;
  FetchFuture fetch_future;
  std::unique_ptr<ServiceWorkerSyntheticResponseManager> manager =
      StartSyntheticResponseWaitingForParsedHeaders(parse_future, fetch_future);

  mojo::ScopedDataPipeProducerHandle body_producer;
  mojo::ScopedDataPipeConsumerHandle body_consumer;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(nullptr, body_producer, body_consumer));
  ASSERT_TRUE(mojo::BlockingCopyFromString("body", body_producer));
  body_producer.reset();
  CallOnReceiveResponse(manager.get(), MakeResponseHead("default-src 'self'"),
                        std::move(body_consumer));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !IsStreamCallbackBound(manager.get()); }));

  ReplyToParseHeaders(parse_future);
  ASSERT_TRUE(fetch_future.IsReady());
  blink::mojom::ServiceWorkerStreamHandlePtr stream_handle =
      std::get<blink::mojom::ServiceWorkerStreamHandlePtr>(fetch_future.Take());
  std::string body;
  EXPECT_TRUE(
      mojo::BlockingCopyToString(std::move(stream_handle->stream), &body));
  EXPECT_EQ(body, "body");
  MockServiceWorkerStreamCallback stream_callback;
  stream_callback.Bind(std::move(stream_handle->callback_receiver));
  stream_callback.Wait();
  EXPECT_FALSE(stream_callback.is_aborted());
}

// If the network service never replies (e.g. it crashed), the request fails
// instead of waiting forever or committing a response without
// `parsed_headers`.
TEST_F(ServiceWorkerSyntheticResponseManagerTest, ParseHeadersReplyDropped) {
  base::HistogramTester histogram_tester;
  ParseHeadersFuture parse_future;
  FetchFuture fetch_future;
  std::unique_ptr<ServiceWorkerSyntheticResponseManager> manager =
      StartSyntheticResponseWaitingForParsedHeaders(parse_future, fetch_future);

  // Mojo destroys the reply callback without running it when the remote
  // disconnects.
  std::ignore = parse_future.Take();
  ASSERT_TRUE(fetch_future.IsReady());
  EXPECT_EQ(fetch_future.Get<blink::mojom::FetchAPIResponsePtr>()->status_code,
            0);
  EXPECT_FALSE(version_->GetResponseHeadForSyntheticResponse()->parsed_headers);
  histogram_tester.ExpectTotalCount(
      "ServiceWorker.SyntheticResponse.ParseHeadersRoundTripTime", 0);
}

// The loader can destroy the manager (e.g. the navigation is cancelled) while
// the synthetic response waits for the parsed headers.
TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       DestroyedWhileWaitingForParsedHeaders) {
  ParseHeadersFuture parse_future;
  FetchFuture fetch_future;
  std::unique_ptr<ServiceWorkerSyntheticResponseManager> manager =
      StartSyntheticResponseWaitingForParsedHeaders(parse_future, fetch_future);

  manager.reset();
  ReplyToParseHeaders(parse_future);
  EXPECT_FALSE(fetch_future.IsReady());
}

// Another navigation can reset or replace the version's stored head while the
// synthetic response waits. The parsed headers belong to the old head and must
// not be attached to the new state.
TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       StoredHeadChangedWhileWaitingForParsedHeaders) {
  for (bool replace : {false, true}) {
    SCOPED_TRACE(replace);
    ParseHeadersFuture parse_future;
    FetchFuture fetch_future;
    std::unique_ptr<ServiceWorkerSyntheticResponseManager> manager =
        StartSyntheticResponseWaitingForParsedHeaders(parse_future,
                                                      fetch_future);

    if (replace) {
      version_->SetResponseHeadForSyntheticResponse(
          MakeResponseHead("default-src 'none'"));
    } else {
      version_->ResetResponseHeadForSyntheticResponse();
    }
    ReplyToParseHeaders(parse_future);
    ASSERT_TRUE(fetch_future.IsReady());
    EXPECT_TRUE(
        fetch_future.Get<blink::mojom::FetchAPIResponsePtr>()->parsed_headers);
    const network::mojom::URLResponseHeadPtr& stored_head =
        version_->GetResponseHeadForSyntheticResponse();
    EXPECT_EQ(!!stored_head, replace);
    EXPECT_FALSE(stored_head && stored_head->parsed_headers);
  }
}

// In NetworkService mode, a response without headers drops the stored head
// instead of crashing.
TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       NullHeadersResetStoredHeadInNetworkServiceMode) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{blink::features::kServiceWorkerSyntheticResponse,
        {{blink::features::kServiceWorkerSyntheticResponseOffMainThread.name,
          "network_service"}}},
       {network::features::kURLLoaderUseProvidedResponseBodyStream, {}}},
      {});
  version_->SetResponseHeadForSyntheticResponse(
      MakeResponseHead("default-src 'self'"));
  ServiceWorkerSyntheticResponseManager manager(version_);

  CallOnReceiveResponse(&manager, network::mojom::URLResponseHead::New());
  EXPECT_FALSE(version_->GetResponseHeadForSyntheticResponse());
}

// Verifies that on a header mismatch during `OnReceiveResponse`, the stored
// header remains cleared when `refresh_header_on_mismatch` is disabled, is
// immediately updated when enabled and the new response still opts in, and
// stays cleared when the new response drops opt-in.
TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       HeaderMismatchRefreshesStoredHeaderWhenEnabled) {
  auto make_head = [](std::string_view csp, bool opt_in) {
    auto head = network::mojom::URLResponseHead::New();
    head->headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
    if (opt_in) {
      head->headers->AddHeader("Service-Worker-Synthetic-Response", "?1");
    }
    head->headers->AddHeader("Content-Security-Policy", csp);
    return head;
  };

  auto run_mismatch = [&](network::mojom::URLResponseHeadPtr network_head) {
    ServiceWorkerSyntheticResponseManager manager(version_);
    InitializeWriteBufferManager(&manager);
    auto stream_callback = std::make_unique<MockServiceWorkerStreamCallback>();
    SetStreamCallback(&manager, stream_callback->GetRemote());
    CallOnReceiveResponse(&manager, std::move(network_head));
    stream_callback->Wait();
  };

  // 1. Default parameter (`refresh_header_on_mismatch` = false) drops the
  // stored header even if the mismatched response still opts in. Scope
  // `kServiceWorkerSyntheticResponse` with default parameters so the
  // `off_main_thread=network_service` testing config override does not bypass
  // browser-side mismatch handling.
  {
    base::test::ScopedFeatureList default_feature_list(
        blink::features::kServiceWorkerSyntheticResponse);
    version_->SetResponseHeadForSyntheticResponse(
        make_head("default-src 'none'", /*opt_in=*/true));
    run_mismatch(make_head("default-src 'self'", /*opt_in=*/true));
    EXPECT_FALSE(version_->GetResponseHeadForSyntheticResponse());
  }

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kServiceWorkerSyntheticResponse,
      {{blink::features::kServiceWorkerSyntheticResponseRefreshHeaderOnMismatch
            .name,
        "true"}});

  // 2. When enabled, a mismatched response that still opts in replaces the
  // stored header immediately.
  version_->SetResponseHeadForSyntheticResponse(
      make_head("default-src 'none'", /*opt_in=*/true));
  run_mismatch(make_head("default-src 'self'", /*opt_in=*/true));
  ASSERT_TRUE(version_->GetResponseHeadForSyntheticResponse());
  EXPECT_TRUE(
      version_->GetResponseHeadForSyntheticResponse()->headers->HasHeaderValue(
          "Content-Security-Policy", "default-src 'self'"));

  // 3. A mismatched response without opt-in leaves the stored header cleared.
  run_mismatch(make_head("default-src 'none'", /*opt_in=*/false));
  EXPECT_FALSE(version_->GetResponseHeadForSyntheticResponse());
}

TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       PersistHeadersAndClearStorage) {
  AllowAllSyntheticResponseBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kServiceWorkerSyntheticResponse,
      {{blink::features::
            kServiceWorkerSyntheticResponsePersistHeadersAcrossSessions.name,
        "true"}});
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const GURL client_url("https://example.com/app?q=one");
  const GURL scope("https://example.com/app");
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(client_url));

  // 1. A captured header is persisted without cookie headers, and a header
  // mismatch, which resets the header, deletes the persisted copy.
  {
    auto session =
        std::make_unique<EmbeddedWorkerTestHelper>(temp_dir.GetPath());
    scoped_refptr<ServiceWorkerRegistration> registration =
        FindSyntheticRegistration(session->context(), client_url, key);
    ASSERT_TRUE(registration);
    scoped_refptr<ServiceWorkerVersion> version =
        registration->active_version();
    {
      ServiceWorkerSyntheticResponseManager manager(version);
      CallMaybeSetResponseHead(&manager,
                               *MakeResponseHead("default-src 'self'"));
    }
    network::mojom::URLResponseHeadPtr persisted_head =
        GetPersistedResponseHead(session->context(), key, scope);
    ASSERT_TRUE(persisted_head);
    EXPECT_FALSE(persisted_head->headers->HasHeader("Set-Cookie"));
    EXPECT_TRUE(persisted_head->headers->HasHeaderValue(
        "Content-Security-Policy", "default-src 'self'"));

    {
      ServiceWorkerSyntheticResponseManager manager(version);
      InitializeWriteBufferManager(&manager);
      MockServiceWorkerStreamCallback stream_callback;
      SetStreamCallback(&manager, stream_callback.GetRemote());
      CallOnReceiveResponse(&manager, MakeResponseHead("default-src 'none'"));
      stream_callback.Wait();
    }
    EXPECT_FALSE(version->GetResponseHeadForSyntheticResponse());
    EXPECT_FALSE(GetPersistedResponseHead(session->context(), key, scope));

    // Leave an entry behind for the next session.
    ServiceWorkerSyntheticResponseManager manager(version);
    CallMaybeSetResponseHead(&manager, *MakeResponseHead("default-src 'self'"));
    ASSERT_TRUE(GetPersistedResponseHead(session->context(), key, scope));
  }

  // 2. With `persist_headers_across_sessions` disabled (even while the base
  // feature is enabled), `DeleteForStorageKey()` evicts live headers without
  // touching persisted storage; with persistence enabled, it clears both.
  {
    base::test::ScopedFeatureList persistence_disabled(
        blink::features::kServiceWorkerSyntheticResponse);
    auto session =
        std::make_unique<EmbeddedWorkerTestHelper>(temp_dir.GetPath());
    ASSERT_TRUE(GetPersistedResponseHead(session->context(), key, scope));
    scoped_refptr<ServiceWorkerRegistration> registration =
        FindSyntheticRegistration(session->context(), client_url, key);
    ASSERT_TRUE(registration);
    registration->active_version()->SetResponseHeadForSyntheticResponse(
        MakeResponseHead("default-src 'self'"));

    {
      base::HistogramTester histogram_tester;
      base::test::TestFuture<blink::ServiceWorkerStatusCode> delete_future;
      session->context()->DeleteForStorageKey(key, delete_future.GetCallback());
      EXPECT_EQ(delete_future.Get(), blink::ServiceWorkerStatusCode::kOk);
      histogram_tester.ExpectTotalCount("ServiceWorker.Database.WriteResult",
                                        0);
    }
    EXPECT_FALSE(
        registration->active_version()->GetResponseHeadForSyntheticResponse());
    EXPECT_TRUE(GetPersistedResponseHead(session->context(), key, scope));
  }
  {
    auto session =
        std::make_unique<EmbeddedWorkerTestHelper>(temp_dir.GetPath());
    ASSERT_TRUE(GetPersistedResponseHead(session->context(), key, scope));
    scoped_refptr<ServiceWorkerRegistration> registration =
        FindSyntheticRegistration(session->context(), client_url, key);
    ASSERT_TRUE(registration);
    registration->active_version()->SetResponseHeadForSyntheticResponse(
        MakeResponseHead("default-src 'self'"));

    base::test::TestFuture<blink::ServiceWorkerStatusCode> delete_future;
    session->context()->DeleteForStorageKey(key, delete_future.GetCallback());
    EXPECT_EQ(delete_future.Get(), blink::ServiceWorkerStatusCode::kOk);
    EXPECT_FALSE(
        registration->active_version()->GetResponseHeadForSyntheticResponse());
    EXPECT_FALSE(GetPersistedResponseHead(session->context(), key, scope));
  }

  // 3. An off-the-record context keeps captured headers in memory only:
  // nothing is written to disk and nothing survives into a later session.
  {
    base::ScopedTempDir otr_dir;
    ASSERT_TRUE(otr_dir.CreateUniqueTempDir());
    {
      auto otr_browser_context =
          std::make_unique<TestBrowserContext>(otr_dir.GetPath());
      otr_browser_context->set_is_off_the_record(true);
      auto* otr_partition = static_cast<StoragePartitionImpl*>(
          otr_browser_context->GetDefaultStoragePartition());
      ServiceWorkerContextCore* otr_context =
          otr_partition->GetServiceWorkerContext()->context();
      ASSERT_TRUE(otr_context);
      EXPECT_TRUE(otr_partition->GetServiceWorkerContext()->is_incognito());
      scoped_refptr<ServiceWorkerRegistration> registration =
          FindSyntheticRegistration(otr_context, client_url, key);
      ASSERT_TRUE(registration);
      ServiceWorkerSyntheticResponseManager manager(
          registration->active_version());
      CallMaybeSetResponseHead(&manager,
                               *MakeResponseHead("default-src 'self'"));
      EXPECT_TRUE(registration->active_version()
                      ->GetResponseHeadForSyntheticResponse());
      // Stored in the in-memory `ServiceWorkerDatabase` while the session
      // lives (also flushing the store IPC), without writing to `otr_dir`.
      EXPECT_TRUE(GetPersistedResponseHead(otr_context, key, scope));
      // Detach `otr_dir` before `~TestBrowserContext()` deletes its path so we
      // can inspect the directory and reopen a session on it below.
      EXPECT_EQ(otr_browser_context->TakePath(), otr_dir.GetPath());
    }
    EXPECT_TRUE(base::IsDirectoryEmpty(otr_dir.GetPath()));
    auto next_session =
        std::make_unique<EmbeddedWorkerTestHelper>(otr_dir.GetPath());
    EXPECT_FALSE(GetPersistedResponseHead(next_session->context(), key, scope));
  }
}

TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       DoesNotHydrateWhenPersistenceDisabled) {
  AllowAllSyntheticResponseBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  base::test::ScopedFeatureList persistence_disabled(
      blink::features::kServiceWorkerSyntheticResponse);
  const GURL client_url("https://example.com/app?q=one");
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(client_url));

  CapturePersistedHeader(helper_->context(), client_url, key);
  scoped_refptr<ServiceWorkerRegistration> registration =
      FindSyntheticRegistration(helper_->context(), client_url, key);
  ASSERT_TRUE(registration);
  EXPECT_FALSE(
      registration->active_version()->GetResponseHeadForSyntheticResponse());
}

TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       HydratePersistedHeadersAcrossSessions) {
  AllowAllSyntheticResponseBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kServiceWorkerSyntheticResponse,
      {{blink::features::
            kServiceWorkerSyntheticResponsePersistHeadersAcrossSessions.name,
        "true"},
       {blink::features::kServiceWorkerSyntheticResponseMaxStoredHeaderAge.name,
        "24h"}});
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const GURL client_url("https://example.com/app?q=one");
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(client_url));
  {
    auto session =
        std::make_unique<EmbeddedWorkerTestHelper>(temp_dir.GetPath());
    CapturePersistedHeader(session->context(), client_url, key);
  }

  auto session = std::make_unique<EmbeddedWorkerTestHelper>(temp_dir.GetPath());
  scoped_refptr<ServiceWorkerRegistration> registration =
      FindSyntheticRegistration(session->context(), client_url, key);
  ASSERT_TRUE(registration);
  scoped_refptr<ServiceWorkerVersion> version = registration->active_version();
  const network::mojom::URLResponseHeadPtr& response_head =
      version->GetResponseHeadForSyntheticResponse();
  ASSERT_TRUE(response_head);
  EXPECT_FALSE(response_head->headers->HasHeader("Set-Cookie"));
  // `parsed_headers` is not persisted;
  // `ServiceWorkerSyntheticResponseManager::MaybeStartSyntheticResponse()`
  // parses the headers before dispatching them. The main script response
  // carries the certificate.
  EXPECT_FALSE(response_head->parsed_headers);
  ASSERT_TRUE(version->GetMainScriptResponse());
  ASSERT_TRUE(version->GetMainScriptResponse()->ssl_info.has_value());
  EXPECT_TRUE(version->GetMainScriptResponse()->ssl_info->is_valid());

  // A network response, which reaches the browser without cookie headers, is
  // consistent with the hydrated header.
  base::HistogramTester histogram_tester;
  ServiceWorkerSyntheticResponseManager manager(version);
  ASSERT_EQ(
      manager.Status(),
      ServiceWorkerSyntheticResponseManager::SyntheticResponseStatus::kReady);
  InitializeWriteBufferManager(&manager);
  MockServiceWorkerStreamCallback stream_callback;
  SetStreamCallback(&manager, stream_callback.GetRemote());
  mojo::ScopedDataPipeProducerHandle body_producer;
  mojo::ScopedDataPipeConsumerHandle body_consumer;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(nullptr, body_producer, body_consumer));
  body_producer.reset();
  network::mojom::URLResponseHeadPtr network_head = MakeResponseHeadWithCert();
  network_head->headers->RemoveHeader("Set-Cookie");
  CallOnReceiveResponse(&manager, std::move(network_head),
                        std::move(body_consumer));
  stream_callback.Wait();
  EXPECT_FALSE(stream_callback.is_aborted());
  histogram_tester.ExpectUniqueSample(
      "Network.SyntheticResponse.IsHeaderConsistent", true, 1);
  EXPECT_TRUE(version->GetResponseHeadForSyntheticResponse());
}

TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       IgnoreAndDeleteExpiredPersistedHeader) {
  AllowAllSyntheticResponseBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kServiceWorkerSyntheticResponse,
      {{blink::features::
            kServiceWorkerSyntheticResponsePersistHeadersAcrossSessions.name,
        "true"},
       {blink::features::kServiceWorkerSyntheticResponseMaxStoredHeaderAge.name,
        "24h"}});
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const GURL client_url("https://example.com/app?q=one");
  const GURL scope("https://example.com/app");
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(client_url));
  {
    auto session =
        std::make_unique<EmbeddedWorkerTestHelper>(temp_dir.GetPath());
    CapturePersistedHeader(session->context(), client_url, key);
  }

  task_environment_.FastForwardBy(base::Hours(25));
  auto session = std::make_unique<EmbeddedWorkerTestHelper>(temp_dir.GetPath());
  scoped_refptr<ServiceWorkerRegistration> registration =
      FindSyntheticRegistration(session->context(), client_url, key);
  ASSERT_TRUE(registration);
  EXPECT_FALSE(
      registration->active_version()->GetResponseHeadForSyntheticResponse());
  session->context()->registry().GetRemoteStorageControl().FlushForTesting();
  EXPECT_FALSE(GetPersistedResponseHead(session->context(), key, scope));
}

TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       IgnoreAndDeleteMismatchedScopePersistedHeader) {
  AllowAllSyntheticResponseBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kServiceWorkerSyntheticResponse,
      {{blink::features::
            kServiceWorkerSyntheticResponsePersistHeadersAcrossSessions.name,
        "true"},
       {blink::features::kServiceWorkerSyntheticResponseMaxStoredHeaderAge.name,
        "24h"}});
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const GURL client_url("https://example.com/app?q=one");
  const GURL other_scope("https://example.com/other");
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(client_url));
  {
    auto session =
        std::make_unique<EmbeddedWorkerTestHelper>(temp_dir.GetPath());
    session->context()->registry().StoreSyntheticResponseEntry(
        key, other_scope, MakeResponseHeadWithCert());
    ASSERT_TRUE(GetPersistedResponseHead(session->context(), key, other_scope));
  }

  auto session = std::make_unique<EmbeddedWorkerTestHelper>(temp_dir.GetPath());
  scoped_refptr<ServiceWorkerRegistration> registration =
      FindSyntheticRegistration(session->context(), client_url, key);
  ASSERT_TRUE(registration);
  EXPECT_FALSE(
      registration->active_version()->GetResponseHeadForSyntheticResponse());
  session->context()->registry().GetRemoteStorageControl().FlushForTesting();
  EXPECT_FALSE(GetPersistedResponseHead(session->context(), key, other_scope));
}

TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       DeleteBeforeStartupSnapshotPreventsHydration) {
  AllowAllSyntheticResponseBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kServiceWorkerSyntheticResponse,
      {{blink::features::
            kServiceWorkerSyntheticResponsePersistHeadersAcrossSessions.name,
        "true"},
       {blink::features::kServiceWorkerSyntheticResponseMaxStoredHeaderAge.name,
        "24h"}});
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const GURL client_url("https://example.com/app?q=one");
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(client_url));
  {
    auto session =
        std::make_unique<EmbeddedWorkerTestHelper>(temp_dir.GetPath());
    CapturePersistedHeader(session->context(), client_url, key);
  }

  auto session = std::make_unique<EmbeddedWorkerTestHelper>(temp_dir.GetPath());
  base::test::TestFuture<blink::ServiceWorkerStatusCode,
                         scoped_refptr<ServiceWorkerRegistration>>
      find_future;
  session->context()->registry().FindRegistrationForClientUrl(
      ServiceWorkerRegistry::Purpose::kNotForNavigation, client_url, key,
      find_future.GetCallback());

  // Delete before the reply to the startup `GetAllSyntheticResponseEntries()`
  // call, which carries the snapshot, is processed.
  base::test::TestFuture<blink::ServiceWorkerStatusCode> delete_future;
  session->context()->DeleteForStorageKey(key, delete_future.GetCallback());
  EXPECT_EQ(delete_future.Get(), blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(find_future.Get<0>(), blink::ServiceWorkerStatusCode::kOk);
  scoped_refptr<ServiceWorkerRegistration> registration =
      std::get<1>(find_future.Take());
  ASSERT_TRUE(registration);
  EXPECT_FALSE(
      registration->active_version()->GetResponseHeadForSyntheticResponse());
}

TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       ConcurrentLookupsForDifferentScopesUnderSameStorageKey) {
  AllowAllSyntheticResponseBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kServiceWorkerSyntheticResponse,
      {{blink::features::
            kServiceWorkerSyntheticResponsePersistHeadersAcrossSessions.name,
        "true"},
       {blink::features::kServiceWorkerSyntheticResponseMaxStoredHeaderAge.name,
        "24h"}});
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const GURL client_url("https://example.com/app?q=one");
  const GURL scope("https://example.com/app");
  const GURL other_url("https://example.com/other?q=two");
  const GURL other_scope("https://example.com/other");
  const blink::StorageKey key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(client_url));

  auto session = std::make_unique<EmbeddedWorkerTestHelper>(temp_dir.GetPath());
  base::test::TestFuture<blink::ServiceWorkerStatusCode,
                         scoped_refptr<ServiceWorkerRegistration>>
      first_future;
  base::test::TestFuture<blink::ServiceWorkerStatusCode,
                         scoped_refptr<ServiceWorkerRegistration>>
      second_future;
  session->context()->registry().FindRegistrationForClientUrl(
      ServiceWorkerRegistry::Purpose::kNotForNavigation, client_url, key,
      first_future.GetCallback());
  session->context()->registry().FindRegistrationForClientUrl(
      ServiceWorkerRegistry::Purpose::kNotForNavigation, other_url, key,
      second_future.GetCallback());
  EXPECT_EQ(first_future.Get<0>(), blink::ServiceWorkerStatusCode::kOk);
  EXPECT_EQ(second_future.Get<0>(), blink::ServiceWorkerStatusCode::kOk);
  scoped_refptr<ServiceWorkerRegistration> first_registration =
      std::get<1>(first_future.Take());
  scoped_refptr<ServiceWorkerRegistration> second_registration =
      std::get<1>(second_future.Take());
  ASSERT_TRUE(first_registration);
  ASSERT_TRUE(second_registration);
  EXPECT_NE(first_registration->id(), second_registration->id());
  EXPECT_EQ(first_registration->scope(), scope);
  EXPECT_EQ(second_registration->scope(), other_scope);
}

TEST_F(ServiceWorkerSyntheticResponseManagerTest,
       SetResponseHeadForSyntheticResponseClearsRequestCookies) {
  ServiceWorkerSyntheticResponseManager manager(version_);

  const net::cookie_util::ParsedRequestCookies kCookies = {
      {"session", "secret"}};
  auto head = network::mojom::URLResponseHead::New();
  head->headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
  head->headers->AddHeader("Service-Worker-Synthetic-Response", "?1");
  head->headers->AddHeader("Content-Security-Policy", "default-src 'none'");
  head->request_cookies = kCookies;

  CallMaybeSetResponseHead(&manager, *head);
  ASSERT_TRUE(version_->GetResponseHeadForSyntheticResponse());
  EXPECT_THAT(version_->GetResponseHeadForSyntheticResponse()->request_cookies,
              testing::IsEmpty());
  // The original response head passed by the caller keeps its cookies.
  EXPECT_EQ(head->request_cookies, kCookies);

  // Direct calls to `SetResponseHeadForSyntheticResponse()` also clear cookies
  // and handle null pointers safely.
  version_->SetResponseHeadForSyntheticResponse(head.Clone());
  ASSERT_TRUE(version_->GetResponseHeadForSyntheticResponse());
  EXPECT_THAT(version_->GetResponseHeadForSyntheticResponse()->request_cookies,
              testing::IsEmpty());

  version_->SetResponseHeadForSyntheticResponse(nullptr);
  EXPECT_FALSE(version_->GetResponseHeadForSyntheticResponse());
}

}  // namespace content
