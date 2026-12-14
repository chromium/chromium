// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/network_service/aw_proxying_url_loader_factory.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "android_webview/browser/aw_contents_io_thread_client.h"
#include "android_webview/browser/http_headers/aw_origin_matched_header.h"
#include "android_webview/browser/network_service/aw_browser_context_io_thread_handle.h"
#include "android_webview/common/aw_features.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/net_errors.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/navigation/preloading_headers.h"
#include "url/gurl.h"

namespace android_webview {

class AwProxyingURLLoaderFactoryTest : public testing::Test {
 public:
  AwProxyingURLLoaderFactoryTest()
      : task_environment_(content::BrowserTaskEnvironment::IO_MAINLOOP),
        test_url_loader_factory_(true) {}

 protected:
  // Creates a proxy factory that forwards to `test_url_loader_factory_`.
  std::unique_ptr<AwProxyingURLLoaderFactory> CreateFactory(
      mojo::Remote<network::mojom::URLLoaderFactory>& proxy_factory_remote,
      mojo::Receiver<network::mojom::URLLoaderFactory>& target_factory_receiver,
      bool block_content_urls,
      std::optional<WebContentsKey> key = std::nullopt,
      content::FrameTreeNodeId frame_tree_node_id = content::FrameTreeNodeId(),
      scoped_refptr<AwContentsIoThreadClient::PendingPopupState>
          pending_popup_state = nullptr) {
    return std::make_unique<AwProxyingURLLoaderFactory>(
        /*cookie_manager=*/std::nullopt, &cookie_access_policy_,
        /*isolation_info=*/std::nullopt, key, frame_tree_node_id,
        proxy_factory_remote.BindNewPipeAndPassReceiver(),
        target_factory_receiver.BindNewPipeAndPassRemote(),
        /*intercept_only=*/false,
        /*is_for_profile_initiated_prefetch=*/false,
        /*security_options=*/std::nullopt,
        /*is_for_network_service=*/true, block_content_urls,
        /*origin_matched_headers=*/
        std::vector<scoped_refptr<AwOriginMatchedHeader>>(),
        /*profile_header_interceptors=*/
        std::vector<
            scoped_refptr<AwHeaderInterceptorStore::InterceptorEntry>>(),
        /*web_contents_header_interceptors=*/
        std::vector<
            scoped_refptr<AwHeaderInterceptorStore::InterceptorEntry>>(),
        /*browser_context_handle=*/nullptr,
        /*navigation_id=*/std::nullopt, std::move(pending_popup_state));
  }

  // Starts a GET request for `url` on a new proxy factory. Returns the
  // request's error code if it completed, or std::nullopt if it was forwarded
  // to the target factory instead.
  std::optional<int> StartRequest(const GURL& url, bool block_content_urls) {
    mojo::Remote<network::mojom::URLLoaderFactory> proxy_factory_remote;
    mojo::Receiver<network::mojom::URLLoaderFactory> target_factory_receiver(
        &test_url_loader_factory_);
    auto factory = CreateFactory(proxy_factory_remote, target_factory_receiver,
                                 block_content_urls);

    network::ResourceRequest request;
    request.url = url;
    request.method = "GET";

    mojo::Remote<network::mojom::URLLoader> loader_remote;
    network::TestURLLoaderClient client;
    proxy_factory_remote->CreateLoaderAndStart(
        loader_remote.BindNewPipeAndPassReceiver(),
        /*request_id=*/1,
        /*options=*/0, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    EXPECT_TRUE(base::test::RunUntil([&]() {
      return client.has_received_completion() ||
             !test_url_loader_factory_.pending_requests()->empty();
    }));
    if (client.has_received_completion()) {
      return client.completion_status().error_code;
    }
    return std::nullopt;
  }

  int FollowRedirect(const GURL& original_url, const GURL& redirect_url) {
    mojo::Remote<network::mojom::URLLoaderFactory> proxy_factory_remote;
    mojo::Receiver<network::mojom::URLLoaderFactory> target_factory_receiver(
        &test_url_loader_factory_);

    auto factory = CreateFactory(proxy_factory_remote, target_factory_receiver,
                                 /*block_content_urls=*/false);

    network::ResourceRequest request;
    request.url = original_url;
    request.method = "GET";

    mojo::Remote<network::mojom::URLLoader> loader_remote;
    network::TestURLLoaderClient client;

    proxy_factory_remote->CreateLoaderAndStart(
        loader_remote.BindNewPipeAndPassReceiver(),
        /*request_id=*/1,
        /*options=*/0, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    if (test_url_loader_factory_.NumPending() != 1) {
      ADD_FAILURE() << "Expected 1 pending request";
      return net::ERR_FAILED;
    }
    network::TestURLLoaderFactory::PendingRequest* pending_request =
        test_url_loader_factory_.GetPendingRequest(0);
    if (!pending_request) {
      ADD_FAILURE() << "Pending request is null";
      return net::ERR_FAILED;
    }

    net::RedirectInfo redirect_info;
    redirect_info.status_code = 302;
    redirect_info.new_url = redirect_url;
    redirect_info.new_method = "GET";

    network::mojom::URLResponseHeadPtr response_head =
        network::mojom::URLResponseHead::New();

    pending_request->client->OnReceiveRedirect(redirect_info,
                                               std::move(response_head));

    client.RunUntilRedirectReceived();
    EXPECT_TRUE(client.has_received_redirect());
    EXPECT_EQ(redirect_url, client.redirect_info().new_url);

    network::HttpRequestHeadersUpdateParams update_params;
    loader_remote->FollowRedirect(std::move(update_params), redirect_url);

    bool condition_met = base::test::RunUntil([&]() {
      return client.has_received_completion() ||
             (pending_request->test_url_loader &&
              !pending_request->test_url_loader->follow_redirect_params()
                   .empty());
    });
    EXPECT_TRUE(condition_met);

    if (pending_request->test_url_loader &&
        !pending_request->test_url_loader->follow_redirect_params().empty()) {
      pending_request->client->OnReceiveResponse(
          network::mojom::URLResponseHead::New(),
          mojo::ScopedDataPipeConsumerHandle(), std::nullopt);
      pending_request->client->OnComplete(
          network::URLLoaderCompletionStatus(net::OK));
    }

    client.RunUntilComplete();
    return client.completion_status().error_code;
  }

  static network::ResourceRequest MakeGetRequest(const GURL& url) {
    network::ResourceRequest request;
    request.url = url;
    request.method = "GET";
    return request;
  }

  content::BrowserTaskEnvironment task_environment_;
  AwCookieAccessPolicy cookie_access_policy_;
  network::TestURLLoaderFactory test_url_loader_factory_;
};

TEST_F(AwProxyingURLLoaderFactoryTest, BlocksUnsafeRedirectToContentUrl) {
  EXPECT_EQ(net::ERR_UNSAFE_REDIRECT,
            FollowRedirect(GURL("http://example.com"),
                           GURL("content://com.example.provider/file")));
}

TEST_F(AwProxyingURLLoaderFactoryTest, BlocksUnsafeRedirectToFile) {
  EXPECT_EQ(net::ERR_UNSAFE_REDIRECT,
            FollowRedirect(GURL("http://example.com"),
                           GURL("file:///android_asset/test.html")));
}

TEST_F(AwProxyingURLLoaderFactoryTest, AllowsSafeRedirectToFile) {
  EXPECT_EQ(net::OK,
            FollowRedirect(GURL("file:///foo/bar"), GURL("file:///foo/baz")));
}

TEST_F(AwProxyingURLLoaderFactoryTest, AllowsSafeRedirect) {
  EXPECT_EQ(net::OK, FollowRedirect(GURL("http://example.com"),
                                    GURL("http://otherexample.com")));
}

TEST_F(AwProxyingURLLoaderFactoryTest,
       ShouldSkipInterceptForPrefetch_ProfileInitiated) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kWebViewSkipInterceptsForPrefetch);

  network::ResourceRequest request;
  request.headers.SetHeader(blink::kSecPurposeHeaderName,
                            blink::kSecPurposePrefetchHeaderValue);

  EXPECT_TRUE(AwProxyingURLLoaderFactory::ShouldSkipInterceptForPrefetch(
      request, /*is_for_profile_initiated_prefetch=*/true));
}

TEST_F(AwProxyingURLLoaderFactoryTest,
       ShouldSkipInterceptForPrefetch_ProfileInitiatedPrerender) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kWebViewSkipInterceptsForPrefetch);

  // A prerender request must still go through shouldInterceptRequest.
  network::ResourceRequest request;
  request.headers.SetHeader(blink::kSecPurposeHeaderName,
                            blink::kSecPurposePrefetchPrerenderHeaderValue);

  EXPECT_FALSE(AwProxyingURLLoaderFactory::ShouldSkipInterceptForPrefetch(
      request, /*is_for_profile_initiated_prefetch=*/true));
}

TEST_F(AwProxyingURLLoaderFactoryTest,
       ShouldSkipInterceptForPrefetch_NonPrefetchFactory) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kWebViewSkipInterceptsForPrefetch);

  // A request that carries a `Sec-Purpose: prefetch` header but did not come
  // through a profile-initiated prefetch factory (for example a service worker
  // or shared worker subresource factory) must still go through
  // shouldInterceptRequest.
  network::ResourceRequest request;
  request.headers.SetHeader(blink::kSecPurposeHeaderName,
                            blink::kSecPurposePrefetchHeaderValue);

  EXPECT_FALSE(AwProxyingURLLoaderFactory::ShouldSkipInterceptForPrefetch(
      request, /*is_for_profile_initiated_prefetch=*/false));
}

TEST_F(AwProxyingURLLoaderFactoryTest,
       ShouldSkipInterceptForPrefetch_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kWebViewSkipInterceptsForPrefetch);

  network::ResourceRequest request;
  request.headers.SetHeader(blink::kSecPurposeHeaderName,
                            blink::kSecPurposePrefetchHeaderValue);

  EXPECT_FALSE(AwProxyingURLLoaderFactory::ShouldSkipInterceptForPrefetch(
      request, /*is_for_profile_initiated_prefetch=*/true));
}

TEST_F(AwProxyingURLLoaderFactoryTest,
       BlocksContentUrlWhenBlockContentUrlsIsSet) {
  EXPECT_EQ(net::ERR_ACCESS_DENIED,
            StartRequest(GURL("content://com.example.provider/file"),
                         /*block_content_urls=*/true));
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
}

TEST_F(AwProxyingURLLoaderFactoryTest,
       AllowsContentUrlWhenBlockContentUrlsIsNotSet) {
  // std::nullopt means that the request was not blocked and reached the target
  // factory after the non-existent provider failed to open.
  EXPECT_EQ(std::nullopt,
            StartRequest(GURL("content://com.example.provider/file"),
                         /*block_content_urls=*/false));
}

TEST_F(AwProxyingURLLoaderFactoryTest,
       ForwardsHttpUrlWhenBlockContentUrlsIsSet) {
  // std::nullopt means that the request reached the target factory.
  EXPECT_EQ(std::nullopt, StartRequest(GURL("http://example.com"),
                                       /*block_content_urls=*/true));
}

TEST_F(AwProxyingURLLoaderFactoryTest,
       PendingPopupAbortsOnResolveWithoutClient) {
  auto state =
      base::MakeRefCounted<AwContentsIoThreadClient::PendingPopupState>();
  mojo::Remote<network::mojom::URLLoaderFactory> proxy_factory_remote;
  mojo::Receiver<network::mojom::URLLoaderFactory> target_factory_receiver(
      &test_url_loader_factory_);
  auto factory =
      CreateFactory(proxy_factory_remote, target_factory_receiver,
                    /*block_content_urls=*/false, WebContentsKey::Create(),
                    content::FrameTreeNodeId(1), state);

  mojo::Remote<network::mojom::URLLoader> loader_1;
  network::TestURLLoaderClient client_1;
  proxy_factory_remote->CreateLoaderAndStart(
      loader_1.BindNewPipeAndPassReceiver(), /*request_id=*/1,
      /*options=*/0, MakeGetRequest(GURL("http://example.com/1")),
      client_1.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  proxy_factory_remote.FlushForTesting();
  EXPECT_FALSE(client_1.has_received_completion());
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());

  state->ResolveOnIoThread();
  client_1.RunUntilComplete();
  EXPECT_EQ(net::ERR_ABORTED, client_1.completion_status().error_code);

  // Subsequent orphaned requests on the same factory also abort.
  mojo::Remote<network::mojom::URLLoader> loader_2;
  network::TestURLLoaderClient client_2;
  proxy_factory_remote->CreateLoaderAndStart(
      loader_2.BindNewPipeAndPassReceiver(), /*request_id=*/2,
      /*options=*/0, MakeGetRequest(GURL("http://example.com/2")),
      client_2.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  client_2.RunUntilComplete();
  EXPECT_EQ(net::ERR_ABORTED, client_2.completion_status().error_code);
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
}

TEST_F(AwProxyingURLLoaderFactoryTest,
       PendingPopupDropsDisconnectedDeferredRequest) {
  auto state =
      base::MakeRefCounted<AwContentsIoThreadClient::PendingPopupState>();
  mojo::Remote<network::mojom::URLLoaderFactory> proxy_factory_remote;
  mojo::Receiver<network::mojom::URLLoaderFactory> target_factory_receiver(
      &test_url_loader_factory_);
  AwProxyingURLLoaderFactory::CreateProxy(
      mojo::NullRemote(), &cookie_access_policy_,
      /*isolation_info=*/std::nullopt, WebContentsKey::Create(),
      content::FrameTreeNodeId(1),
      proxy_factory_remote.BindNewPipeAndPassReceiver(),
      target_factory_receiver.BindNewPipeAndPassRemote(),
      /*is_for_profile_initiated_prefetch=*/false,
      /*security_options=*/std::nullopt,
      /*is_for_network_service=*/true,
      /*block_content_urls=*/false,
      /*origin_matched_headers=*/{},
      /*profile_header_interceptors=*/{},
      /*web_contents_header_interceptors=*/{},
      /*browser_context_handle=*/nullptr,
      /*navigation_id=*/std::nullopt, state);

  bool factory_destroyed = false;
  base::RunLoop factory_destroyed_loop;
  target_factory_receiver.set_disconnect_handler(
      base::BindLambdaForTesting([&]() {
        factory_destroyed = true;
        factory_destroyed_loop.Quit();
      }));

  mojo::Remote<network::mojom::URLLoader> loader_1;
  network::TestURLLoaderClient client_1;
  proxy_factory_remote->CreateLoaderAndStart(
      loader_1.BindNewPipeAndPassReceiver(), /*request_id=*/1,
      /*options=*/0, MakeGetRequest(GURL("http://example.com/1")),
      client_1.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  mojo::Remote<network::mojom::URLLoader> loader_2;
  network::TestURLLoaderClient client_2;
  proxy_factory_remote->CreateLoaderAndStart(
      loader_2.BindNewPipeAndPassReceiver(), /*request_id=*/2,
      /*options=*/0, MakeGetRequest(GURL("http://example.com/2")),
      client_2.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  proxy_factory_remote.FlushForTesting();
  proxy_factory_remote.reset();

  base::RunLoop loader_1_disconnected_loop;
  loader_1.set_disconnect_handler(loader_1_disconnected_loop.QuitClosure());
  client_1.Unbind();
  loader_1_disconnected_loop.Run();

  // The second deferred request and the self-owned factory stay alive.
  EXPECT_TRUE(loader_2.is_connected());
  EXPECT_FALSE(factory_destroyed);

  // Disconnecting the last deferred client with no receivers deletes the
  // factory and unsubscribes it before popup resolution.
  client_2.Unbind();
  factory_destroyed_loop.Run();
  EXPECT_TRUE(factory_destroyed);
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());

  state->ResolveOnIoThread();
}

TEST_F(AwProxyingURLLoaderFactoryTest,
       PendingPopupCapsDeferredRequestsPerPopup) {
  auto state =
      base::MakeRefCounted<AwContentsIoThreadClient::PendingPopupState>();
  const WebContentsKey key = WebContentsKey::Create();
  mojo::Remote<network::mojom::URLLoaderFactory> proxy_1;
  mojo::Receiver<network::mojom::URLLoaderFactory> target_1(
      &test_url_loader_factory_);
  auto factory_1 = CreateFactory(proxy_1, target_1,
                                 /*block_content_urls=*/false, key,
                                 content::FrameTreeNodeId(1), state);

  mojo::Remote<network::mojom::URLLoaderFactory> proxy_2;
  mojo::Receiver<network::mojom::URLLoaderFactory> target_2(
      &test_url_loader_factory_);
  auto factory_2 = CreateFactory(proxy_2, target_2,
                                 /*block_content_urls=*/false, key,
                                 content::FrameTreeNodeId(2), state);

  constexpr size_t kCap =
      AwContentsIoThreadClient::PendingPopupState::kMaxDeferredRequests;
  std::vector<mojo::Remote<network::mojom::URLLoader>> loaders(kCap);
  std::vector<std::unique_ptr<network::TestURLLoaderClient>> clients;
  clients.reserve(kCap);
  for (size_t i = 0; i < kCap; ++i) {
    clients.push_back(std::make_unique<network::TestURLLoaderClient>());
    auto& proxy = (i < kCap / 2) ? proxy_1 : proxy_2;
    proxy->CreateLoaderAndStart(
        loaders[i].BindNewPipeAndPassReceiver(),
        /*request_id=*/static_cast<int32_t>(i + 1),
        /*options=*/0, MakeGetRequest(GURL("http://example.com")),
        clients.back()->CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  }
  proxy_1.FlushForTesting();
  proxy_2.FlushForTesting();
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());

  // The next request on either factory exceeds the shared per-popup cap.
  mojo::Remote<network::mojom::URLLoader> overflow_loader;
  network::TestURLLoaderClient overflow_client;
  proxy_2->CreateLoaderAndStart(
      overflow_loader.BindNewPipeAndPassReceiver(),
      /*request_id=*/static_cast<int32_t>(kCap + 1),
      /*options=*/0, MakeGetRequest(GURL("http://example.com")),
      overflow_client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  overflow_client.RunUntilComplete();
  EXPECT_EQ(net::ERR_INSUFFICIENT_RESOURCES,
            overflow_client.completion_status().error_code);

  // Disconnecting a client on factory 1 frees a slot for factory 2.
  base::RunLoop slot_freed_loop;
  loaders[0].set_disconnect_handler(slot_freed_loop.QuitClosure());
  clients[0]->Unbind();
  slot_freed_loop.Run();

  mojo::Remote<network::mojom::URLLoader> replacement_loader;
  network::TestURLLoaderClient replacement_client;
  proxy_2->CreateLoaderAndStart(
      replacement_loader.BindNewPipeAndPassReceiver(),
      /*request_id=*/static_cast<int32_t>(kCap + 2),
      /*options=*/0, MakeGetRequest(GURL("http://example.com")),
      replacement_client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  proxy_2.FlushForTesting();
  EXPECT_FALSE(replacement_client.has_received_completion());

  state->ResolveOnIoThread();
  replacement_client.RunUntilComplete();
  EXPECT_EQ(net::ERR_ABORTED,
            replacement_client.completion_status().error_code);
  for (size_t i = 1; i < clients.size(); ++i) {
    clients[i]->RunUntilComplete();
    EXPECT_EQ(net::ERR_ABORTED, clients[i]->completion_status().error_code);
  }
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
}

}  // namespace android_webview
