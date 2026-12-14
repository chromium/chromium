// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/services/resource_broker/proxy_url_loader_factory.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe_utils.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/redirect_info.h"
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

class ProxyURLLoaderFactoryTest : public testing::Test {
 protected:
  void SetUp() override {
    proxy_ = std::make_unique<ProxyURLLoaderFactory>(
        proxy_remote_.BindNewPipeAndPassReceiver(),
        upstream_receiver_.BindNewPipeAndPassRemote(),
        base::BindLambdaForTesting([&](ProxyURLLoaderFactory* factory) {
          EXPECT_EQ(factory, proxy_.get());
          proxy_.reset();
        }));
  }

  static network::mojom::URLResponseHeadPtr ScriptHead(
      net::HttpStatusCode status = net::HTTP_OK) {
    network::mojom::URLResponseHeadPtr head =
        network::CreateURLResponseHead(status);
    head->mime_type = "application/javascript";
    head->response_type = network::mojom::FetchResponseType::kDefault;
    return head;
  }

  mojo::Remote<network::mojom::URLLoader> LoadWithFactory(
      network::mojom::URLLoaderFactory* factory,
      const GURL& url,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client) {
    network::ResourceRequest request;
    request.url = url;
    request.destination = network::mojom::RequestDestination::kScript;
    mojo::Remote<network::mojom::URLLoader> loader;
    factory->CreateLoaderAndStart(
        loader.BindNewPipeAndPassReceiver(), /*request_id=*/0, /*options=*/0,
        request, std::move(client),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
    return loader;
  }

  mojo::Remote<network::mojom::URLLoader> Load(
      const GURL& url,
      network::TestURLLoaderClient& client) {
    return LoadWithFactory(proxy_remote_.get(), url, client.CreateRemote());
  }

  static std::string ReadBody(network::TestURLLoaderClient& client) {
    std::string body;
    EXPECT_TRUE(
        mojo::BlockingCopyToString(client.response_body_release(), &body));
    return body;
  }

  base::test::TaskEnvironment task_environment_;

  network::TestURLLoaderFactory upstream_;
  mojo::Receiver<network::mojom::URLLoaderFactory> upstream_receiver_{
      &upstream_};
  mojo::Remote<network::mojom::URLLoaderFactory> proxy_remote_;
  std::unique_ptr<ProxyURLLoaderFactory> proxy_;
};

TEST_F(ProxyURLLoaderFactoryTest, ResponseIsRelayed) {
  const GURL url("https://example.com/app.js");
  const std::string content = "console.log(1)";
  upstream_.AddResponse(url, ScriptHead(), content,
                        network::URLLoaderCompletionStatus(net::OK));

  network::TestURLLoaderClient client;
  mojo::Remote<network::mojom::URLLoader> loader = Load(url, client);
  client.RunUntilComplete();

  EXPECT_EQ(client.completion_status().error_code, net::OK);
  EXPECT_EQ(client.response_head()->mime_type, "application/javascript");
  EXPECT_EQ(ReadBody(client), content);
}

TEST_F(ProxyURLLoaderFactoryTest, RedirectIsRelayed) {
  const GURL url("https://example.com/old.js");
  const GURL final_url("https://example.com/new.js");
  const std::string content = "console.log(2)";

  net::RedirectInfo redirect_info;
  redirect_info.new_url = final_url;
  redirect_info.new_method = "GET";
  redirect_info.status_code = net::HTTP_MOVED_PERMANENTLY;
  network::TestURLLoaderFactory::Redirects redirects;
  redirects.emplace_back(redirect_info, network::CreateURLResponseHead(
                                            net::HTTP_MOVED_PERMANENTLY));
  upstream_.AddResponse(url, ScriptHead(), content,
                        network::URLLoaderCompletionStatus(net::OK),
                        std::move(redirects));

  network::TestURLLoaderClient client;
  mojo::Remote<network::mojom::URLLoader> loader = Load(url, client);
  client.RunUntilRedirectReceived();
  EXPECT_EQ(client.redirect_info().new_url, final_url);
  client.RunUntilComplete();

  EXPECT_EQ(ReadBody(client), content);
}

TEST_F(ProxyURLLoaderFactoryTest, FailureWithoutBodyIsRelayed) {
  const GURL url("https://example.com/missing.js");
  upstream_.AddResponse(url, nullptr, "",
                        network::URLLoaderCompletionStatus(net::ERR_FAILED));

  network::TestURLLoaderClient client;
  mojo::Remote<network::mojom::URLLoader> loader = Load(url, client);
  client.RunUntilComplete();

  EXPECT_EQ(client.completion_status().error_code, net::ERR_FAILED);
}

TEST_F(ProxyURLLoaderFactoryTest, ClonedReceiverSharesFactoryAndRelaysLoads) {
  mojo::Remote<network::mojom::URLLoaderFactory> clone;
  proxy_remote_->Clone(clone.BindNewPipeAndPassReceiver());
  proxy_remote_.FlushForTesting();

  // Closing the original remote leaves the factory alive for the clone.
  proxy_remote_.reset();
  clone.FlushForTesting();
  ASSERT_TRUE(proxy_);
  EXPECT_TRUE(proxy_->is_connected_for_testing());

  const GURL url("https://example.com/cloned.js");
  const std::string content = "console.log(3)";
  upstream_.AddResponse(url, ScriptHead(), content,
                        network::URLLoaderCompletionStatus(net::OK));
  network::TestURLLoaderClient client;
  mojo::Remote<network::mojom::URLLoader> loader =
      LoadWithFactory(clone.get(), url, client.CreateRemote());
  client.RunUntilComplete();
  EXPECT_EQ(ReadBody(client), content);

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
