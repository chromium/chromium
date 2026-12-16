// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/services/resource_broker/proxy_url_loader_factory.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/hash/hash.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/unguessable_token.h"
#include "content/services/resource_broker/eligibility_evaluator.h"
#include "content/services/resource_broker/observation_record.h"
#include "crypto/hash.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/system/data_pipe_drainer.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/net_errors.h"
#include "net/filter/source_stream_type.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/loading_params.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace content {

namespace {

constexpr int32_t kRendererProcessId = 7;

uint32_t DownstreamPipeCapacity() {
  return network::GetDataPipeDefaultAllocationSize(
      network::DataPipeAllocationSize::kDefaultSizeOnly);
}

// Drains a consumer handle asynchronously so `BodyPump` watcher tasks on the
// same sequence can run when a body exceeds the pipe capacity.
class Drainer : public mojo::DataPipeDrainer::Client {
 public:
  explicit Drainer(mojo::ScopedDataPipeConsumerHandle source)
      : drainer_(this, std::move(source)) {}

  std::string RunUntilComplete() && {
    run_loop_.Run();
    return std::move(data_);
  }

 private:
  void OnDataAvailable(base::span<const uint8_t> data) override {
    data_.append(base::as_string_view(data));
  }
  void OnDataComplete() override { run_loop_.Quit(); }

  std::string data_;
  base::RunLoop run_loop_;
  mojo::DataPipeDrainer drainer_;
};

class ProxyURLLoaderFactoryTest : public testing::Test {
 protected:
  struct StreamedLoad {
    mojo::Remote<network::mojom::URLLoader> loader;
    mojo::ScopedDataPipeProducerHandle producer;
  };

  void SetUp() override {
    proxy_ = std::make_unique<ProxyURLLoaderFactory>(
        proxy_remote_.BindNewPipeAndPassReceiver(),
        upstream_receiver_.BindNewPipeAndPassRemote(), partition_key_,
        kRendererProcessId,
        base::BindLambdaForTesting([&](ObservationRecord record) {
          observations_.push_back(std::move(record));
        }),
        base::BindLambdaForTesting([&](ProxyURLLoaderFactory* factory) {
          EXPECT_EQ(factory, proxy_.get());
          proxy_.reset();
        }));
  }

  static network::mojom::URLResponseHeadPtr ScriptHead(
      net::HttpStatusCode status = net::HTTP_OK,
      const char* cache_control = "max-age=3600") {
    network::mojom::URLResponseHeadPtr head =
        network::CreateURLResponseHead(status);
    head->mime_type = "application/javascript";
    head->headers->AddHeader("Cache-Control", cache_control);
    head->response_type = network::mojom::FetchResponseType::kDefault;
    return head;
  }

  mojo::Remote<network::mojom::URLLoader> StartRequestWithFactory(
      network::mojom::URLLoaderFactory* factory,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client) {
    mojo::Remote<network::mojom::URLLoader> loader;
    factory->CreateLoaderAndStart(
        loader.BindNewPipeAndPassReceiver(), /*request_id=*/0, /*options=*/0,
        request, std::move(client),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
    return loader;
  }

  mojo::Remote<network::mojom::URLLoader> LoadWithFactory(
      network::mojom::URLLoaderFactory* factory,
      const GURL& url,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client) {
    network::ResourceRequest request;
    request.url = url;
    request.destination = network::mojom::RequestDestination::kScript;
    return StartRequestWithFactory(factory, request, std::move(client));
  }

  mojo::Remote<network::mojom::URLLoader> Load(
      const GURL& url,
      network::TestURLLoaderClient& client) {
    return LoadWithFactory(proxy_remote_.get(), url, client.CreateRemote());
  }

  std::string FetchBody(const network::ResourceRequest& request) {
    network::TestURLLoaderClient client;
    mojo::Remote<network::mojom::URLLoader> loader = StartRequestWithFactory(
        proxy_remote_.get(), request, client.CreateRemote());
    client.RunUntilResponseReceived();
    std::string body = ReadBody(client);
    client.RunUntilComplete();
    EXPECT_EQ(client.completion_status().error_code, net::OK);
    return body;
  }

  std::string FetchUrl(const GURL& url) {
    network::ResourceRequest request;
    request.url = url;
    request.destination = network::mojom::RequestDestination::kScript;
    return FetchBody(request);
  }

  StreamedLoad StartStreamedLoad(
      const GURL& url,
      network::TestURLLoaderClient& client,
      std::string_view initial_body,
      uint32_t pipe_capacity = 0,
      std::optional<mojo_base::BigBuffer> cached_metadata = std::nullopt) {
    StreamedLoad s;
    s.loader = Load(url, client);
    upstream_.WaitForRequest(url);
    const uint32_t cap = pipe_capacity
                             ? pipe_capacity
                             : base::checked_cast<uint32_t>(
                                   std::max<size_t>(initial_body.size(), 64u));
    mojo::ScopedDataPipeConsumerHandle consumer;
    CHECK_EQ(mojo::CreateDataPipe(cap, s.producer, consumer), MOJO_RESULT_OK);
    if (!initial_body.empty()) {
      CHECK_EQ(s.producer->WriteAllData(base::as_byte_span(initial_body)),
               MOJO_RESULT_OK);
    }
    upstream_.pending_requests()->back().client->OnReceiveResponse(
        ScriptHead(), std::move(consumer), std::move(cached_metadata));
    return s;
  }

  static std::string ReadBody(network::TestURLLoaderClient& client) {
    return Drainer(client.response_body_release()).RunUntilComplete();
  }

  base::test::TaskEnvironment task_environment_;
  const base::UnguessableToken partition_key_ =
      base::UnguessableToken::Create();
  std::vector<ObservationRecord> observations_;

  network::TestURLLoaderFactory upstream_;
  mojo::Receiver<network::mojom::URLLoaderFactory> upstream_receiver_{
      &upstream_};
  mojo::Remote<network::mojom::URLLoaderFactory> proxy_remote_;
  std::unique_ptr<ProxyURLLoaderFactory> proxy_;
};

TEST_F(ProxyURLLoaderFactoryTest, EligibleResponseIsRelayedAndObserved) {
  EXPECT_EQ(proxy_->renderer_process_id(), kRendererProcessId);
  const GURL url("https://example.com/app.js");
  const std::string content(2 * kMinEligibleBodySize, 'j');
  upstream_.AddResponse(url, ScriptHead(), content,
                        network::URLLoaderCompletionStatus(net::OK));

  network::TestURLLoaderClient client;
  mojo::Remote<network::mojom::URLLoader> loader = Load(url, client);
  client.RunUntilComplete();

  EXPECT_EQ(client.completion_status().error_code, net::OK);
  EXPECT_EQ(client.response_head()->mime_type, "application/javascript");
  EXPECT_EQ(ReadBody(client), content);

  ASSERT_EQ(observations_.size(), 1u);
  const ObservationRecord& record = observations_[0];
  EXPECT_EQ(record.body_hash, crypto::hash::Sha256(content));
  EXPECT_EQ(record.body_size, content.size());
  EXPECT_EQ(record.ineligibility_reasons, kEligible);
  EXPECT_EQ(record.destination, network::mojom::RequestDestination::kScript);
  EXPECT_EQ(record.mime_family, MimeFamily::kScript);
  EXPECT_EQ(record.partition_key, partition_key_);
  EXPECT_EQ(record.renderer_process_id, kRendererProcessId);
  EXPECT_EQ(record.url_hash, base::FastHash(url.spec()));
  EXPECT_EQ(record.response_source, ResponseSource::kNetwork);
}

TEST_F(ProxyURLLoaderFactoryTest, IneligibleLoadsAreRelayedUnobserved) {
  const std::string content(2 * kMinEligibleBodySize, 'p');

  // Non-cacheable response header.
  const GURL no_store_url("https://example.com/private.js");
  upstream_.AddResponse(no_store_url, ScriptHead(net::HTTP_OK, "no-store"),
                        content, network::URLLoaderCompletionStatus(net::OK));
  EXPECT_EQ(FetchUrl(no_store_url), content);

  // Non-GET request method.
  network::ResourceRequest post_request;
  post_request.url = GURL("https://example.com/rpc");
  post_request.method = net::HttpRequestHeaders::kPostMethod;
  upstream_.AddResponse(post_request.url, ScriptHead(), content,
                        network::URLLoaderCompletionStatus(net::OK));
  EXPECT_EQ(FetchBody(post_request), content);

  // Request carrying an Authorization header on a private response (regular and
  // CORS-exempt headers).
  network::ResourceRequest auth_request;
  auth_request.url = GURL("https://example.com/authed.js");
  auth_request.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                                 "Bearer token");
  upstream_.AddResponse(auth_request.url,
                        ScriptHead(net::HTTP_OK, "private, max-age=3600"),
                        content, network::URLLoaderCompletionStatus(net::OK));
  EXPECT_EQ(FetchBody(auth_request), content);

  network::ResourceRequest cors_exempt_auth_request;
  cors_exempt_auth_request.url =
      GURL("https://example.com/cors_exempt_authed.js");
  cors_exempt_auth_request.cors_exempt_headers.SetHeader(
      net::HttpRequestHeaders::kAuthorization, "Bearer exempt");
  upstream_.AddResponse(cors_exempt_auth_request.url,
                        ScriptHead(net::HTTP_OK, "private, max-age=3600"),
                        content, network::URLLoaderCompletionStatus(net::OK));
  EXPECT_EQ(FetchBody(cors_exempt_auth_request), content);

  // Response deferred to renderer-side content decoding (`gzip` on the pipe).
  const GURL client_decoded_url("https://example.com/compressed.js");
  network::mojom::URLResponseHeadPtr client_decoded_head = ScriptHead();
  client_decoded_head->client_side_content_decoding_types = {
      net::SourceStreamType::kGzip};
  upstream_.AddResponse(client_decoded_url, std::move(client_decoded_head),
                        content, network::URLLoaderCompletionStatus(net::OK));
  EXPECT_EQ(FetchUrl(client_decoded_url), content);

  // Eligible response with no body pipe handle (`!body.is_valid()`).
  const GURL no_body_url("https://example.com/no_body.js");
  network::TestURLLoaderClient no_body_client;
  mojo::Remote<network::mojom::URLLoader> no_body_loader =
      Load(no_body_url, no_body_client);
  upstream_.WaitForRequest(no_body_url);
  mojo::Remote<network::mojom::URLLoaderClient>& no_body_upstream =
      upstream_.pending_requests()->back().client;
  no_body_upstream->OnReceiveResponse(
      ScriptHead(), mojo::ScopedDataPipeConsumerHandle(), std::nullopt);
  no_body_upstream->OnComplete(network::URLLoaderCompletionStatus(net::OK));
  no_body_client.RunUntilComplete();
  EXPECT_EQ(no_body_client.completion_status().error_code, net::OK);
  EXPECT_FALSE(no_body_client.response_body().is_valid());

  EXPECT_TRUE(observations_.empty());
}

TEST_F(ProxyURLLoaderFactoryTest, SmallBodyIsObservedAsBelowMinSize) {
  const GURL url("https://example.com/tiny.js");
  const std::string content(100, 't');
  upstream_.AddResponse(url, ScriptHead(), content,
                        network::URLLoaderCompletionStatus(net::OK));

  EXPECT_EQ(FetchUrl(url), content);
  ASSERT_EQ(observations_.size(), 1u);
  EXPECT_EQ(observations_[0].ineligibility_reasons, kBelowMinSize);
  EXPECT_EQ(observations_[0].body_size, content.size());

  const GURL empty_url("https://example.com/empty.js");
  upstream_.AddResponse(empty_url, ScriptHead(), "",
                        network::URLLoaderCompletionStatus(net::OK));
  EXPECT_EQ(FetchUrl(empty_url), "");
  ASSERT_EQ(observations_.size(), 2u);
  EXPECT_EQ(observations_[1].ineligibility_reasons, kBelowMinSize);
  EXPECT_EQ(observations_[1].body_size, 0u);
}

TEST_F(ProxyURLLoaderFactoryTest, RedirectUpdatesMethodUrlAndAuthorization) {
  const std::string content(2 * kMinEligibleBodySize, 'r');
  auto add_redirect = [&](const GURL& from, const GURL& to,
                          net::HttpStatusCode code) {
    net::RedirectInfo redirect_info;
    redirect_info.new_url = to;
    redirect_info.new_method = "GET";
    redirect_info.status_code = code;
    network::TestURLLoaderFactory::Redirects redirects;
    redirects.emplace_back(redirect_info, network::CreateURLResponseHead(code));
    upstream_.AddResponse(
        from, ScriptHead(net::HTTP_OK, "private, max-age=3600"), content,
        network::URLLoaderCompletionStatus(net::OK), std::move(redirects));
  };

  // Same-origin redirect preserves `Authorization`, keeping `private`
  // ineligible.
  network::ResourceRequest same_origin;
  same_origin.url = GURL("https://example.com/same_old.js");
  same_origin.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                                "Bearer secret");
  add_redirect(same_origin.url, GURL("https://example.com/same_new.js"),
               net::HTTP_FOUND);
  EXPECT_EQ(FetchBody(same_origin), content);
  EXPECT_TRUE(observations_.empty());

  // Cross-origin POST -> GET redirect is relayed to the client, clears
  // `Authorization`, becomes eligible, and hashes the final URL without its
  // fragment.
  network::ResourceRequest cross_origin;
  cross_origin.url = GURL("https://example.com/old.js");
  cross_origin.method = net::HttpRequestHeaders::kPostMethod;
  cross_origin.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                                 "Bearer secret");
  const GURL final_url("https://cdn.example.org/new.js#section");
  add_redirect(cross_origin.url, final_url, net::HTTP_SEE_OTHER);

  network::TestURLLoaderClient client;
  mojo::Remote<network::mojom::URLLoader> loader = StartRequestWithFactory(
      proxy_remote_.get(), cross_origin, client.CreateRemote());
  client.RunUntilResponseReceived();
  EXPECT_TRUE(client.has_received_redirect());
  EXPECT_EQ(client.redirect_info().new_url, final_url);
  EXPECT_EQ(ReadBody(client), content);
  client.RunUntilComplete();
  EXPECT_EQ(client.completion_status().error_code, net::OK);

  ASSERT_EQ(observations_.size(), 1u);
  EXPECT_EQ(observations_[0].url_hash,
            base::FastHash(GURL("https://cdn.example.org/new.js").spec()));
}

TEST_F(ProxyURLLoaderFactoryTest, ClassifiesMimeFamiliesAndCacheSource) {
  struct Case {
    const char* path;
    network::mojom::RequestDestination destination;
    const char* mime_type;
    MimeFamily expected_family;
    bool from_cache;
  };
  constexpr auto kCases = std::to_array<Case>({
      {"/preload.js", network::mojom::RequestDestination::kImage,
       "application/javascript", MimeFamily::kScript, false},
      {"/cdn.woff2", network::mojom::RequestDestination::kFont,
       "application/octet-stream", MimeFamily::kFont, true},
      {"/worker.js", network::mojom::RequestDestination::kWorker, "text/plain",
       MimeFamily::kScript, false},
      {"/empty_mime.png", network::mojom::RequestDestination::kImage, "",
       MimeFamily::kImage, false},
      {"/spa_fallback.js", network::mojom::RequestDestination::kScript,
       "text/html", MimeFamily::kOther, false},
      {"/img.png", network::mojom::RequestDestination::kEmpty, "image/png",
       MimeFamily::kImage, false},
      {"/font.eot", network::mojom::RequestDestination::kEmpty,
       "application/vnd.ms-fontobject", MimeFamily::kFont, true},
      {"/style.css", network::mojom::RequestDestination::kEmpty, "text/css",
       MimeFamily::kCss, false},
      {"/legacy.js", network::mojom::RequestDestination::kEmpty, "Text/JScript",
       MimeFamily::kScript, false},
      {"/data.json", network::mojom::RequestDestination::kEmpty,
       "application/json", MimeFamily::kOther, false},
  });
  const std::string content(2 * kMinEligibleBodySize, 'm');

  for (const Case& c : kCases) {
    network::ResourceRequest request;
    request.url = GURL(std::string("https://example.com") + c.path);
    request.destination = c.destination;
    network::mojom::URLResponseHeadPtr head = ScriptHead();
    head->mime_type = c.mime_type;
    head->was_fetched_via_cache = c.from_cache;
    upstream_.AddResponse(request.url, std::move(head), content,
                          network::URLLoaderCompletionStatus(net::OK));
    EXPECT_EQ(FetchBody(request), content);
  }

  ASSERT_EQ(observations_.size(), kCases.size());
  for (size_t i = 0; i < kCases.size(); ++i) {
    EXPECT_EQ(observations_[i].mime_family, kCases[i].expected_family);
    EXPECT_EQ(observations_[i].response_source, kCases[i].from_cache
                                                    ? ResponseSource::kCache
                                                    : ResponseSource::kNetwork);
  }
}

TEST_F(ProxyURLLoaderFactoryTest,
       ProtocolViolationsReportBadMessageAndAbortLoad) {
  {
    mojo::test::BadMessageObserver bad_message_observer;
    network::TestURLLoaderClient client;
    StreamedLoad load = StartStreamedLoad(GURL("https://example.com/dup.js"),
                                          client, /*initial_body=*/"");
    mojo::ScopedDataPipeProducerHandle producer2;
    mojo::ScopedDataPipeConsumerHandle consumer2;
    ASSERT_EQ(mojo::CreateDataPipe(64, producer2, consumer2), MOJO_RESULT_OK);
    upstream_.pending_requests()->back().client->OnReceiveResponse(
        ScriptHead(), std::move(consumer2), std::nullopt);

    EXPECT_FALSE(bad_message_observer.WaitForBadMessage().empty());
    EXPECT_EQ(proxy_->in_flight_load_count_for_testing(), 0u);
    EXPECT_EQ(proxy_->active_pump_count_for_testing(), 0u);
  }

  {
    mojo::test::BadMessageObserver bad_message_observer;
    network::TestURLLoaderClient client;
    StreamedLoad load = StartStreamedLoad(
        GURL("https://example.com/late_redir.js"), client, /*initial_body=*/"");
    net::RedirectInfo redirect_info;
    redirect_info.new_url = GURL("https://example.com/other.js");
    redirect_info.status_code = net::HTTP_FOUND;
    upstream_.pending_requests()->back().client->OnReceiveRedirect(
        redirect_info, network::CreateURLResponseHead(net::HTTP_FOUND));

    EXPECT_FALSE(bad_message_observer.WaitForBadMessage().empty());
    EXPECT_EQ(proxy_->in_flight_load_count_for_testing(), 0u);
    EXPECT_EQ(proxy_->active_pump_count_for_testing(), 0u);
  }

  EXPECT_TRUE(observations_.empty());
}

// Successful `OnComplete()` is held until the body finishes draining, even if
// upstream has already completed and closed its `URLLoaderClient` remote.
TEST_F(ProxyURLLoaderFactoryTest, LargeBodyHoldsOnCompleteUntilDrained) {
  const std::string large_body(DownstreamPipeCapacity() + 64 * 1024, 'l');
  constexpr std::string_view kCachedMetadata = "v8-code-cache";
  network::TestURLLoaderClient client;
  StreamedLoad load = StartStreamedLoad(
      GURL("https://example.com/large.js"), client, large_body,
      /*pipe_capacity=*/0,
      mojo_base::BigBuffer(base::as_byte_span(kCachedMetadata)));
  load.producer.reset();
  mojo::Remote<network::mojom::URLLoaderClient>& upstream_client =
      upstream_.GetPendingRequest(0)->client;
  upstream_client->OnComplete(network::URLLoaderCompletionStatus(net::OK));
  upstream_client.reset();

  client.RunUntilResponseReceived();
  EXPECT_EQ(client.cached_metadata(), kCachedMetadata);
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.has_received_completion());
  EXPECT_TRUE(observations_.empty());

  EXPECT_EQ(ReadBody(client), large_body);
  client.RunUntilComplete();
  EXPECT_EQ(client.completion_status().error_code, net::OK);
  ASSERT_EQ(observations_.size(), 1u);
  EXPECT_EQ(observations_[0].body_size, large_body.size());
  EXPECT_EQ(observations_[0].body_hash, crypto::hash::Sha256(large_body));
}

// A body cut short by a network error must not be recorded even though the
// pump sees a cleanly closed upstream pipe (bytes already pumped before
// `OnComplete(error)` remain readable in the downstream pipe).
TEST_F(ProxyURLLoaderFactoryTest, TruncatedBodyIsRelayedButNotObserved) {
  const std::string partial_body(kMinEligibleBodySize, 'x');
  network::TestURLLoaderClient client;
  StreamedLoad load =
      StartStreamedLoad(GURL("https://example.com/cut.js"), client,
                        partial_body, 2 * kMinEligibleBodySize);
  load.producer.reset();
  upstream_.GetPendingRequest(0)->client->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_CONNECTION_RESET));
  client.RunUntilComplete();

  EXPECT_EQ(client.completion_status().error_code, net::ERR_CONNECTION_RESET);
  EXPECT_EQ(ReadBody(client), partial_body);
  EXPECT_TRUE(observations_.empty());
}

TEST_F(ProxyURLLoaderFactoryTest, MaxActivePumpsFallsBackToPassthrough) {
  std::array<network::TestURLLoaderClient,
             ProxyURLLoaderFactory::kMaxActivePumps>
      stalled_clients;
  std::vector<StreamedLoad> stalled_loads;
  stalled_loads.reserve(ProxyURLLoaderFactory::kMaxActivePumps);
  for (size_t i = 0; i < ProxyURLLoaderFactory::kMaxActivePumps; ++i) {
    stalled_loads.push_back(StartStreamedLoad(
        GURL(base::StringPrintf("https://example.com/stall%zu.js", i)),
        stalled_clients[i], /*initial_body=*/""));
    stalled_clients[i].RunUntilResponseReceived();
  }
  EXPECT_EQ(proxy_->active_pump_count_for_testing(),
            ProxyURLLoaderFactory::kMaxActivePumps);

  // While at the cap, an otherwise-eligible load bypasses `BodyPump` and is
  // relayed directly without recording an observation.
  const std::string content(2 * kMinEligibleBodySize, 'o');
  const GURL overflow_url("https://example.com/overflow.js");
  upstream_.AddResponse(overflow_url, ScriptHead(), content,
                        network::URLLoaderCompletionStatus(net::OK));
  EXPECT_EQ(FetchUrl(overflow_url), content);
  EXPECT_TRUE(observations_.empty());

  // Releasing one stalled load frees a pump slot for subsequent loads.
  stalled_clients[0].Unbind();
  EXPECT_TRUE(base::test::RunUntil([&] {
    return proxy_->active_pump_count_for_testing() ==
           ProxyURLLoaderFactory::kMaxActivePumps - 1;
  }));
  const GURL resumed_url("https://example.com/resumed.js");
  upstream_.AddResponse(resumed_url, ScriptHead(), content,
                        network::URLLoaderCompletionStatus(net::OK));
  EXPECT_EQ(FetchUrl(resumed_url), content);
  EXPECT_EQ(observations_.size(), 1u);
}

TEST_F(ProxyURLLoaderFactoryTest,
       UpstreamErrorMidPumpCompletesWithoutReadingBody) {
  const std::string large_body(DownstreamPipeCapacity() + 64 * 1024, 'e');
  network::TestURLLoaderClient client;
  StreamedLoad load =
      StartStreamedLoad(GURL("https://example.com/err.js"), client, large_body);
  client.RunUntilResponseReceived();
  task_environment_.RunUntilIdle();

  upstream_.GetPendingRequest(0)->client->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_CONNECTION_RESET));
  client.RunUntilComplete();

  EXPECT_EQ(client.completion_status().error_code, net::ERR_CONNECTION_RESET);
  EXPECT_EQ(proxy_->in_flight_load_count_for_testing(), 0u);
  EXPECT_TRUE(observations_.empty());
}

TEST_F(ProxyURLLoaderFactoryTest, RendererClientDisconnectMidPumpCleansUpLoad) {
  const std::string large_body(DownstreamPipeCapacity() + 64 * 1024, 'd');
  network::TestURLLoaderClient client;
  StreamedLoad load = StartStreamedLoad(
      GURL("https://example.com/client_drop.js"), client, large_body);
  client.RunUntilResponseReceived();
  task_environment_.RunUntilIdle();
  EXPECT_EQ(proxy_->in_flight_load_count_for_testing(), 1u);

  client.Unbind();
  EXPECT_TRUE(base::test::RunUntil([&] {
    return proxy_->in_flight_load_count_for_testing() == 0u &&
           load.producer->QuerySignalsState().peer_closed();
  }));
  EXPECT_TRUE(observations_.empty());
}

TEST_F(ProxyURLLoaderFactoryTest, UpstreamDisconnectMidBodyCleansUpLoad) {
  network::TestURLLoaderClient client;
  StreamedLoad load =
      StartStreamedLoad(GURL("https://example.com/upstream_drop.js"), client,
                        /*initial_body=*/"", 2 * kMinEligibleBodySize);
  client.RunUntilResponseReceived();

  upstream_.GetPendingRequest(0)->client.reset();
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return proxy_->in_flight_load_count_for_testing() == 0u; }));
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(client.has_received_completion());
  EXPECT_TRUE(observations_.empty());
}

TEST_F(ProxyURLLoaderFactoryTest,
       EarlyRendererBodyCloseWaitsForUpstreamCompletion) {
  network::TestURLLoaderClient client;
  StreamedLoad load =
      StartStreamedLoad(GURL("https://example.com/abort_body.js"), client,
                        /*initial_body=*/"", 2 * kMinEligibleBodySize);
  client.RunUntilResponseReceived();

  client.response_body_release().reset();
  EXPECT_TRUE(base::test::RunUntil([&] {
    return proxy_->active_pump_count_for_testing() == 0u &&
           load.producer->QuerySignalsState().peer_closed();
  }));
  EXPECT_FALSE(client.has_received_completion());

  upstream_.pending_requests()->back().client->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_FAILED));
  client.RunUntilComplete();
  EXPECT_EQ(client.completion_status().error_code, net::ERR_FAILED);
  EXPECT_TRUE(observations_.empty());
}

TEST_F(ProxyURLLoaderFactoryTest,
       EarlyRendererBodyCloseWithUpstreamOkCompletesWithoutObservation) {
  // Renderer closes its body pipe before upstream sends `OnComplete(net::OK)`.
  {
    network::TestURLLoaderClient client;
    StreamedLoad load = StartStreamedLoad(
        GURL("https://example.com/abort_before_ok.js"), client,
        /*initial_body=*/"", 2 * kMinEligibleBodySize);
    client.RunUntilResponseReceived();

    client.response_body_release().reset();
    EXPECT_TRUE(base::test::RunUntil([&] {
      return proxy_->active_pump_count_for_testing() == 0u &&
             load.producer->QuerySignalsState().peer_closed();
    }));
    EXPECT_FALSE(client.has_received_completion());

    upstream_.pending_requests()->back().client->OnComplete(
        network::URLLoaderCompletionStatus(net::OK));
    client.RunUntilComplete();
    EXPECT_EQ(client.completion_status().error_code, net::OK);
    EXPECT_EQ(proxy_->in_flight_load_count_for_testing(), 0u);
  }

  // Upstream sends `OnComplete(net::OK)` while a large body is mid-pump, then
  // the renderer closes its body pipe before draining.
  {
    const std::string large_body(DownstreamPipeCapacity() + 64 * 1024, 'a');
    network::TestURLLoaderClient client;
    StreamedLoad load = StartStreamedLoad(
        GURL("https://example.com/abort_after_ok.js"), client, large_body);
    load.producer.reset();
    upstream_.pending_requests()->back().client->OnComplete(
        network::URLLoaderCompletionStatus(net::OK));
    client.RunUntilResponseReceived();
    task_environment_.RunUntilIdle();
    EXPECT_FALSE(client.has_received_completion());
    EXPECT_EQ(proxy_->active_pump_count_for_testing(), 1u);

    client.response_body_release().reset();
    client.RunUntilComplete();
    EXPECT_EQ(client.completion_status().error_code, net::OK);
    EXPECT_EQ(proxy_->active_pump_count_for_testing(), 0u);
    EXPECT_EQ(proxy_->in_flight_load_count_for_testing(), 0u);
  }

  EXPECT_TRUE(observations_.empty());
}

TEST_F(ProxyURLLoaderFactoryTest, FailureWithoutBodyIsRelayed) {
  const GURL url("https://example.com/missing.js");
  upstream_.AddResponse(url, nullptr, "",
                        network::URLLoaderCompletionStatus(net::ERR_FAILED));

  network::TestURLLoaderClient client;
  mojo::Remote<network::mojom::URLLoader> loader = Load(url, client);
  client.RunUntilComplete();

  EXPECT_EQ(client.completion_status().error_code, net::ERR_FAILED);
  EXPECT_TRUE(observations_.empty());
}

TEST_F(ProxyURLLoaderFactoryTest, ClonedReceiverSharesFactoryAndObservesLoads) {
  mojo::Remote<network::mojom::URLLoaderFactory> clone;
  proxy_remote_->Clone(clone.BindNewPipeAndPassReceiver());
  proxy_remote_.FlushForTesting();

  // Closing the original remote leaves the factory alive for the clone.
  proxy_remote_.reset();
  clone.FlushForTesting();
  ASSERT_TRUE(proxy_);
  EXPECT_TRUE(proxy_->is_connected_for_testing());

  const GURL url("https://example.com/cloned.js");
  const std::string content(2 * kMinEligibleBodySize, 'c');
  upstream_.AddResponse(url, ScriptHead(), content,
                        network::URLLoaderCompletionStatus(net::OK));
  network::TestURLLoaderClient client;
  mojo::Remote<network::mojom::URLLoader> loader =
      LoadWithFactory(clone.get(), url, client.CreateRemote());
  client.RunUntilComplete();
  EXPECT_EQ(ReadBody(client), content);

  ASSERT_EQ(observations_.size(), 1u);
  EXPECT_EQ(observations_[0].partition_key, partition_key_);
  EXPECT_EQ(observations_[0].renderer_process_id, kRendererProcessId);

  clone.reset();
  EXPECT_TRUE(base::test::RunUntil([&] { return !proxy_; }));
}

TEST_F(ProxyURLLoaderFactoryTest, UploadProgressDroppedBeforeAckDoesNotCrash) {
  // Disconnect by dropping the unbound client receiver while an upload-progress
  // ack is pending.
  {
    const GURL url("https://example.com/upload1");
    mojo::PendingRemote<network::mojom::URLLoaderClient> client_remote;
    mojo::PendingReceiver<network::mojom::URLLoaderClient> client_receiver =
        client_remote.InitWithNewPipeAndPassReceiver();
    mojo::Remote<network::mojom::URLLoader> loader =
        LoadWithFactory(proxy_remote_.get(), url, std::move(client_remote));
    upstream_.WaitForRequest(url);
    network::TestURLLoaderFactory::PendingRequest* pending =
        upstream_.GetPendingRequest(0);
    ASSERT_TRUE(pending);

    bool acked = false;
    pending->client->OnUploadProgress(
        10, 100, base::BindLambdaForTesting([&] { acked = true; }));
    pending->client.FlushForTesting();
    EXPECT_FALSE(acked);

    client_receiver.reset();
    EXPECT_TRUE(base::test::RunUntil([&] {
      return proxy_->in_flight_load_count_for_testing() == 0u &&
             !pending->client.is_connected();
    }));
  }

  // Destroy the factory itself while an upload-progress ack is pending.
  const GURL url("https://example.com/upload2");
  mojo::PendingRemote<network::mojom::URLLoaderClient> client_remote;
  mojo::PendingReceiver<network::mojom::URLLoaderClient> client_receiver =
      client_remote.InitWithNewPipeAndPassReceiver();
  mojo::Remote<network::mojom::URLLoader> loader =
      LoadWithFactory(proxy_remote_.get(), url, std::move(client_remote));
  upstream_.WaitForRequest(url);
  network::TestURLLoaderFactory::PendingRequest* pending =
      upstream_.GetPendingRequest(1);
  ASSERT_TRUE(pending);

  pending->client->OnUploadProgress(10, 100, base::DoNothing());
  pending->client.FlushForTesting();
  proxy_.reset();
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !pending->client.is_connected(); }));
}

TEST_F(ProxyURLLoaderFactoryTest, RendererDisconnectDeletesFactory) {
  proxy_remote_.reset();
  EXPECT_TRUE(base::test::RunUntil([&] { return !proxy_; }));
}

TEST_F(ProxyURLLoaderFactoryTest,
       UpstreamDisconnectResetsRendererPipesAndDeletesFactory) {
  mojo::Remote<network::mojom::URLLoaderFactory> clone;
  proxy_remote_->Clone(clone.BindNewPipeAndPassReceiver());
  proxy_remote_.FlushForTesting();

  upstream_receiver_.reset();
  EXPECT_TRUE(base::test::RunUntil([&] {
    return !proxy_remote_.is_connected() && !clone.is_connected() && !proxy_;
  }));
}

TEST_F(ProxyURLLoaderFactoryTest,
       UpstreamDisconnectClosesRendererPipesWhileLoadFinishes) {
  mojo::Remote<network::mojom::URLLoaderFactory> clone;
  proxy_remote_->Clone(clone.BindNewPipeAndPassReceiver());
  proxy_remote_.FlushForTesting();

  const GURL url("https://example.com/inflight_upstream_drop.js");
  network::TestURLLoaderClient client;
  mojo::Remote<network::mojom::URLLoader> loader = Load(url, client);
  ASSERT_TRUE(upstream_.IsPending(url.spec()));
  EXPECT_EQ(proxy_->in_flight_load_count_for_testing(), 1u);

  upstream_receiver_.reset();
  EXPECT_TRUE(base::test::RunUntil([&] {
    return !proxy_remote_.is_connected() && !clone.is_connected() &&
           !proxy_->is_connected_for_testing();
  }));
  ASSERT_TRUE(proxy_);
  EXPECT_EQ(proxy_->in_flight_load_count_for_testing(), 1u);

  upstream_.SimulateResponseForPendingRequest(url.spec(), "body");
  client.RunUntilComplete();
  EXPECT_EQ(client.completion_status().error_code, net::OK);
  EXPECT_EQ(ReadBody(client), "body");
  EXPECT_TRUE(base::test::RunUntil([&] { return !proxy_; }));
}

TEST_F(ProxyURLLoaderFactoryTest, ClientDisconnectCleansUpInFlightLoad) {
  const GURL url("https://example.com/canceled.js");
  auto client = std::make_unique<network::TestURLLoaderClient>();
  mojo::Remote<network::mojom::URLLoader> loader = Load(url, *client);
  ASSERT_TRUE(upstream_.IsPending(url.spec()));
  EXPECT_EQ(proxy_->in_flight_load_count_for_testing(), 1u);

  client.reset();
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return proxy_->in_flight_load_count_for_testing() == 0u; }));
  EXPECT_TRUE(proxy_);
}

TEST_F(ProxyURLLoaderFactoryTest,
       UpstreamClientDisconnectCleansUpInFlightLoad) {
  const GURL url("https://example.com/upstream_aborted.js");
  network::TestURLLoaderClient client;
  mojo::Remote<network::mojom::URLLoader> loader = Load(url, client);
  upstream_.WaitForRequest(url);
  network::TestURLLoaderFactory::PendingRequest* pending =
      upstream_.GetPendingRequest(0);
  ASSERT_TRUE(pending);
  EXPECT_EQ(proxy_->in_flight_load_count_for_testing(), 1u);

  pending->client.reset();
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return proxy_->in_flight_load_count_for_testing() == 0u; }));
  client.RunUntilDisconnect();
  EXPECT_FALSE(client.has_received_completion());
  EXPECT_TRUE(proxy_);
}

// The factory stays alive for its in-flight loads after its pipes are closed.
TEST_F(ProxyURLLoaderFactoryTest, FactoryOutlivesPipesWhileLoadsAreInFlight) {
  const GURL url("https://example.com/slow.js");
  network::TestURLLoaderClient client;
  mojo::Remote<network::mojom::URLLoader> loader = Load(url, client);
  ASSERT_TRUE(upstream_.IsPending(url.spec()));
  EXPECT_EQ(proxy_->in_flight_load_count_for_testing(), 1u);

  proxy_remote_.reset();
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !proxy_->is_connected_for_testing(); }));
  ASSERT_TRUE(proxy_);
  EXPECT_EQ(proxy_->in_flight_load_count_for_testing(), 1u);
  ASSERT_TRUE(upstream_.IsPending(url.spec()));

  upstream_.SimulateResponseForPendingRequest(url.spec(), "body");
  client.RunUntilComplete();
  EXPECT_TRUE(base::test::RunUntil([&] { return !proxy_; }));
}

}  // namespace

}  // namespace content
