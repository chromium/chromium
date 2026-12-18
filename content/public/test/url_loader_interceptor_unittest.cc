// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/test/url_loader_interceptor.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/repeating_test_future.h"
#include "base/test/test_future.h"
#include "content/browser/loader/url_loader_factory_utils.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/net_errors.h"
#include "net/base/request_priority.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace content {
namespace {

constexpr int kTestRendererProcessId = 42;
static_assert(kTestRendererProcessId != network::mojom::kBrowserProcessId);

// Captures each forwarded CreateLoaderAndStart() call without completing it so
// tests can control factory/client disconnects and completion ordering.
class FakeURLLoaderFactory final : public network::mojom::URLLoaderFactory {
 public:
  struct PendingRequest {
    GURL url;
    mojo::PendingReceiver<network::mojom::URLLoader> loader;
    mojo::Remote<network::mojom::URLLoaderClient> client;
  };

  FakeURLLoaderFactory() {
    receivers_.set_disconnect_handler(base::BindRepeating(
        &FakeURLLoaderFactory::OnReceiverDisconnected, base::Unretained(this)));
  }
  FakeURLLoaderFactory(const FakeURLLoaderFactory&) = delete;
  FakeURLLoaderFactory& operator=(const FakeURLLoaderFactory&) = delete;
  ~FakeURLLoaderFactory() override = default;

  mojo::PendingRemote<network::mojom::URLLoaderFactory> BindNewPipe() {
    mojo::PendingRemote<network::mojom::URLLoaderFactory> remote;
    receivers_.Add(this, remote.InitWithNewPipeAndPassReceiver());
    return remote;
  }

  void WaitUntilDisconnected() { ASSERT_TRUE(disconnected_.Wait()); }
  bool is_disconnected() const { return disconnected_.IsReady(); }

  PendingRequest TakeNextRequest() { return requests_.Take(); }

  // network::mojom::URLLoaderFactory:
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override {
    PendingRequest pending;
    pending.url = request.url;
    pending.loader = std::move(loader);
    pending.client.Bind(std::move(client));
    requests_.AddValue(std::move(pending));
  }

  void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver)
      override {
    receivers_.Add(this, std::move(receiver));
  }

 private:
  void OnReceiverDisconnected() {
    if (receivers_.empty() && !disconnected_.IsReady()) {
      disconnected_.SetValue();
    }
  }

  mojo::ReceiverSet<network::mojom::URLLoaderFactory> receivers_;
  base::test::TestFuture<void> disconnected_;
  base::test::RepeatingTestFuture<PendingRequest> requests_;
};

class NoopURLLoader final : public network::mojom::URLLoader {
 public:
  explicit NoopURLLoader(
      mojo::PendingReceiver<network::mojom::URLLoader> receiver)
      : receiver_(this, std::move(receiver)) {
    receiver_.set_disconnect_handler(disconnected_.GetCallback());
  }

  void WaitUntilDisconnected() { ASSERT_TRUE(disconnected_.Wait()); }

  // network::mojom::URLLoader:
  void FollowRedirect(
      network::HttpRequestHeadersUpdateParams headers_update_params,
      const std::optional<GURL>& new_url) override {}
  void SetPriority(net::RequestPriority priority,
                   int32_t intra_priority_value) override {}

 private:
  mojo::Receiver<network::mojom::URLLoader> receiver_;
  base::test::TestFuture<void> disconnected_;
};

void StartRequest(network::mojom::URLLoaderFactory* factory,
                  const GURL& url,
                  mojo::PendingRemote<network::mojom::URLLoader>* loader,
                  network::TestURLLoaderClient* client) {
  network::ResourceRequest request;
  request.url = url;
  factory->CreateLoaderAndStart(
      loader->InitWithNewPipeAndPassReceiver(), /*request_id=*/0,
      network::mojom::kURLLoadOptionNone, request, client->CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
}

class URLLoaderInterceptorUnitTest : public testing::Test {
 protected:
  void SetUp() override {
    auto on_complete = base::BindPostTaskToCurrentDefault(
        base::BindRepeating(&URLLoaderInterceptorUnitTest::RecordCompletion,
                            weak_factory_.GetWeakPtr()));
    interceptor_ = std::make_unique<URLLoaderInterceptor>(
        base::BindRepeating(
            [](URLLoaderInterceptor::RequestParams* params) { return false; }),
        base::BindRepeating(
            [](base::RepeatingCallback<void(
                   GURL, network::URLLoaderCompletionStatus)> cb,
               const GURL& url,
               const network::URLLoaderCompletionStatus& status) {
              cb.Run(url, status);
            },
            std::move(on_complete)));
  }

  void TearDown() override { interceptor_.reset(); }

  mojo::Remote<network::mojom::URLLoaderFactory> CreateInterceptedFactory(
      FakeURLLoaderFactory& upstream_factory) {
    return mojo::Remote<network::mojom::URLLoaderFactory>(
        url_loader_factory::CreatePendingRemote(
            ContentBrowserClient::URLLoaderFactoryType::kWorkerMainResource,
            url_loader_factory::TerminalParams::ForNonNetwork(
                upstream_factory.BindNewPipe(), kTestRendererProcessId)));
  }

  void FlushIOAndUI() {
    task_environment_.RunIOThreadUntilIdle();
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void RecordCompletion(GURL url, network::URLLoaderCompletionStatus status) {
    completions_.AddValue(std::move(url), std::move(status));
  }

  BrowserTaskEnvironment task_environment_{
      BrowserTaskEnvironment::REAL_IO_THREAD};
  base::test::RepeatingTestFuture<GURL, network::URLLoaderCompletionStatus>
      completions_;
  std::unique_ptr<URLLoaderInterceptor> interceptor_;
  base::WeakPtrFactory<URLLoaderInterceptorUnitTest> weak_factory_{this};
};

TEST_F(URLLoaderInterceptorUnitTest,
       CompletionDeliveredAfterFactoryDisconnects) {
  const GURL kUrl("https://a.test/worker.js");
  FakeURLLoaderFactory upstream_factory;
  auto factory = CreateInterceptedFactory(upstream_factory);

  mojo::PendingRemote<network::mojom::URLLoader> loader;
  network::TestURLLoaderClient client;
  StartRequest(factory.get(), kUrl, &loader, &client);

  auto pending = upstream_factory.TakeNextRequest();
  EXPECT_EQ(kUrl, pending.url);

  // Closing the intercepted factory should immediately drop the upstream
  // factory remote while keeping the in-flight loader's client interceptor
  // alive until the upstream loader closes its client remote.
  factory.reset();
  upstream_factory.WaitUntilDisconnected();
  FlushIOAndUI();

  pending.client.FlushForTesting();
  EXPECT_TRUE(pending.client.is_connected());

  pending.client->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_ABORTED));
  pending.client.reset();

  auto [completed_url, completed_status] = completions_.Take();
  EXPECT_EQ(kUrl, completed_url);
  EXPECT_EQ(net::ERR_ABORTED, completed_status.error_code);

  client.RunUntilComplete();
  EXPECT_EQ(net::ERR_ABORTED, client.completion_status().error_code);
  client.RunUntilDisconnect();
}

TEST_F(URLLoaderInterceptorUnitTest,
       CompletionDeliveredAfterFactoryAndClientDisconnect) {
  const GURL kUrl("https://a.test/redirect_worker.js");
  FakeURLLoaderFactory upstream_factory;
  auto factory = CreateInterceptedFactory(upstream_factory);

  mojo::PendingRemote<network::mojom::URLLoader> loader;
  network::TestURLLoaderClient client;
  StartRequest(factory.get(), kUrl, &loader, &client);

  auto pending = upstream_factory.TakeNextRequest();
  NoopURLLoader upstream_loader(std::move(pending.loader));

  // Mirror WorkerScriptLoader::CommitCompleted(): the caller resets its
  // URLLoaderClient receiver, drops the URLLoader remote, and deletes its
  // single-use URLLoaderFactory before the upstream loader observes the
  // disconnect and emits OnComplete(net::ERR_ABORTED).
  client.Unbind();
  loader.reset();
  factory.reset();

  upstream_factory.WaitUntilDisconnected();
  upstream_loader.WaitUntilDisconnected();
  FlushIOAndUI();

  pending.client->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_ABORTED));
  pending.client.reset();

  auto [completed_url, completed_status] = completions_.Take();
  EXPECT_EQ(kUrl, completed_url);
  EXPECT_EQ(net::ERR_ABORTED, completed_status.error_code);
}

TEST_F(URLLoaderInterceptorUnitTest,
       OriginalFactoryDisconnectsOnlyAfterAllClonedFactoriesClose) {
  const GURL kUrl("https://a.test/cloned.js");
  FakeURLLoaderFactory upstream_factory;
  auto factory = CreateInterceptedFactory(upstream_factory);

  mojo::Remote<network::mojom::URLLoaderFactory> cloned_factory;
  factory->Clone(cloned_factory.BindNewPipeAndPassReceiver());
  cloned_factory.FlushForTesting();

  mojo::PendingRemote<network::mojom::URLLoader> loader;
  network::TestURLLoaderClient client;
  StartRequest(factory.get(), kUrl, &loader, &client);
  auto pending = upstream_factory.TakeNextRequest();

  factory.reset();
  cloned_factory.FlushForTesting();
  FlushIOAndUI();
  EXPECT_FALSE(upstream_factory.is_disconnected());

  cloned_factory.reset();
  upstream_factory.WaitUntilDisconnected();
  FlushIOAndUI();

  pending.client->OnComplete(network::URLLoaderCompletionStatus(net::OK));
  pending.client.reset();

  auto [completed_url, completed_status] = completions_.Take();
  EXPECT_EQ(kUrl, completed_url);
  EXPECT_EQ(net::OK, completed_status.error_code);
  client.RunUntilComplete();
  EXPECT_EQ(net::OK, client.completion_status().error_code);
}

TEST_F(URLLoaderInterceptorUnitTest,
       MultipleInFlightLoadersCompleteAfterFactoryDisconnects) {
  const GURL kUrl1("https://a.test/first.js");
  const GURL kUrl2("https://a.test/second.js");
  FakeURLLoaderFactory upstream_factory;
  auto factory = CreateInterceptedFactory(upstream_factory);

  mojo::PendingRemote<network::mojom::URLLoader> loader1;
  network::TestURLLoaderClient client1;
  StartRequest(factory.get(), kUrl1, &loader1, &client1);
  auto pending1 = upstream_factory.TakeNextRequest();

  mojo::PendingRemote<network::mojom::URLLoader> loader2;
  network::TestURLLoaderClient client2;
  StartRequest(factory.get(), kUrl2, &loader2, &client2);
  auto pending2 = upstream_factory.TakeNextRequest();

  factory.reset();
  upstream_factory.WaitUntilDisconnected();
  FlushIOAndUI();

  // Completing and closing the first loader must release its client interceptor
  // without tearing down the second in-flight loader.
  pending1.client->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_FAILED));
  pending1.client.reset();

  auto [url1, status1] = completions_.Take();
  EXPECT_EQ(kUrl1, url1);
  EXPECT_EQ(net::ERR_FAILED, status1.error_code);
  client1.RunUntilComplete();
  client1.RunUntilDisconnect();
  FlushIOAndUI();

  pending2.client->OnComplete(network::URLLoaderCompletionStatus(net::OK));
  pending2.client.reset();

  auto [url2, status2] = completions_.Take();
  EXPECT_EQ(kUrl2, url2);
  EXPECT_EQ(net::OK, status2.error_code);
  client2.RunUntilComplete();
  EXPECT_EQ(net::OK, client2.completion_status().error_code);
  client2.RunUntilDisconnect();
}

TEST_F(URLLoaderInterceptorUnitTest,
       DestroyingInterceptorDisconnectsInFlightLoaderAfterFactoryDisconnects) {
  const GURL kUrl("https://a.test/pending.js");
  FakeURLLoaderFactory upstream_factory;
  auto factory = CreateInterceptedFactory(upstream_factory);

  mojo::PendingRemote<network::mojom::URLLoader> loader;
  network::TestURLLoaderClient client;
  StartRequest(factory.get(), kUrl, &loader, &client);
  auto pending = upstream_factory.TakeNextRequest();

  base::test::TestFuture<void> upstream_client_disconnected;
  pending.client.set_disconnect_handler(
      upstream_client_disconnected.GetCallback());

  factory.reset();
  upstream_factory.WaitUntilDisconnected();
  FlushIOAndUI();

  interceptor_.reset();
  EXPECT_TRUE(upstream_client_disconnected.Wait());
  client.RunUntilDisconnect();
}

}  // namespace
}  // namespace content
