// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/loader/keep_alive_url_loader_service.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browsing_data_filter_builder.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/common/content_client.h"
#include "content/public/test/test_utils.h"
#include "content/test/navigation_simulator_impl.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/functions.h"
#include "net/base/net_errors.h"
#include "net/base/network_isolation_key.h"
#include "net/base/request_priority.h"
#include "net/base/schemeful_site.h"
#include "net/http/http_request_headers.h"
#include "net/net_buildflags.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/data_decoder/public/cpp/test_support/in_process_data_decoder.h"
#include "services/network/public/cpp/content_security_policy/content_security_policy.h"
#include "services/network/public/cpp/parsed_headers.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/ip_address_space.mojom.h"
#include "services/network/public/mojom/referrer_policy.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/loader/fetch_later.mojom.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom-shared.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
#include "base/functional/callback.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "net/device_bound_sessions/deletion_reason.h"
#include "net/device_bound_sessions/session_key.h"
#include "services/network/public/mojom/device_bound_sessions.mojom-test-utils.h"
#include "services/network/test/test_network_context.h"
#endif

namespace content {
namespace {

using testing::_;
using testing::Contains;
using testing::ElementsAre;
using testing::Eq;
using testing::IsEmpty;
using testing::Not;
using testing::SizeIs;
using testing::WithArg;

constexpr char kTestRequestUrl[] = "https://example.test";
constexpr char kTestResponseHeaderName[] = "My-Test-Header";
constexpr char kTestResponseHeaderValue[] = "my-test-value";
constexpr char kTestRedirectRequestUrl[] = "https://redirect.test";
constexpr char kTestUnSafeRedirectRequestUrl[] = "about:blank";
constexpr char kTestViolatingCSPRedirectRequestUrl[] =
    "https://violate-csp.test";

// Mock a receiver URLLoaderClient that may exist in renderer.
class MockReceiverURLLoaderClient : public network::mojom::URLLoaderClient {
 public:
  MockReceiverURLLoaderClient() = default;
  MockReceiverURLLoaderClient(const MockReceiverURLLoaderClient&) = delete;
  MockReceiverURLLoaderClient& operator=(const MockReceiverURLLoaderClient&) =
      delete;
  ~MockReceiverURLLoaderClient() override {
    if (receiver_.is_bound()) {
      // Flush the pipe to make sure there aren't any lingering events.
      receiver_.FlushForTesting();
    }
  }

  mojo::PendingRemote<network::mojom::URLLoaderClient>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // Note that this also unbinds the receiver.
  void ResetReceiver() { receiver_.reset(); }

  // `network::mojom::URLLoaderClient` overrides:
  MOCK_METHOD1(OnReceiveEarlyHints, void(network::mojom::EarlyHintsPtr));
  MOCK_METHOD3(OnReceiveResponse,
               void(network::mojom::URLResponseHeadPtr,
                    mojo::ScopedDataPipeConsumerHandle,
                    std::optional<mojo_base::BigBuffer>));
  MOCK_METHOD2(OnReceiveRedirect,
               void(const net::RedirectInfo&,
                    network::mojom::URLResponseHeadPtr));
  MOCK_METHOD3(OnUploadProgress,
               void(int64_t, int64_t, base::OnceCallback<void()>));
  MOCK_METHOD1(OnTransferSizeUpdated, void(int32_t));
  MOCK_METHOD1(OnComplete, void(const network::URLLoaderCompletionStatus&));

 private:
  mojo::Receiver<network::mojom::URLLoaderClient> receiver_{this};
};

// Fakes a URLLoaderFactory that may exist in renderer, which only delegates to
// `remote_url_loader_factory`.
class FakeRemoteURLLoaderFactory {
 public:
  static constexpr int kRequestId = 1;

  FakeRemoteURLLoaderFactory() = default;
  FakeRemoteURLLoaderFactory(const FakeRemoteURLLoaderFactory&) = delete;
  FakeRemoteURLLoaderFactory& operator=(const FakeRemoteURLLoaderFactory&) =
      delete;
  ~FakeRemoteURLLoaderFactory() = default;

  mojo::PendingReceiver<network::mojom::URLLoaderFactory>
  BindNewPipeAndPassReceiver() {
    return remote_url_loader_factory.BindNewPipeAndPassReceiver();
  }

  // Binds `remote_url_loader` to a new URLLoader.
  void CreateLoaderAndStart(
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      bool expect_success = true) {
    remote_url_loader_factory->CreateLoaderAndStart(
        remote_url_loader.BindNewPipeAndPassReceiver(),
        /*request_id=*/kRequestId, /*options=*/0, request, std::move(client),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
    remote_url_loader_factory.FlushForTesting();
    ASSERT_EQ(remote_url_loader.is_connected(), expect_success);
  }

  bool is_remote_url_loader_connected() {
    return remote_url_loader.is_connected();
  }
  void reset_remote_url_loader() { remote_url_loader.reset(); }
  void SetPriority(net::RequestPriority priority, int intra_priority_value) {
    remote_url_loader->SetPriority(priority, intra_priority_value);
    remote_url_loader.FlushForTesting();
  }
  void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver) {
    remote_url_loader_factory->Clone(std::move(receiver));
  }
  void FlushForTesting() { remote_url_loader_factory.FlushForTesting(); }

 private:
  mojo::Remote<network::mojom::URLLoaderFactory> remote_url_loader_factory;
  mojo::Remote<network::mojom::URLLoader> remote_url_loader;
};

// Fakes a FetchLaterLoaderFactory that may exist in renderer, which only
// delegates to `remote_fetch_later_loader_factory`.
class FakeRemoteFetchLaterLoaderFactory {
 public:
  FakeRemoteFetchLaterLoaderFactory() = default;
  FakeRemoteFetchLaterLoaderFactory(const FakeRemoteFetchLaterLoaderFactory&) =
      delete;
  FakeRemoteFetchLaterLoaderFactory& operator=(
      const FakeRemoteFetchLaterLoaderFactory&) = delete;
  ~FakeRemoteFetchLaterLoaderFactory() = default;

  mojo::PendingAssociatedReceiver<blink::mojom::FetchLaterLoaderFactory>
  BindNewEndpointAndPassDedicatedReceiver() {
    return remote_fetch_later_loader_factory_
        .BindNewEndpointAndPassDedicatedReceiver();
  }

  // Binds `remote_fetch_later_loader_` to a new URLLoader.
  void CreateLoader(const network::ResourceRequest& request,
                    bool expect_success = true) {
    remote_fetch_later_loader_factory_->CreateLoader(
        remote_fetch_later_loader_.BindNewEndpointAndPassReceiver(),
        /*request_id=*/1, /*options=*/0, request,
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
    remote_fetch_later_loader_factory_.FlushForTesting();
    ASSERT_EQ(remote_fetch_later_loader_.is_connected(), expect_success);
  }

  bool is_remote_fetch_later_loader_connected() {
    return remote_fetch_later_loader_.is_connected();
  }
  void reset_remote_fetch_later_loader() { remote_fetch_later_loader_.reset(); }
  mojo::PendingAssociatedReceiver<blink::mojom::FetchLaterLoaderFactory>
  BindNewEndpointAndPassReceiver() {
    return remote_fetch_later_loader_factory_.BindNewEndpointAndPassReceiver();
  }
  void Clone(
      mojo::PendingAssociatedReceiver<blink::mojom::FetchLaterLoaderFactory>
          receiver) {
    remote_fetch_later_loader_factory_->Clone(std::move(receiver));
  }
  void SendNow() {
    remote_fetch_later_loader_->SendNow();
    remote_fetch_later_loader_.FlushForTesting();
  }
  void FlushForTesting() {
    remote_fetch_later_loader_factory_.FlushForTesting();
  }

 private:
  mojo::AssociatedRemote<blink::mojom::FetchLaterLoaderFactory>
      remote_fetch_later_loader_factory_;
  mojo::AssociatedRemote<blink::mojom::FetchLaterLoader>
      remote_fetch_later_loader_;
};

class ConfigurableURLLoaderThrottle final : public blink::URLLoaderThrottle {
 public:
  explicit ConfigurableURLLoaderThrottle(bool deferring = false,
                                         bool canceling_before_start = false,
                                         bool canceling_before_redirect = false)
      : deferring_(deferring),
        canceling_before_start_(canceling_before_start),
        canceling_before_redirect_(canceling_before_redirect) {}

  ~ConfigurableURLLoaderThrottle() override = default;
  // Not copyable.
  ConfigurableURLLoaderThrottle(const ConfigurableURLLoaderThrottle&) = delete;
  ConfigurableURLLoaderThrottle& operator=(
      const ConfigurableURLLoaderThrottle&) = delete;

  // blink::URLLoaderThrottle overrides:
  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    will_start_request_called_ = true;
    *defer = deferring_;
    if (canceling_before_start_) {
      delegate()->CancelWithError(net::ERR_ABORTED);
    }
  }
  void WillRedirectRequest(
      net::RedirectInfo* redirect_info,
      const network::mojom::URLResponseHead& /* response_head */,
      bool* defer,
      network::HttpRequestHeadersUpdateParams* headers_update_params) override {
    will_redirect_request_called_ = true;
    *defer = deferring_;
    if (canceling_before_redirect_) {
      delegate()->CancelWithError(net::ERR_ABORTED);
    }
  }
  void WillProcessResponse(const GURL& response_url_,
                           network::mojom::URLResponseHead* response_head,
                           bool* defer) override {
    will_process_response_called_ = true;
    *defer = deferring_;
  }

  bool will_start_request_called() const { return will_start_request_called_; }
  bool will_redirect_request_called() const {
    return will_redirect_request_called_;
  }
  bool will_process_response_called() const {
    return will_process_response_called_;
  }

  Delegate* delegate() { return delegate_; }

 private:
  bool will_start_request_called_ = false;
  bool will_redirect_request_called_ = false;
  bool will_process_response_called_ = false;

  const bool deferring_;
  const bool canceling_before_start_;
  const bool canceling_before_redirect_;
};

// Returns true if `arg` has a header of the given `name` and `value`.
// `arg` is an `network::mojom::URLResponseHeadPtr`.
MATCHER_P2(ResponseHasHeader,
           name,
           value,
           base::StringPrintf("Response has %sheader[%s=%s]",
                              negation ? "no " : "",
                              name,
                              value)) {
  return arg->headers->HasHeaderValue(name, value);
}

network::ResourceRequest CreateFetchLaterResourceRequest(const GURL& url) {
  network::ResourceRequest request;
  request.url = url;
  request.keepalive = true;
  request.is_fetch_later_api = true;
  request.resource_type = static_cast<int>(blink::mojom::ResourceType::kXhr);
  return request;
}

network::ResourceRequest CreateResourceRequest(
    const GURL& url,
    bool keepalive = true,
    bool is_trusted = false,
    std::optional<network::mojom::RedirectMode> redirect_mode = std::nullopt) {
  network::ResourceRequest request;
  request.url = url;
  request.keepalive = keepalive;
  request.resource_type = static_cast<int>(blink::mojom::ResourceType::kXhr);
  if (is_trusted) {
    request.trusted_params = network::ResourceRequest::TrustedParams();
  }
  if (redirect_mode) {
    request.redirect_mode = *redirect_mode;
  }
  return request;
}

network::mojom::URLResponseHeadPtr CreateResponseHead(
    const std::vector<std::pair<std::string, std::string>>& extra_headers =
        {}) {
  auto response = network::mojom::URLResponseHead::New();
  net::HttpResponseHeaders::Builder builder({1, 1}, "200 OK");
  for (const auto& [name, value] : extra_headers) {
    builder.AddHeader(name, value);
  }
  response->headers = builder.Build();
  return response;
}

net::RedirectInfo CreateRedirectInfo(const GURL& new_url) {
  net::RedirectInfo redirect_info;
  redirect_info.new_method = "GET";
  redirect_info.new_url = new_url;
  redirect_info.status_code = 301;
  return redirect_info;
}

network::mojom::EarlyHintsPtr CreateEarlyHints(
    const GURL& url,
    const std::vector<std::pair<std::string, std::string>>& extra_headers =
        {}) {
  auto response_headers =
      base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK\n");
  for (const auto& header : extra_headers) {
    response_headers->SetHeader(header.first, header.second);
  }
  return network::mojom::EarlyHints::New(
      network::PopulateParsedHeaders(response_headers.get(), url),
      network::mojom::ReferrerPolicy::kDefault,
      network::mojom::IPAddressSpace::kPublic);
}

}  // namespace

class KeepAliveURLLoaderServiceTestBase : public RenderViewHostTestHarness {
 public:
  KeepAliveURLLoaderServiceTestBase()
      : RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

 protected:
  void SetUp() override {
    network_url_loader_factory_ =
        std::make_unique<network::TestURLLoaderFactory>(
            /*observe_loader_requests=*/true);
    RenderViewHostTestHarness::SetUp();

    test_web_contents()->NavigateAndCommit(GURL("https://example.com"));

    // Start a navigation but don't commit just yet, since we want to inject the
    // context created in `BindKeepAliveURLLoaderFactory()`.
    pending_navigation_ = NavigationSimulatorImpl::CreateBrowserInitiated(
        GURL("https://example.com"), web_contents());
    pending_navigation_->Start();
  }

  void TearDown() override {
    pending_navigation_.reset();
    network_url_loader_factory_ = nullptr;
    loader_service_ = nullptr;
    mojo_bad_message_ = std::nullopt;
    RenderViewHostTestHarness::TearDown();
  }

  void ExpectMojoBadMessage(const std::string& message) {
    EXPECT_EQ(mojo_bad_message_, message);
  }

  NavigationRequest* GetNavigationRequest() {
    return pending_navigation_->GetNavigationHandle();
  }

  // Asks KeepAliveURLLoaderService to bind a KeepAliveURLLoaderFactory to the
  // given `remote_url_loader_factory`, and installs a `connect-src` CSP
  // allowing `allowed_connect_src` on the main RFH.
  // More than one factory can be bound to the same service.
  base::WeakPtr<KeepAliveURLLoaderService::FactoryContext>
  BindKeepAliveURLLoaderFactory(
      FakeRemoteURLLoaderFactory& remote_url_loader_factory,
      std::string_view allowed_connect_src = kTestRedirectRequestUrl) {
    mojo::Remote<network::mojom::URLLoaderFactory> factory;
    network_url_loader_factory().Clone(factory.BindNewPipeAndPassReceiver());
    auto pending_factory =
        std::make_unique<network::WrapperPendingSharedURLLoaderFactory>(
            factory.Unbind());

    // Remote: `remote_url_loader_factory`
    // Receiver: Held in `loader_service_`.
    auto context = loader_service().BindFactory(
        remote_url_loader_factory.BindNewPipeAndPassReceiver(),
        network::SharedURLLoaderFactory::Create(std::move(pending_factory)),
        static_cast<RenderFrameHostImpl*>(main_rfh())
            ->policy_container_host()
            ->Clone());

    // Ensure that the context above is the one used in the NavigationRequest.
    // This is to make sure the OnDidCommitNavigation call that happens during
    // navigation commit below will use the the loader & context that is
    // expected by the test. We no longer call OnDidCommitNavigation manually
    // since if we change RFHs we might not have a PolicyContainerHost or
    // RFH origin yet here, causing problems with tests.
    GetNavigationRequest()->SetKeepAliveURLLoaderFactoryContextForTesting(
        context);
    pending_navigation_->Commit();

    AddConnectSrcCSPToRFH(allowed_connect_src);
    return context;
  }

  network::TestURLLoaderFactory::PendingRequest* GetLastPendingRequest() {
    return &network_url_loader_factory_->pending_requests()->back();
  }

  const std::vector<network::TestURLLoaderFactory::PendingRequest>&
  GetPendingRequests() const {
    return *network_url_loader_factory_->pending_requests();
  }

  void AddConnectSrcCSPToRFH(std::string_view allowed_url) {
    static_cast<RenderFrameHostImpl*>(main_rfh())
        ->policy_container_host()
        ->AddContentSecurityPoliciesForTesting(
            network::ParseContentSecurityPolicies(
                base::StrCat({"connect-src ", allowed_url}),
                network::mojom::ContentSecurityPolicyType::kEnforce,
                network::mojom::ContentSecurityPolicySource::kMeta,
                GURL(kTestRequestUrl)));
  }

  network::TestURLLoaderFactory& network_url_loader_factory() {
    return *network_url_loader_factory_;
  }
  KeepAliveURLLoaderService& loader_service() {
    if (!loader_service_) {
      loader_service_ = std::make_unique<KeepAliveURLLoaderService>(
          static_cast<StoragePartitionImpl*>(
              main_rfh()->GetStoragePartition()));
    }
    return *loader_service_;
  }
  void SetConfigurableThrottleForTesting(bool deferring,
                                         bool canceling_before_start,
                                         bool canceling_before_redirect) {
    loader_service().SetURLLoaderThrottlesGetterForTesting(base::BindRepeating(
        [](bool deferring, bool canceling_before_start,
           bool canceling_before_redirect) {
          std::vector<std::unique_ptr<blink::URLLoaderThrottle>> ret;
          ret.emplace_back(std::make_unique<ConfigurableURLLoaderThrottle>(
              deferring, canceling_before_start, canceling_before_redirect));
          return ret;
        },
        deferring, canceling_before_start, canceling_before_redirect));
  }

  base::test::ScopedFeatureList& feature_list() { return scoped_feature_list_; }

  TestWebContents* test_web_contents() {
    return static_cast<TestWebContents*>(web_contents());
  }

  std::unique_ptr<NavigationSimulatorImpl> pending_navigation_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;

  // Intercepts network facotry requests instead of using production factory.
  std::unique_ptr<network::TestURLLoaderFactory> network_url_loader_factory_ =
      nullptr;
  // The test target.
  std::unique_ptr<KeepAliveURLLoaderService> loader_service_ = nullptr;
  std::optional<std::string> mojo_bad_message_;
  // Intercepts Mojo bad-message error.
  mojo::ScopedDefaultProcessErrorHandlerForTesting mojo_error_handler_{
      base::BindLambdaForTesting([&](const std::string& error) {
        ASSERT_FALSE(mojo_bad_message_.has_value());
        mojo_bad_message_ = error;
      })};
};

class KeepAliveURLLoaderServiceTest : public KeepAliveURLLoaderServiceTestBase {
 protected:
  void SetUp() override {
    feature_list().InitWithFeatures(
        {blink::features::kKeepAliveInBrowserMigration}, {});
    KeepAliveURLLoaderServiceTestBase::SetUp();
  }
};

TEST_F(KeepAliveURLLoaderServiceTest,
       LoadKeepAliveRequestWithInvalidFeatureAndTerminate) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads a keepalive request with invalid feature config:
  base::test::ScopedFeatureList overwritten_feature_list;
  overwritten_feature_list.InitAndDisableFeature(
      blink::features::kKeepAliveInBrowserMigration);
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote(),
      /*expect_success=*/false);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(renderer_loader_factory.is_remote_url_loader_connected());
  ExpectMojoBadMessage(
      "Unexpected call to "
      "KeepAliveURLLoaderFactories::CreateLoaderAndStart()");
}

TEST_F(KeepAliveURLLoaderServiceTest, LoadFetchLaterRequestAndTerminate) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads FetchLater request (which is also keepalive request), but is not
  // allowed with URLLoaderFactory.
  renderer_loader_factory.CreateLoaderAndStart(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote(),
      /*expect_success=*/false);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(renderer_loader_factory.is_remote_url_loader_connected());
  ExpectMojoBadMessage(
      "Unexpected `resource_request.is_fetch_later_api` in "
      "KeepAliveURLLoaderFactories::CreateLoaderAndStart(): must not be set");
}

TEST_F(KeepAliveURLLoaderServiceTest, LoadNonKeepaliveRequestAndTerminate) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads non-keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl), /*keepalive=*/false),
      renderer_loader_client.BindNewPipeAndPassRemote(),
      /*expect_success=*/false);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(renderer_loader_factory.is_remote_url_loader_connected());
  ExpectMojoBadMessage(
      "Unexpected `resource_request` in "
      "KeepAliveURLLoaderFactoriesBase::CreateLoaderAndStart(): "
      "resource_request.keepalive must be true");
}

TEST_F(KeepAliveURLLoaderServiceTest, LoadTrustedRequestAndTerminate) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads trusted keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl), /*keepalive=*/true,
                            /*is_trusted=*/true),
      renderer_loader_client.BindNewPipeAndPassRemote(),
      /*expect_success=*/false);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(renderer_loader_factory.is_remote_url_loader_connected());
  ExpectMojoBadMessage(
      "Unexpected `resource_request` in "
      "KeepAliveURLLoaderFactoriesBase::CreateLoaderAndStart(): "
      "resource_request.trusted_params must not be set");
}

TEST_F(KeepAliveURLLoaderServiceTest,
       LoadRequestWithRetryOptionsWhenFeatureDisabledAndTerminate) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  base::test::ScopedFeatureList overwritten_feature_list;
  overwritten_feature_list.InitAndDisableFeature(blink::features::kFetchRetry);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;

  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote(),
      /*expect_success=*/false);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(renderer_loader_factory.is_remote_url_loader_connected());
  ExpectMojoBadMessage(
      "Unexpected `resource_request` in "
      "KeepAliveURLLoaderFactoriesBase::CreateLoaderAndStart(): "
      "resource_request.fetch_retry_options must not be set when "
      "FetchRetry is disabled");
}

TEST_F(KeepAliveURLLoaderServiceTest,
       LoadRequestWithRetryOptionsWithoutOriginTrialAndTerminate) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;

  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote(),
      /*expect_success=*/false);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(renderer_loader_factory.is_remote_url_loader_connected());
  ExpectMojoBadMessage(
      "Unexpected `resource_request` in "
      "KeepAliveURLLoaderFactoriesBase::CreateLoaderAndStart(): "
      "resource_request.fetch_retry_options must not be set when "
      "FetchRetry is disabled");
}

TEST_F(KeepAliveURLLoaderServiceTest, LoadRequestAfterPageIsUnloaded) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Deletes the current RenderFrameHost and then loads a keepalive request.
  DeleteContents();
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote(),
      /*expect_success=*/true);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 1);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
}

// Verifies that keepalive requests initiated via a cloned `URLLoaderFactory`
// after the initiating document has been unloaded will start the network
// load, but will not forward response data back to the renderer
// `URLLoaderClient`.
TEST_F(KeepAliveURLLoaderServiceTest,
       LoadRequestFromClonedFactoryAfterPageIsUnloaded) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  FakeRemoteURLLoaderFactory cloned_factory;
  renderer_loader_factory.Clone(cloned_factory.BindNewPipeAndPassReceiver());
  renderer_loader_factory.FlushForTesting();

  // Deletes the current RenderFrameHost and then loads a keepalive request
  // from the cloned factory.
  DeleteContents();
  cloned_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote(),
      /*expect_success=*/true);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 1);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // When a response is received, it should not be forwarded to the client
  // since the initiator document has been unloaded.
  EXPECT_CALL(renderer_loader_client, OnReceiveResponse(_, _, _)).Times(0);
  GetLastPendingRequest()->client->OnReceiveResponse(
      CreateResponseHead({{kTestResponseHeaderName, kTestResponseHeaderValue}}),
      /*body=*/{}, std::nullopt);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return loader_service().NumLoadersForTesting() == 0u; }));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
}

// Verifies that cloning a `URLLoaderFactory` after the initiating document
// has been unloaded correctly binds the new factory receiver to the shared
// `FactoryContext`.
TEST_F(KeepAliveURLLoaderServiceTest, CloneFactoryAfterPageIsUnloaded) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Deletes the current RenderFrameHost first before cloning the factory.
  DeleteContents();

  FakeRemoteURLLoaderFactory cloned_factory;
  renderer_loader_factory.Clone(cloned_factory.BindNewPipeAndPassReceiver());
  renderer_loader_factory.FlushForTesting();

  cloned_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote(),
      /*expect_success=*/true);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 1);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // When a response is received, it should not be forwarded to the client
  // since the initiator document has been unloaded.
  EXPECT_CALL(renderer_loader_client, OnReceiveResponse(_, _, _)).Times(0);
  GetLastPendingRequest()->client->OnReceiveResponse(
      CreateResponseHead({{kTestResponseHeaderName, kTestResponseHeaderValue}}),
      /*body=*/{}, std::nullopt);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return loader_service().NumLoadersForTesting() == 0u; }));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
}

// This test initially provides an unbind factory to KeepAliveURLLoaderService.
// After that, provides a bound factory via UpdateFactory.
TEST_F(KeepAliveURLLoaderServiceTest, LoadRequestAfterUpdateFactory) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;

  // First, bind the service with a PendingSharedURLLoaderFactory that connects
  // to nothing.
  auto unbound_factory =
      std::make_unique<network::WrapperPendingSharedURLLoaderFactory>();
  scoped_refptr<PolicyContainerHost> policy_container_host =
      static_cast<RenderFrameHostImpl*>(main_rfh())
          ->policy_container_host()
          ->Clone();
  auto context = loader_service().BindFactory(
      renderer_loader_factory.BindNewPipeAndPassReceiver(),
      network::SharedURLLoaderFactory::Create(std::move(unbound_factory)),
      policy_container_host);
  GetNavigationRequest()->SetKeepAliveURLLoaderFactoryContextForTesting(
      context);
  pending_navigation_->Commit();

  {
    // Load a keepalive request. There should be no network loader created.
    MockReceiverURLLoaderClient renderer_loader_client;
    renderer_loader_factory.CreateLoaderAndStart(
        CreateResourceRequest(GURL(kTestRequestUrl)),
        renderer_loader_client.BindNewPipeAndPassRemote(),
        /*expect_success=*/true);
    EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  }

  // Second, update the service with a PendingSharedURLLoaderFactory that
  // connects to network loader factory as usual.
  renderer_loader_factory.reset_remote_url_loader();
  mojo::Remote<network::mojom::URLLoaderFactory> factory;
  network_url_loader_factory().Clone(factory.BindNewPipeAndPassReceiver());
  auto pending_factory = std::make_unique<blink::PendingURLLoaderFactoryBundle>(
      factory.Unbind(), blink::PendingURLLoaderFactoryBundle::SchemeMap(),
      blink::PendingURLLoaderFactoryBundle::OriginMap(),
      /*local_resource_loader_config=*/nullptr,
      /*bypass_redirect_checks=*/false);
  context->UpdateFactory(
      network::SharedURLLoaderFactory::Create(std::move(pending_factory)));
  {
    MockReceiverURLLoaderClient renderer_loader_client;
    renderer_loader_factory.CreateLoaderAndStart(
        CreateResourceRequest(GURL(kTestRequestUrl)),
        renderer_loader_client.BindNewPipeAndPassRemote(),
        /*expect_success=*/true);
    EXPECT_EQ(network_url_loader_factory().NumPending(), 1);
  }
}

// Verifies that a cloned `URLLoaderFactory` shares its `FactoryContext` with
// the original receiver, ensuring that updates via `UpdateFactory()` apply to
// requests initiated from cloned factory handles.
TEST_F(KeepAliveURLLoaderServiceTest,
       LoadRequestWithClonedFactoryAfterUpdateFactory) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;

  auto unbound_factory =
      std::make_unique<network::WrapperPendingSharedURLLoaderFactory>();
  scoped_refptr<PolicyContainerHost> policy_container_host =
      static_cast<RenderFrameHostImpl*>(main_rfh())
          ->policy_container_host()
          ->Clone();
  auto context = loader_service().BindFactory(
      renderer_loader_factory.BindNewPipeAndPassReceiver(),
      network::SharedURLLoaderFactory::Create(std::move(unbound_factory)),
      policy_container_host);
  GetNavigationRequest()->SetKeepAliveURLLoaderFactoryContextForTesting(
      context);
  pending_navigation_->Commit();

  FakeRemoteURLLoaderFactory cloned_factory;
  renderer_loader_factory.Clone(cloned_factory.BindNewPipeAndPassReceiver());
  renderer_loader_factory.FlushForTesting();

  renderer_loader_factory.reset_remote_url_loader();
  mojo::Remote<network::mojom::URLLoaderFactory> factory;
  network_url_loader_factory().Clone(factory.BindNewPipeAndPassReceiver());
  auto pending_factory = std::make_unique<blink::PendingURLLoaderFactoryBundle>(
      factory.Unbind(), blink::PendingURLLoaderFactoryBundle::SchemeMap(),
      blink::PendingURLLoaderFactoryBundle::OriginMap(),
      /*local_resource_loader_config=*/nullptr,
      /*bypass_redirect_checks=*/false);
  context->UpdateFactory(
      network::SharedURLLoaderFactory::Create(std::move(pending_factory)));

  {
    MockReceiverURLLoaderClient renderer_loader_client;
    cloned_factory.CreateLoaderAndStart(
        CreateResourceRequest(GURL(kTestRequestUrl)),
        renderer_loader_client.BindNewPipeAndPassRemote(),
        /*expect_success=*/true);
    EXPECT_EQ(network_url_loader_factory().NumPending(), 1);
  }
}

TEST_F(KeepAliveURLLoaderServiceTest, ForwardOnReceiveResponse) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // OnReceiveResponse:
  // Expects underlying KeepAliveURLLoader forwards to `renderer_loader_client`.
  EXPECT_CALL(renderer_loader_client,
              OnReceiveResponse(ResponseHasHeader(kTestResponseHeaderName,
                                                  kTestResponseHeaderValue),
                                _, Eq(std::nullopt)))
      .Times(1);
  // Simluates receiving response in the network service.
  GetLastPendingRequest()->client->OnReceiveResponse(
      CreateResponseHead({{kTestResponseHeaderName, kTestResponseHeaderValue}}),
      /*body=*/{}, std::nullopt);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
}

TEST_F(KeepAliveURLLoaderServiceTest,
       OnReceiveResponseAfterRendererIsDisconnected) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Disconnects and unbinds the receiver client & remote loader.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  base::RunLoop().RunUntilIdle();

  // OnReceiveResponse:
  // Disconnected KeepAliveURLLoader is still alive.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnReceiveResponse(_, _, _)).Times(0);
  // Simluates receiving response in the network service.
  GetLastPendingRequest()->client->OnReceiveResponse(
      CreateResponseHead({{kTestResponseHeaderName, kTestResponseHeaderValue}}),
      /*body=*/{}, std::nullopt);
  base::RunLoop().RunUntilIdle();
  // The loader should have been deleted by the service.
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
}

TEST_F(KeepAliveURLLoaderServiceTest, DoNotForwardOnReceiveRedirect) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // OnReceiveRedirect:
  // Expects underlying KeepAliveURLLoader NOT forwards to
  // `renderer_loader_client`: all redirects are processed in browser, and will
  // only be forwarded after request completes/fails.
  EXPECT_CALL(renderer_loader_client,
              OnReceiveRedirect(_, ResponseHasHeader(kTestResponseHeaderName,
                                                     kTestResponseHeaderValue)))
      .Times(0);
  // Simluates receiving redirect in the network service.
  GetLastPendingRequest()->client->OnReceiveRedirect(
      CreateRedirectInfo(GURL(kTestRedirectRequestUrl)),
      CreateResponseHead(
          {{kTestResponseHeaderName, kTestResponseHeaderValue}}));
  base::RunLoop().RunUntilIdle();
}

TEST_F(KeepAliveURLLoaderServiceTest,
       OnReceiveRedirectAfterRendererIsDisconnected) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request that redirects first:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl), /*keepalive=*/true,
                            /*is_trusted=*/false,
                            network::mojom::RedirectMode::kFollow),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Disconnects and unbinds the receiver client & remote loader.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  DeleteContents();
  base::RunLoop().RunUntilIdle();

  // OnReceiveRedirect:
  // Disconnected KeepAliveURLLoader is still alive.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnReceiveRedirect(_, _)).Times(0);
  // Simluates receiving redirect in the network service.
  GetLastPendingRequest()->client->OnReceiveRedirect(
      CreateRedirectInfo(GURL(kTestRedirectRequestUrl)),
      CreateResponseHead(
          {{kTestResponseHeaderName, kTestResponseHeaderValue}}));
  base::RunLoop().RunUntilIdle();

  // Verifies URLLoader::FollowRedirect() is sent to network service.
  const auto& params =
      GetLastPendingRequest()->test_url_loader->follow_redirect_params();
  EXPECT_THAT(params, SizeIs(1));
  EXPECT_EQ(params[0].new_url, std::nullopt);
  EXPECT_THAT(params[0].headers_update_params.removed_headers,
              ElementsAre(net::HttpRequestHeaders::kAuthorization));
  EXPECT_TRUE(params[0].headers_update_params.modified_headers.IsEmpty());
  EXPECT_TRUE(
      params[0].headers_update_params.modified_cors_exempt_headers.IsEmpty());
}

TEST_F(KeepAliveURLLoaderServiceTest, PingFromRedirectHeaderStripping) {
  struct TestCase {
    const char* name;
    const char* initial_url;
    const char* redirect_url;
    std::optional<url::Origin> initiator;
    const char* ping_from;
    blink::mojom::ResourceType resource_type;
    network::mojom::RequestMode mode;
    bool expect_ping_from_removed;
  } cases[] = {
      {"https_same_origin", "https://example.test/ping",
       "https://example.test/ping2", url::Origin::Create(GURL(kTestRequestUrl)),
       "https://example.test/page.html", blink::mojom::ResourceType::kPing,
       network::mojom::RequestMode::kNoCors, false},
      {"https_cross_origin", "https://example.test/ping",
       "https://redirect.test/ping", url::Origin::Create(GURL(kTestRequestUrl)),
       "https://example.test/page.html", blink::mojom::ResourceType::kPing,
       network::mojom::RequestMode::kNoCors, true},
      {"blob_http_cross_origin", "http://example.test/ping",
       "http://redirect.test/ping",
       url::Origin::Create(GURL("http://example.test")),
       "blob:http://example.test/01234567-89ab-cdef-0123-456789abcdef",
       blink::mojom::ResourceType::kPing, network::mojom::RequestMode::kNoCors,
       true},
      {"http_cross_origin", "http://example.test/ping",
       "http://redirect.test/ping",
       url::Origin::Create(GURL("http://example.test")),
       "http://example.test/page.html", blink::mojom::ResourceType::kPing,
       network::mojom::RequestMode::kNoCors, false},
      {"opaque_initiator", "http://example.test/ping",
       "http://example.test/ping2", url::Origin(),
       "http://example.test/page.html", blink::mojom::ResourceType::kPing,
       network::mojom::RequestMode::kNoCors, true},
      {"no_cors_xhr_cross_origin", "https://example.test/xhr",
       "https://redirect.test/xhr", url::Origin::Create(GURL(kTestRequestUrl)),
       "https://example.test/page.html", blink::mojom::ResourceType::kXhr,
       network::mojom::RequestMode::kNoCors, true},
      {"cors_xhr_cross_origin", "https://example.test/xhr",
       "https://redirect.test/xhr", url::Origin::Create(GURL(kTestRequestUrl)),
       "https://example.test/page.html", blink::mojom::ResourceType::kXhr,
       network::mojom::RequestMode::kCors, false},
  };

  FakeRemoteURLLoaderFactory renderer_loader_factory;
  BindKeepAliveURLLoaderFactory(
      renderer_loader_factory,
      "https://example.test https://redirect.test http://example.test "
      "http://redirect.test");
  // Detach contents so MixedContentChecker does not block http:// subcases.
  DeleteContents();
  base::RunLoop().RunUntilIdle();

  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    MockReceiverURLLoaderClient renderer_loader_client;
    network::ResourceRequest request = CreateResourceRequest(
        GURL(test_case.initial_url), /*keepalive=*/true, /*is_trusted=*/false,
        network::mojom::RedirectMode::kFollow);
    request.resource_type = static_cast<int>(test_case.resource_type);
    request.mode = test_case.mode;
    request.request_initiator = test_case.initiator;
    request.headers.SetHeader(net::HttpRequestHeaders::kPingFrom,
                              test_case.ping_from);

    renderer_loader_factory.CreateLoaderAndStart(
        request, renderer_loader_client.BindNewPipeAndPassRemote());
    GetLastPendingRequest()->client->OnReceiveRedirect(
        CreateRedirectInfo(GURL(test_case.redirect_url)), CreateResponseHead());
    base::RunLoop().RunUntilIdle();

    const auto& params =
        GetLastPendingRequest()->test_url_loader->follow_redirect_params();
    ASSERT_THAT(params, SizeIs(1));
    if (test_case.expect_ping_from_removed) {
      EXPECT_THAT(params[0].headers_update_params.removed_headers,
                  Contains(net::HttpRequestHeaders::kPingFrom));
    } else {
      EXPECT_THAT(params[0].headers_update_params.removed_headers,
                  Not(Contains(net::HttpRequestHeaders::kPingFrom)));
    }

    GetLastPendingRequest()->client->OnComplete(
        network::URLLoaderCompletionStatus(net::OK));
    base::RunLoop().RunUntilIdle();
    renderer_loader_factory.reset_remote_url_loader();
    renderer_loader_client.ResetReceiver();
  }
}

TEST_F(KeepAliveURLLoaderServiceTest,
       OnReceiveRedirectToUnSafeTargetAfterRendererIsDisconnected) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request that redirects first:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl), /*keepalive=*/true,
                            /*is_trusted=*/false,
                            network::mojom::RedirectMode::kFollow),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Disconnects and unbinds the receiver client & remote loader.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  DeleteContents();
  base::RunLoop().RunUntilIdle();

  // OnReceiveRedirect:
  // Disconnected KeepAliveURLLoader is still alive.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnReceiveRedirect(_, _)).Times(0);
  // Simluates receiving unsafe redirect in the network service.
  GetLastPendingRequest()->client->OnReceiveRedirect(
      CreateRedirectInfo(GURL(kTestUnSafeRedirectRequestUrl)),
      CreateResponseHead(
          {{kTestResponseHeaderName, kTestResponseHeaderValue}}));
  base::RunLoop().RunUntilIdle();

  // Verifies URLLoader::FollowRedirect() is NOT sent to network service.
  const auto& params =
      GetLastPendingRequest()->test_url_loader->follow_redirect_params();
  EXPECT_THAT(params, IsEmpty());
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnComplete(_)).Times(0);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

TEST_F(KeepAliveURLLoaderServiceTest,
       OnReceiveRedirectWithErrorRedirectModeAfterRendererIsDisconnected) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request that redirects first, with error redirect_mode:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl), /*keepalive=*/true,
                            /*is_trusted=*/false,
                            network::mojom::RedirectMode::kError),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Disconnects and unbinds the receiver client & remote loader.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  DeleteContents();
  base::RunLoop().RunUntilIdle();

  // OnReceiveRedirect:
  // Disconnected KeepAliveURLLoader is still alive.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnReceiveRedirect(_, _)).Times(0);
  // Simluates receiving redirect in the network service.
  GetLastPendingRequest()->client->OnReceiveRedirect(
      CreateRedirectInfo(GURL(kTestRedirectRequestUrl)),
      CreateResponseHead(
          {{kTestResponseHeaderName, kTestResponseHeaderValue}}));
  base::RunLoop().RunUntilIdle();

  // Verifies URLLoader::FollowRedirect() is NOT sent to network service.
  const auto& params =
      GetLastPendingRequest()->test_url_loader->follow_redirect_params();
  EXPECT_THAT(params, IsEmpty());
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnComplete(_)).Times(0);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

TEST_F(KeepAliveURLLoaderServiceTest,
       OnReceiveRedirectViolatingCSPAfterRendererIsDisconnected) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request that redirects first:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl), /*keepalive=*/true,
                            /*is_trusted=*/false,
                            network::mojom::RedirectMode::kFollow),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Disconnects and unbinds the receiver client & remote loader.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  DeleteContents();
  base::RunLoop().RunUntilIdle();

  // OnReceiveRedirect:
  // Disconnected KeepAliveURLLoader is still alive.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnReceiveRedirect(_, _)).Times(0);
  // Simluates receiving redirect in the network service.
  GetLastPendingRequest()->client->OnReceiveRedirect(
      CreateRedirectInfo(GURL(kTestViolatingCSPRedirectRequestUrl)),
      CreateResponseHead(
          {{kTestResponseHeaderName, kTestResponseHeaderValue}}));
  base::RunLoop().RunUntilIdle();

  // Verifies URLLoader::FollowRedirect() is NOT sent to network service.
  const auto& params =
      GetLastPendingRequest()->test_url_loader->follow_redirect_params();
  EXPECT_THAT(params, IsEmpty());
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnComplete(_)).Times(0);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

TEST_F(KeepAliveURLLoaderServiceTest, ForwardOnReceiveEarlyHints) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // OnReceiveEarlyHints:
  // Expects underlying KeepAliveURLLoader forwards to `renderer_loader_client`.
  EXPECT_CALL(renderer_loader_client, OnReceiveEarlyHints(_)).Times(1);
  // Simluates receiving early hints in the network service.
  GetLastPendingRequest()->client->OnReceiveEarlyHints(
      CreateEarlyHints(GURL(kTestRequestUrl)));
  base::RunLoop().RunUntilIdle();
}

TEST_F(KeepAliveURLLoaderServiceTest,
       OnReceiveEarlyHintsAfterRendererIsDisconnected) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Disconnects and unbinds the receiver client & remote loader.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  base::RunLoop().RunUntilIdle();

  // OnReceiveEarlyHints:
  // Disconnected KeepAliveURLLoader is still alive.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnReceiveEarlyHints(_)).Times(0);
  // Simluates receiving early hints in the network service.
  GetLastPendingRequest()->client->OnReceiveEarlyHints(
      CreateEarlyHints(GURL(kTestRequestUrl)));
  base::RunLoop().RunUntilIdle();
}

TEST_F(KeepAliveURLLoaderServiceTest, ForwardOnUploadProgress) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // OnUploadProgress:
  const int64_t current_position = 5;
  const int64_t total_size = 100;
  base::OnceCallback<void()> callback;
  // Expects underlying KeepAliveURLLoader forwards to `renderer_loader_client`.
  EXPECT_CALL(renderer_loader_client,
              OnUploadProgress(Eq(current_position), Eq(total_size), _))
      .Times(1)
      .WillOnce(WithArg<2>([](base::OnceCallback<void()> callback) {
        // must be consumed.
        std::move(callback).Run();
      }));
  // Simluates receiving upload progress in the network service.
  GetLastPendingRequest()->client->OnUploadProgress(
      current_position, total_size, std::move(callback));
  base::RunLoop().RunUntilIdle();
}

TEST_F(KeepAliveURLLoaderServiceTest, ForwardOnTransferSizeUpdated) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // OnTransferSizeUpdated:
  const int32_t size_diff = 5;
  // Expects underlying KeepAliveURLLoader forwards to `renderer_loader_client`.
  EXPECT_CALL(renderer_loader_client, OnTransferSizeUpdated(Eq(size_diff)))
      .Times(1);
  // Simluates receiving transfer size update in the network service.
  GetLastPendingRequest()->client->OnTransferSizeUpdated(size_diff);
  base::RunLoop().RunUntilIdle();
}

TEST_F(KeepAliveURLLoaderServiceTest,
       OnTransferSizeUpdatedAfterRendererIsDisconnected) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Disconnects and unbinds the receiver client & remote loader.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  base::RunLoop().RunUntilIdle();

  // OnTransferSizeUpdated:
  // Disconnected KeepAliveURLLoader is still alive.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnTransferSizeUpdated(_)).Times(0);
  // Simluates receiving transfer size update in the network service.
  const int32_t size_diff = 5;
  GetLastPendingRequest()->client->OnTransferSizeUpdated(size_diff);
  base::RunLoop().RunUntilIdle();
}

TEST_F(KeepAliveURLLoaderServiceTest, ForwardOnComplete) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // OnComplete:
  const network::URLLoaderCompletionStatus status{net::OK};
  // Expects underlying KeepAliveURLLoader forwards to `renderer_loader_client`.
  EXPECT_CALL(renderer_loader_client, OnComplete(Eq(status))).Times(1);
  // Simluates receiving completion status in the network service.
  GetLastPendingRequest()->client->OnComplete(status);
  base::RunLoop().RunUntilIdle();
  // The KeepAliveURLLoader should have been deleted.
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
}

TEST_F(KeepAliveURLLoaderServiceTest, OnCompleteAfterRendererIsDisconnected) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Disconnects and unbinds the receiver client & remote loader.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  base::RunLoop().RunUntilIdle();

  // OnComplete:
  // Disconnected KeepAliveURLLoader is still alive.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnComplete(_)).Times(0);
  // Simluates receiving completion status in the network service.
  const network::URLLoaderCompletionStatus status{net::OK};
  GetLastPendingRequest()->client->OnComplete(status);
  base::RunLoop().RunUntilIdle();
  // The KeepAliveURLLoader should have been deleted.
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
}

TEST_F(KeepAliveURLLoaderServiceTest, RendererDisconnectedBeforeOnComplete) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // OnReceiveResponse
  // Simluates receiving response in the network service.
  GetLastPendingRequest()->client->OnReceiveResponse(
      CreateResponseHead({{kTestResponseHeaderName, kTestResponseHeaderValue}}),
      /*body=*/{}, std::nullopt);

  // Disconnects and unbinds the receiver client & remote loader before
  // OnComplete is triggered.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  base::RunLoop().RunUntilIdle();

  // The KeepAliveURLLoader should have been deleted, even if OnComplete is not
  // triggered.
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
}

TEST_F(KeepAliveURLLoaderServiceTest,
       RendererConnectedAndThrottleCancelLoaderBeforeStartRequest) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  SetConfigurableThrottleForTesting(/*deferring=*/false,
                                    /*canceling_before_start=*/true,
                                    /*canceling_before_redirect=*/false);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  base::RunLoop().RunUntilIdle();

  // The KeepAliveURLLoader should NOT be cancelled by the in-browser throttle,
  // as the loader is still connected to the renderer and thus should respect
  // in-renderer throttles.
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnComplete(_)).Times(0);
}

TEST_F(KeepAliveURLLoaderServiceTest,
       RendererDisconnectedAndThrottleCancelLoaderBeforeStartRedirect) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  SetConfigurableThrottleForTesting(/*deferring=*/false,
                                    /*canceling_before_start=*/false,
                                    /*canceling_before_redirect=*/true);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  // Disconnects and unbinds the receiver client & remote loader to simulate
  // the renderer gets disconnected before redirect.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  DeleteContents();
  base::RunLoop().RunUntilIdle();

  // OnReceiveRedirect:
  // Disconnected KeepAliveURLLoader is still alive.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnReceiveRedirect(_, _)).Times(0);
  EXPECT_CALL(renderer_loader_client, OnComplete(_)).Times(0);
  // Simluates receiving redirect in the network service.
  GetLastPendingRequest()->client->OnReceiveRedirect(
      CreateRedirectInfo(GURL(kTestRedirectRequestUrl)),
      CreateResponseHead(
          {{kTestResponseHeaderName, kTestResponseHeaderValue}}));
  base::RunLoop().RunUntilIdle();

  // The KeepAliveURLLoader should be cancelled by the in-browser throttle.
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
}

TEST_F(KeepAliveURLLoaderServiceTest,
       RendererDisconnectedAndThrottleDeferLoaderBeforeStartRedirect) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  SetConfigurableThrottleForTesting(/*deferring=*/true,
                                    /*canceling_before_start=*/false,
                                    /*canceling_before_redirect=*/false);

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  // Disconnects and unbinds the receiver client & remote loader to simulate
  // the renderer gets disconnected before redirect.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  DeleteContents();
  base::RunLoop().RunUntilIdle();

  // OnReceiveRedirect:
  // Disconnected KeepAliveURLLoader is still alive.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  // Expects no forwarding.
  EXPECT_CALL(renderer_loader_client, OnReceiveRedirect(_, _)).Times(0);
  EXPECT_CALL(renderer_loader_client, OnComplete(_)).Times(0);

  // As the request loading is deferred by `ConfigurableURLLoaderThrottle` from
  // the beginning, there should be no requests to the network service.
  EXPECT_THAT(GetPendingRequests(), IsEmpty());
}

TEST_F(KeepAliveURLLoaderServiceTest,
       ClearKeepAliveURLLoadersAbortsInFlightAndDisconnectedLoaders) {
  FakeRemoteURLLoaderFactory renderer_loader_factory_1;
  MockReceiverURLLoaderClient renderer_loader_client_1;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory_1);

  FakeRemoteURLLoaderFactory renderer_loader_factory_2;
  MockReceiverURLLoaderClient renderer_loader_client_2;
  renderer_loader_factory_1.Clone(
      renderer_loader_factory_2.BindNewPipeAndPassReceiver());
  renderer_loader_factory_1.FlushForTesting();

  // Create two in-flight keepalive requests (neither attempting retry).
  renderer_loader_factory_1.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client_1.BindNewPipeAndPassRemote());
  renderer_loader_factory_2.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client_2.BindNewPipeAndPassRemote());
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 2u);
  ASSERT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);

  // Disconnect the second loader (simulating tab closure) while keeping the
  // first loader connected. Flush pending disconnect tasks without advancing
  // mock time past the disconnected loader timeout.
  renderer_loader_client_2.ResetReceiver();
  renderer_loader_factory_2.reset_remote_url_loader();
  task_environment()->FastForwardBy(base::TimeDelta());
  ASSERT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 2u);

  // Clear all keepalive loaders.
  loader_service().ClearKeepAliveURLLoaders(base::NullCallback());

  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

TEST_F(KeepAliveURLLoaderServiceTest, ClearKeepAliveURLLoadersWithFilter) {
  FakeRemoteURLLoaderFactory renderer_loader_factory_1;
  MockReceiverURLLoaderClient renderer_loader_client_1;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory_1);

  // Start a loader from https://example.com to https://example.test.
  auto request_1 = CreateResourceRequest(GURL(kTestRequestUrl));
  request_1.request_initiator =
      url::Origin::Create(GURL("https://example.com"));
  renderer_loader_factory_1.CreateLoaderAndStart(
      request_1, renderer_loader_client_1.BindNewPipeAndPassRemote());

  // Navigate to https://other.com and bind a second factory.
  pending_navigation_ = NavigationSimulatorImpl::CreateBrowserInitiated(
      GURL("https://other.com"), web_contents());
  pending_navigation_->Start();
  FakeRemoteURLLoaderFactory renderer_loader_factory_2;
  MockReceiverURLLoaderClient renderer_loader_client_2;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory_2);

  // Start a cross-origin loader from https://other.com to https://other.test.
  auto request_2 = CreateResourceRequest(GURL("https://other.test"));
  request_2.request_initiator = url::Origin::Create(GURL("https://other.com"));
  renderer_loader_factory_2.CreateLoaderAndStart(
      request_2, renderer_loader_client_2.BindNewPipeAndPassRemote());
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 2u);

  // Clearing only example.test removes loader 1 (matching request URL) and
  // leaves loader 2 intact.
  auto delete_example_test = BrowsingDataFilterBuilder::Create(
      BrowsingDataFilterBuilder::Mode::kDelete);
  delete_example_test->AddRegisterableDomain("example.test");
  loader_service().ClearKeepAliveURLLoaders(
      delete_example_test->BuildStorageKeyFilter());
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Clearing other.com removes loader 2 (matching initiator / top-frame site).
  auto delete_other_com = BrowsingDataFilterBuilder::Create(
      BrowsingDataFilterBuilder::Mode::kDelete);
  delete_other_com->AddRegisterableDomain("other.com");
  loader_service().ClearKeepAliveURLLoaders(
      delete_other_com->BuildStorageKeyFilter());
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
}

TEST_F(KeepAliveURLLoaderServiceTest,
       ClearKeepAliveURLLoadersMatchesRedirectedUrl) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Simulate a redirect to kTestRedirectRequestUrl ("https://redirect.test").
  GetLastPendingRequest()->client->OnReceiveRedirect(
      CreateRedirectInfo(GURL(kTestRedirectRequestUrl)),
      CreateResponseHead(
          {{kTestResponseHeaderName, kTestResponseHeaderValue}}));
  GetLastPendingRequest()->client.FlushForTesting();
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Filtering by an unrelated domain keeps the loader alive.
  auto delete_unrelated = BrowsingDataFilterBuilder::Create(
      BrowsingDataFilterBuilder::Mode::kDelete);
  delete_unrelated->AddRegisterableDomain("unrelated.test");
  loader_service().ClearKeepAliveURLLoaders(
      delete_unrelated->BuildStorageKeyFilter());
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Filtering by the redirected target domain aborts the loader.
  auto delete_redirect_target = BrowsingDataFilterBuilder::Create(
      BrowsingDataFilterBuilder::Mode::kDelete);
  delete_redirect_target->AddRegisterableDomain("redirect.test");
  loader_service().ClearKeepAliveURLLoaders(
      delete_redirect_target->BuildStorageKeyFilter());
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
}

TEST_F(KeepAliveURLLoaderServiceTest,
       ClearKeepAliveURLLoadersMatchesInitialUrlAfterRedirect) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Simulate a redirect from https://example.test to https://redirect.test.
  GetLastPendingRequest()->client->OnReceiveRedirect(
      CreateRedirectInfo(GURL(kTestRedirectRequestUrl)),
      CreateResponseHead(
          {{kTestResponseHeaderName, kTestResponseHeaderValue}}));
  GetLastPendingRequest()->client.FlushForTesting();
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Filtering by the initial URL's domain still aborts the redirected loader.
  auto delete_initial = BrowsingDataFilterBuilder::Create(
      BrowsingDataFilterBuilder::Mode::kDelete);
  delete_initial->AddRegisterableDomain("example.test");
  loader_service().ClearKeepAliveURLLoaders(
      delete_initial->BuildStorageKeyFilter());
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
}

TEST_F(KeepAliveURLLoaderServiceTest,
       ClearKeepAliveURLLoadersMatchesTopFrameSiteIndependently) {
  const net::SchemefulSite top_site(GURL("https://top.com"));
  const url::Origin iframe_origin =
      url::Origin::Create(GURL("https://sub.net"));
  const net::NetworkIsolationKey cross_site_nik(
      top_site, net::SchemefulSite(iframe_origin));

  // Case 1: Cross-site iframe (top_frame_site != request_initiator != url).
  {
    FakeRemoteURLLoaderFactory renderer_loader_factory;
    MockReceiverURLLoaderClient renderer_loader_client;
    base::WeakPtr<KeepAliveURLLoaderService::FactoryContext> context =
        BindKeepAliveURLLoaderFactory(renderer_loader_factory);
    ASSERT_TRUE(context);
    context->network_isolation_key = cross_site_nik;

    auto request = CreateResourceRequest(GURL(kTestRequestUrl));
    request.request_initiator = iframe_origin;
    renderer_loader_factory.CreateLoaderAndStart(
        request, renderer_loader_client.BindNewPipeAndPassRemote());
    ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

    // Unrelated domain does not match.
    auto delete_unrelated = BrowsingDataFilterBuilder::Create(
        BrowsingDataFilterBuilder::Mode::kDelete);
    delete_unrelated->AddRegisterableDomain("unrelated.test");
    loader_service().ClearKeepAliveURLLoaders(
        delete_unrelated->BuildStorageKeyFilter());
    EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

    // A third-party StorageKey filter targeting the initiator frame matches.
    auto delete_initiator_3p = BrowsingDataFilterBuilder::Create(
        BrowsingDataFilterBuilder::Mode::kDelete);
    delete_initiator_3p->SetStorageKey(blink::StorageKey::Create(
        iframe_origin, top_site, blink::mojom::AncestorChainBit::kCrossSite));
    loader_service().ClearKeepAliveURLLoaders(
        delete_initiator_3p->BuildStorageKeyFilter());
    EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  }

  // Case 2: Clearing top.com matches top_frame_site even with a cross-site
  // initiator or an opaque initiator (e.g., sandboxed iframe).
  for (const url::Origin& initiator : {iframe_origin, url::Origin()}) {
    pending_navigation_ = NavigationSimulatorImpl::CreateBrowserInitiated(
        GURL("https://example.com"), web_contents());
    pending_navigation_->Start();
    FakeRemoteURLLoaderFactory renderer_loader_factory;
    MockReceiverURLLoaderClient renderer_loader_client;
    base::WeakPtr<KeepAliveURLLoaderService::FactoryContext> context =
        BindKeepAliveURLLoaderFactory(renderer_loader_factory);
    ASSERT_TRUE(context);
    context->network_isolation_key = cross_site_nik;

    auto request = CreateResourceRequest(GURL(kTestRequestUrl));
    request.request_initiator = initiator;
    renderer_loader_factory.CreateLoaderAndStart(
        request, renderer_loader_client.BindNewPipeAndPassRemote());
    ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

    auto delete_top = BrowsingDataFilterBuilder::Create(
        BrowsingDataFilterBuilder::Mode::kDelete);
    delete_top->AddRegisterableDomain("top.com");
    loader_service().ClearKeepAliveURLLoaders(
        delete_top->BuildStorageKeyFilter());
    EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  }
}

TEST_F(KeepAliveURLLoaderServiceTest, ClearKeepAliveURLLoadersWithNoncedNIK) {
  const net::SchemefulSite top_site(GURL("https://top.com"));
  const url::Origin iframe_origin =
      url::Origin::Create(GURL("https://sub.net"));
  const url::Origin request_origin = url::Origin::Create(GURL(kTestRequestUrl));
  const base::UnguessableToken nonce = base::UnguessableToken::Create();
  const base::UnguessableToken other_nonce = base::UnguessableToken::Create();
  const net::NetworkIsolationKey nonced_nik(
      top_site, net::SchemefulSite(iframe_origin), nonce);

  auto create_nonced_loader = [&](FakeRemoteURLLoaderFactory& factory,
                                  MockReceiverURLLoaderClient& client) {
    base::WeakPtr<KeepAliveURLLoaderService::FactoryContext> context =
        BindKeepAliveURLLoaderFactory(factory);
    ASSERT_TRUE(context);
    context->network_isolation_key = nonced_nik;

    auto request = CreateResourceRequest(GURL(kTestRequestUrl));
    request.request_initiator = iframe_origin;
    factory.CreateLoaderAndStart(request, client.BindNewPipeAndPassRemote());
    ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);
  };

  // Case 1: Matching a nonce-bearing StorageKey filter for the request URL
  // (and not matching a different nonce).
  {
    FakeRemoteURLLoaderFactory factory;
    MockReceiverURLLoaderClient client;
    create_nonced_loader(factory, client);

    auto delete_other_nonce = BrowsingDataFilterBuilder::Create(
        BrowsingDataFilterBuilder::Mode::kDelete);
    delete_other_nonce->SetStorageKey(
        blink::StorageKey::CreateWithNonce(request_origin, other_nonce));
    loader_service().ClearKeepAliveURLLoaders(
        delete_other_nonce->BuildStorageKeyFilter());
    EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

    auto delete_request_nonce = BrowsingDataFilterBuilder::Create(
        BrowsingDataFilterBuilder::Mode::kDelete);
    delete_request_nonce->SetStorageKey(
        blink::StorageKey::CreateWithNonce(request_origin, nonce));
    loader_service().ClearKeepAliveURLLoaders(
        delete_request_nonce->BuildStorageKeyFilter());
    EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  }

  // Case 2: Matching a nonce-bearing StorageKey filter for request_initiator.
  {
    pending_navigation_ = NavigationSimulatorImpl::CreateBrowserInitiated(
        GURL("https://example.com"), web_contents());
    pending_navigation_->Start();
    FakeRemoteURLLoaderFactory factory;
    MockReceiverURLLoaderClient client;
    create_nonced_loader(factory, client);

    auto delete_initiator_nonce = BrowsingDataFilterBuilder::Create(
        BrowsingDataFilterBuilder::Mode::kDelete);
    delete_initiator_nonce->SetStorageKey(
        blink::StorageKey::CreateWithNonce(iframe_origin, nonce));
    loader_service().ClearKeepAliveURLLoaders(
        delete_initiator_nonce->BuildStorageKeyFilter());
    EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  }

  // Case 3: Credentialless iframe (nonced NIK with a top_frame_site) is still
  // aborted when clearing the top-level site.
  {
    pending_navigation_ = NavigationSimulatorImpl::CreateBrowserInitiated(
        GURL("https://example.com"), web_contents());
    pending_navigation_->Start();
    FakeRemoteURLLoaderFactory factory;
    MockReceiverURLLoaderClient client;
    create_nonced_loader(factory, client);

    auto delete_top = BrowsingDataFilterBuilder::Create(
        BrowsingDataFilterBuilder::Mode::kDelete);
    delete_top->AddRegisterableDomain("top.com");
    loader_service().ClearKeepAliveURLLoaders(
        delete_top->BuildStorageKeyFilter());
    EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  }
}

TEST_F(KeepAliveURLLoaderServiceTest,
       ClearKeepAliveURLLoadersWithPreserveFilter) {
  // Loader 1: first-party on https://example.com.
  FakeRemoteURLLoaderFactory factory_1;
  MockReceiverURLLoaderClient client_1;
  BindKeepAliveURLLoaderFactory(factory_1);
  auto request_1 = CreateResourceRequest(GURL("https://example.com/beacon"));
  request_1.request_initiator =
      url::Origin::Create(GURL("https://example.com"));
  factory_1.CreateLoaderAndStart(request_1,
                                 client_1.BindNewPipeAndPassRemote());

  // Loader 2: first-party on https://other.com.
  pending_navigation_ = NavigationSimulatorImpl::CreateBrowserInitiated(
      GURL("https://other.com"), web_contents());
  pending_navigation_->Start();
  FakeRemoteURLLoaderFactory factory_2;
  MockReceiverURLLoaderClient client_2;
  BindKeepAliveURLLoaderFactory(factory_2);
  auto request_2 = CreateResourceRequest(GURL("https://other.com/beacon"));
  request_2.request_initiator = url::Origin::Create(GURL("https://other.com"));
  factory_2.CreateLoaderAndStart(request_2,
                                 client_2.BindNewPipeAndPassRemote());

  // Loader 3: cross-site from https://other.com to https://example.com.
  FakeRemoteURLLoaderFactory factory_3;
  MockReceiverURLLoaderClient client_3;
  factory_2.Clone(factory_3.BindNewPipeAndPassReceiver());
  factory_2.FlushForTesting();
  auto request_3 = CreateResourceRequest(GURL("https://example.com/beacon"));
  request_3.request_initiator = url::Origin::Create(GURL("https://other.com"));
  factory_3.CreateLoaderAndStart(request_3,
                                 client_3.BindNewPipeAndPassRemote());
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 3u);

  // Preserving example.com keeps loader 1 alive and aborts loaders 2 and 3.
  auto preserve_example = BrowsingDataFilterBuilder::Create(
      BrowsingDataFilterBuilder::Mode::kPreserve);
  preserve_example->AddRegisterableDomain("example.com");
  std::vector<base::UnguessableToken> cancelled_tokens =
      loader_service().ClearKeepAliveURLLoaders(
          preserve_example->BuildStorageKeyFilter());
  EXPECT_EQ(cancelled_tokens.size(), 2u);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
}

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
TEST_F(KeepAliveURLLoaderServiceTest,
       ClearDataWaitsForKeepAliveCancelBeforeDeletingDeviceBoundSessions) {
  class CancelCapturingNetworkContext final
      : public network::TestNetworkContext {
   public:
    explicit CancelCapturingNetworkContext(base::OnceClosure on_cancel)
        : on_cancel_(std::move(on_cancel)) {}

    void CancelKeepaliveRequests(
        const std::vector<base::UnguessableToken>& tokens,
        CancelKeepaliveRequestsCallback callback) override {
      captured_tokens_ = tokens;
      cancel_callback_ = std::move(callback);
      std::move(on_cancel_).Run();
    }

    const std::vector<base::UnguessableToken>& captured_tokens() const {
      return captured_tokens_;
    }

    CancelKeepaliveRequestsCallback TakeCancelCallback() {
      return std::move(cancel_callback_);
    }

   private:
    base::OnceClosure on_cancel_;
    std::vector<base::UnguessableToken> captured_tokens_;
    CancelKeepaliveRequestsCallback cancel_callback_;
  };

  class RecordingDeviceBoundSessionManager final
      : public network::mojom::DeviceBoundSessionManagerInterceptorForTesting {
   public:
    explicit RecordingDeviceBoundSessionManager(
        scoped_refptr<base::RefCountedData<bool>> delete_all_called)
        : delete_all_called_(std::move(delete_all_called)) {}

    network::mojom::DeviceBoundSessionManager* GetForwardingInterface()
        override {
      NOTREACHED();
    }

    void GetAllSessions(GetAllSessionsCallback callback) override {
      std::move(callback).Run({});
    }

    void DeleteAllSessions(net::device_bound_sessions::DeletionReason reason,
                           std::optional<base::Time> created_after_time,
                           std::optional<base::Time> created_before_time,
                           network::mojom::ClearDataFilterPtr filter,
                           DeleteAllSessionsCallback callback) override {
      delete_all_called_->data = true;
      std::move(callback).Run();
    }

   private:
    scoped_refptr<base::RefCountedData<bool>> delete_all_called_;
  };

  auto* storage_partition =
      static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());
  KeepAliveURLLoaderService* partition_loader_service =
      storage_partition->GetKeepAliveURLLoaderService();
  ASSERT_TRUE(partition_loader_service);

  base::test::TestFuture<void> cancel_received;
  CancelCapturingNetworkContext fake_network_context(
      cancel_received.GetCallback());
  mojo::Receiver<network::mojom::NetworkContext> network_context_receiver(
      &fake_network_context);
  storage_partition->SetNetworkContextForTesting(
      network_context_receiver.BindNewPipeAndPassRemote());

  scoped_refptr<base::RefCountedData<bool>> delete_all_sessions_called =
      base::MakeRefCounted<base::RefCountedData<bool>>(false);
  storage_partition->OverrideDeviceBoundSessionManagerForTesting(
      std::make_unique<RecordingDeviceBoundSessionManager>(
          delete_all_sessions_called));

  // Start an active keepalive request owned by `storage_partition`.
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  mojo::Remote<network::mojom::URLLoaderFactory> factory;
  network_url_loader_factory().Clone(factory.BindNewPipeAndPassReceiver());
  auto pending_factory =
      std::make_unique<network::WrapperPendingSharedURLLoaderFactory>(
          factory.Unbind());
  base::WeakPtr<KeepAliveURLLoaderService::FactoryContext> context =
      partition_loader_service->BindFactory(
          renderer_loader_factory.BindNewPipeAndPassReceiver(),
          network::SharedURLLoaderFactory::Create(std::move(pending_factory)),
          static_cast<RenderFrameHostImpl*>(main_rfh())
              ->policy_container_host()
              ->Clone());
  GetNavigationRequest()->SetKeepAliveURLLoaderFactoryContextForTesting(
      context);
  pending_navigation_->Commit();
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(partition_loader_service->NumLoadersForTesting(), 1u);

  // `DeviceBoundSessionManager::DeleteAllSessions()` must wait until the
  // `NetworkContext::CancelKeepaliveRequests()` reply runs.
  base::test::TestFuture<void> clear_future;
  storage_partition->ClearData(
      StoragePartition::REMOVE_DATA_MASK_KEEPALIVE_LOADS |
          StoragePartition::REMOVE_DATA_MASK_DEVICE_BOUND_SESSIONS,
      blink::StorageKey(), base::Time(), base::Time::Max(),
      clear_future.GetCallback());
  ASSERT_TRUE(cancel_received.Wait());
  EXPECT_EQ(fake_network_context.captured_tokens().size(), 1u);

  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::SessionKey>&>
      flush_future;
  storage_partition->GetDeviceBoundSessionManager()->GetAllSessions(
      flush_future.GetCallback());
  ASSERT_TRUE(flush_future.Wait());
  EXPECT_FALSE(delete_all_sessions_called->data);
  EXPECT_FALSE(clear_future.IsReady());

  fake_network_context.TakeCancelCallback().Run();
  EXPECT_TRUE(clear_future.Wait());
  EXPECT_TRUE(delete_all_sessions_called->data);
}
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

class FetchLaterKeepAliveURLLoaderServiceTest
    : public KeepAliveURLLoaderServiceTestBase {
 protected:
  static constexpr base::TimeDelta kDisconnectedLoaderTimeoutForTesting =
      base::Seconds(15);

  void SetUp() override {
    feature_list().InitWithFeaturesAndParameters(
        {{blink::features::kFetchLaterAPI, {}},
         {blink::features::kKeepAliveInBrowserMigration,
          {{"disconnected_loader_timeout_seconds",
            base::NumberToString(
                kDisconnectedLoaderTimeoutForTesting.InSeconds())}}}},
        {});
    KeepAliveURLLoaderServiceTestBase::SetUp();
  }

  // Asks KeepAliveURLLoaderService to bind a FetchLaterLoaderFactory to the
  // given `remote_fetch_later_loader_factory`.
  // More than one factory can be bound to the same service.
  void BindFetchLaterLoaderFactory(
      FakeRemoteFetchLaterLoaderFactory& remote_fetch_later_loader_factory) {
    mojo::Remote<network::mojom::URLLoaderFactory> factory;
    network_url_loader_factory().Clone(factory.BindNewPipeAndPassReceiver());
    auto pending_factory =
        std::make_unique<network::WrapperPendingSharedURLLoaderFactory>(
            factory.Unbind());

    // Remote: `remote_fetch_later_loader_factory`
    // Receiver: Held in `loader_service_`.
    auto context = loader_service().BindFetchLaterLoaderFactory(
        remote_fetch_later_loader_factory
            .BindNewEndpointAndPassDedicatedReceiver(),
        network::SharedURLLoaderFactory::Create(std::move(pending_factory)),
        static_cast<RenderFrameHostImpl*>(main_rfh())
            ->policy_container_host()
            ->Clone(),
        web_contents());

    GetNavigationRequest()->SetFetchLaterLoaderFactoryContextForTesting(
        context);
    pending_navigation_->Commit();
    AddConnectSrcCSPToRFH(kTestRedirectRequestUrl);
  }
};

TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       LoadFetchLaterRequestWithInvalidFeatureAndTerminate) {
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  // Loads FetchLater request (which is also keepalive request) under invalid
  // configuration:
  feature_list().Reset();
  feature_list().InitAndDisableFeature(blink::features::kFetchLaterAPI);
  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)),
      /*expect_success=*/false);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(
      renderer_loader_factory.is_remote_fetch_later_loader_connected());
  ExpectMojoBadMessage(
      "Unexpected call to FetchLaterLoaderFactories::CreateLoader()");
}

TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       LoadNonFetchLaterRequestAndTerminate) {
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  // Loads non-FetchLater keepalive request.
  renderer_loader_factory.CreateLoader(
      CreateResourceRequest(GURL(kTestRequestUrl)), /*expect_success=*/false);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(
      renderer_loader_factory.is_remote_fetch_later_loader_connected());
  ExpectMojoBadMessage(
      "Unexpected `resource_request.is_fetch_later_api` in "
      "FetchLaterLoaderFactories::CreateLoader(): must be set");
}

TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       LoadFetchLaterRequestWithRetryOptionsWhenFeatureDisabledAndTerminate) {
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  base::test::ScopedFeatureList overwritten_feature_list;
  overwritten_feature_list.InitAndDisableFeature(blink::features::kFetchRetry);

  auto resource_request =
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;
  renderer_loader_factory.CreateLoader(resource_request,
                                       /*expect_success=*/false);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(
      renderer_loader_factory.is_remote_fetch_later_loader_connected());
  ExpectMojoBadMessage(
      "Unexpected `resource_request` in "
      "KeepAliveURLLoaderFactoriesBase::CreateLoaderAndStart(): "
      "resource_request.fetch_retry_options must not be set when "
      "FetchRetry is disabled");
}

TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       LoadFetchLaterRequestWithRetryOptionsWithoutOriginTrialAndTerminate) {
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  auto resource_request =
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;
  renderer_loader_factory.CreateLoader(resource_request,
                                       /*expect_success=*/false);

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(
      renderer_loader_factory.is_remote_fetch_later_loader_connected());
  ExpectMojoBadMessage(
      "Unexpected `resource_request` in "
      "KeepAliveURLLoaderFactoriesBase::CreateLoaderAndStart(): "
      "resource_request.fetch_retry_options must not be set when "
      "FetchRetry is disabled");
}

TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       LoadFetchLaterRequestAndDeferred) {
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  // Loads FetchLater request (which is also keepalive request):
  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));

  // The KeepAliveURLLoaderService holds a deferred KeepAliveURLLoader.
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  // As the request is deferred, the pending URLoader in network is 0.
  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
}

// Creates a fetchLater request which is deferred by default. The mojo endpoints
// in renderer then gets disconnected, which should start the fetchLater
// request.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       LoadFetchLaterRequestAndLoaderStayAliveAfterRendererIsDisconnected) {
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  // Loads FetchLater request (which is also keepalive request):
  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  // As the request is deferred, the pending URLoader in network is 0.
  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);

  // Simulates a renderer disconnection:
  // Disconnects and unbinds the remote loader, which should start all deferred
  // KeepAliveURLLoader.
  renderer_loader_factory.reset_remote_fetch_later_loader();
  base::RunLoop().RunUntilIdle();

  // Disconnected KeepAliveURLLoader is still alive.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  // The network should now have created pending URLLoader.
  EXPECT_EQ(network_url_loader_factory().NumPending(), 1);
}

// Creates a fetchLater request which is deferred by default. The mojo endpoints
// in renderer then gets disconnected, and then the loader gets dropped by
// browser due to exceeding internal timeout.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       LoadFetchLaterRequestAndLoaderKilledAfterRendererIsDisconnected) {
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  // Loads FetchLater request (which is also keepalive request):
  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  // As the request is deferred, the pending URLoader in network is 0.
  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);

  // Simulates a renderer disconnection:
  // Disconnects and unbinds the remote loader, which should start all deferred
  // KeepAliveURLLoader.
  renderer_loader_factory.reset_remote_fetch_later_loader();
  base::RunLoop().RunUntilIdle();
  // Fast forwards to the keepalive disconnect timeout.
  task_environment()->FastForwardBy(kDisconnectedLoaderTimeoutForTesting);

  // Disconnected KeepAliveURLLoader should be killed.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
  // The network should not create pending URLLoader.
  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
}

// Notifying KeepAliveURLLoaderService about shutdown should start any pending
// loaders.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest, Shutdown) {
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  // Loads FetchLater request (which is also keepalive request):
  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  // As the request is deferred, the pending URLoader in network is 0.
  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);

  loader_service().Shutdown();

  // The pending loader should still exist.
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  // There should be no disconnected loader.
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
  // The network should now have created pending URLLoader.
  EXPECT_EQ(network_url_loader_factory().NumPending(), 1);
}

// Verifies that FetchLater requests initiated from a cloned
// `FetchLaterLoaderFactory` after the initiating document has been unloaded
// correctly inherit the document lifecycle state from the shared
// `FactoryContext`.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       LoadFetchLaterRequestFromClonedFactoryAfterPageIsUnloaded) {
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  FakeRemoteFetchLaterLoaderFactory cloned_factory;
  renderer_loader_factory.Clone(
      cloned_factory.BindNewEndpointAndPassReceiver());
  renderer_loader_factory.FlushForTesting();

  // Deletes the current RenderFrameHost and then loads a request via the cloned
  // factory.
  DeleteContents();
  cloned_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)),
      /*expect_success=*/true);

  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
}

// Verifies that cloning a `FetchLaterLoaderFactory` after the initiating
// document has been unloaded correctly binds the new factory receiver to the
// shared `FactoryContext`, allowing requests to be created with the unloaded
// document state.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       CloneFetchLaterFactoryAfterPageIsUnloaded) {
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  // Deletes the current RenderFrameHost first before cloning the factory.
  DeleteContents();

  FakeRemoteFetchLaterLoaderFactory cloned_factory;
  renderer_loader_factory.Clone(
      cloned_factory.BindNewEndpointAndPassReceiver());
  renderer_loader_factory.FlushForTesting();

  // Loads a request via the cloned factory.
  cloned_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)),
      /*expect_success=*/true);

  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
}

TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       ClearKeepAliveURLLoadersAbortsDeferredAndStartedLoaders) {
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory_1;
  BindFetchLaterLoaderFactory(renderer_loader_factory_1);

  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory_2;
  renderer_loader_factory_1.Clone(
      renderer_loader_factory_2.BindNewEndpointAndPassReceiver());
  renderer_loader_factory_1.FlushForTesting();

  // Create two deferred FetchLater loaders.
  renderer_loader_factory_1.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  renderer_loader_factory_2.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 2u);
  ASSERT_EQ(network_url_loader_factory().NumPending(), 0);

  // Disconnect loader 2 so it starts loading in the background.
  base::RunLoop start_loop;
  network_url_loader_factory().SetInterceptor(base::BindLambdaForTesting(
      [&](const network::ResourceRequest&) { start_loop.Quit(); }));
  renderer_loader_factory_2.reset_remote_fetch_later_loader();
  start_loop.Run();
  network_url_loader_factory().SetInterceptor(base::NullCallback());
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 2u);
  ASSERT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);

  // Clearing keepalive loaders aborts both the deferred and started loaders.
  std::vector<base::UnguessableToken> cancelled_tokens =
      loader_service().ClearKeepAliveURLLoaders(base::NullCallback());
  EXPECT_EQ(cancelled_tokens.size(), 1u);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       ClearKeepAliveURLLoadersInactiveOnlyPreservesStartedLoaders) {
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory_1;
  BindFetchLaterLoaderFactory(renderer_loader_factory_1);

  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory_2;
  renderer_loader_factory_1.Clone(
      renderer_loader_factory_2.BindNewEndpointAndPassReceiver());
  renderer_loader_factory_1.FlushForTesting();

  // Create two deferred FetchLater loaders.
  renderer_loader_factory_1.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  renderer_loader_factory_2.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 2u);

  // Disconnect loader 2 so it starts an active network load while loader 1
  // stays deferred (no active network connection).
  base::RunLoop start_loop;
  network_url_loader_factory().SetInterceptor(base::BindLambdaForTesting(
      [&](const network::ResourceRequest&) { start_loop.Quit(); }));
  renderer_loader_factory_2.reset_remote_fetch_later_loader();
  start_loop.Run();
  network_url_loader_factory().SetInterceptor(base::NullCallback());
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 2u);
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);

  // Clearing only inactive loaders (e.g., with
  // `DATA_TYPE_AVOID_CLOSING_CONNECTIONS`) aborts the unstarted deferred loader
  // while leaving the active in-flight loader intact.
  std::vector<base::UnguessableToken> cancelled_tokens =
      loader_service().ClearKeepAliveURLLoaders(
          base::NullCallback(), /*clear_active_loaders=*/false,
          /*clear_inactive_loaders=*/true);
  EXPECT_TRUE(cancelled_tokens.empty());
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);

  // Clearing active loaders aborts the remaining started loader and returns its
  // keepalive token.
  cancelled_tokens =
      loader_service().ClearKeepAliveURLLoaders(base::NullCallback());
  EXPECT_EQ(cancelled_tokens.size(), 1u);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
}

// Verifies that synchronous throttle cancellation during `SendNow()` safely
// destroys the loader without use-after-free.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       SyncCancelFetchLaterBeforeStartRequestOnSendNow) {
  SetConfigurableThrottleForTesting(/*deferring=*/false,
                                    /*canceling_before_start=*/true,
                                    /*canceling_before_redirect=*/false);

  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  renderer_loader_factory.SendNow();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return loader_service().NumLoadersForTesting() == 0u; }));

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

// Verifies that synchronous throttle cancellation when starting a deferred
// `FetchLater` loader upon renderer disconnection safely removes the loader.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       SyncCancelFetchLaterBeforeStartRequestOnDisconnect) {
  SetConfigurableThrottleForTesting(/*deferring=*/false,
                                    /*canceling_before_start=*/true,
                                    /*canceling_before_redirect=*/false);

  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  renderer_loader_factory.reset_remote_fetch_later_loader();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return loader_service().NumLoadersForTesting() == 0u; }));

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

// Verifies that synchronous throttle cancellation of multiple deferred
// `FetchLater` loaders during `Shutdown()` does not invalidate map iterators.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       SyncCancelMultipleFetchLaterLoadersOnShutdown) {
  SetConfigurableThrottleForTesting(/*deferring=*/false,
                                    /*canceling_before_start=*/true,
                                    /*canceling_before_redirect=*/false);

  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);
  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));

  constexpr size_t kNumClonedFactories = 4;
  std::array<FakeRemoteFetchLaterLoaderFactory, kNumClonedFactories>
      cloned_factories;
  for (auto& cloned_factory : cloned_factories) {
    renderer_loader_factory.Clone(
        cloned_factory.BindNewEndpointAndPassReceiver());
    renderer_loader_factory.FlushForTesting();
    cloned_factory.CreateLoader(
        CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  }
  EXPECT_EQ(loader_service().NumLoadersForTesting(), kNumClonedFactories + 1);

  loader_service().Shutdown();

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

// Verifies that synchronous throttle cancellation in
// `KeepAliveURLLoaderFactories::CreateLoaderAndStart()` for an unloaded
// document safely destroys the loader without triggering dangling pointer
// detection on the unused local pointer.
TEST_F(KeepAliveURLLoaderServiceTest,
       SyncCancelKeepAliveBeforeStartForUnloadedDocument) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  SetConfigurableThrottleForTesting(/*deferring=*/false,
                                    /*canceling_before_start=*/true,
                                    /*canceling_before_redirect=*/false);

  DeleteContents();
  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote(),
      /*expect_success=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return loader_service().NumLoadersForTesting() == 0u; }));

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

namespace {

class HeaderModifyingURLLoaderThrottle final : public blink::URLLoaderThrottle {
 public:
  HeaderModifyingURLLoaderThrottle(std::string header_name,
                                   std::string header_value)
      : header_name_(std::move(header_name)),
        header_value_(std::move(header_value)) {}
  ~HeaderModifyingURLLoaderThrottle() override = default;

  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    request->headers.SetHeader(header_name_, header_value_);
    *defer = false;
  }

 private:
  const std::string header_name_;
  const std::string header_value_;
};

class RetryHeaderCancelingURLLoaderThrottle final
    : public blink::URLLoaderThrottle {
 public:
  explicit RetryHeaderCancelingURLLoaderThrottle(bool* saw_retry_header)
      : saw_retry_header_(saw_retry_header) {}
  ~RetryHeaderCancelingURLLoaderThrottle() override = default;

  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    if (request->headers.GetHeader(KeepAliveURLLoader::kRetryAttemptsHeader) ==
        "1") {
      *saw_retry_header_ = true;
      delegate_->CancelWithError(net::ERR_ABORTED, "cancelled on retry");
      return;
    }
    *defer = false;
  }

 private:
  const raw_ptr<bool> saw_retry_header_;
};

class FetchLaterThrottleContentBrowserClient : public ContentBrowserClient {
 public:
  using FactoryProvider =
      base::RepeatingCallback<FetchLaterURLLoaderThrottleFactory(WebContents*)>;

  explicit FetchLaterThrottleContentBrowserClient(FactoryProvider provider)
      : provider_(std::move(provider)),
        previous_client_(SetBrowserClientForTesting(this)) {}
  ~FetchLaterThrottleContentBrowserClient() override {
    SetBrowserClientForTesting(previous_client_);
  }

  FetchLaterURLLoaderThrottleFactory CreateFetchLaterURLLoaderThrottleFactory(
      WebContents* web_contents) override {
    return provider_.Run(web_contents);
  }

 private:
  FactoryProvider provider_;
  raw_ptr<ContentBrowserClient> previous_client_;
};

class NavigationOnlyThrottleContentBrowserClient : public ContentBrowserClient {
 public:
  NavigationOnlyThrottleContentBrowserClient()
      : previous_client_(SetBrowserClientForTesting(this)) {}
  ~NavigationOnlyThrottleContentBrowserClient() override {
    SetBrowserClientForTesting(previous_client_);
  }

  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      BrowserContext* browser_context,
      const base::RepeatingCallback<WebContents*()>& wc_getter,
      NavigationUIData* navigation_ui_data,
      FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    navigation_throttles_called_ = true;
    return {};
  }

  bool navigation_throttles_called() const {
    return navigation_throttles_called_;
  }

 private:
  bool navigation_throttles_called_ = false;
  raw_ptr<ContentBrowserClient> previous_client_;
};

}  // namespace

// Verifies that embedder `FetchLater` throttle factories receive the initiating
// `WebContents` and can synchronously cancel a request started via `SendNow()`.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       FetchLaterThrottleCancelsOnSendNow) {
  WebContents* const expected_web_contents = web_contents();
  bool throttle_created = false;
  FetchLaterThrottleContentBrowserClient browser_client(
      base::BindLambdaForTesting(
          [&](WebContents* wc)
              -> ContentBrowserClient::FetchLaterURLLoaderThrottleFactory {
            EXPECT_EQ(wc, expected_web_contents);
            return base::BindLambdaForTesting([&]() {
              throttle_created = true;
              std::vector<std::unique_ptr<blink::URLLoaderThrottle>> ret;
              ret.emplace_back(std::make_unique<ConfigurableURLLoaderThrottle>(
                  /*deferring=*/false, /*canceling_before_start=*/true,
                  /*canceling_before_redirect=*/false));
              return ret;
            });
          }));

  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  renderer_loader_factory.SendNow();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return loader_service().NumLoadersForTesting() == 0u; }));

  EXPECT_TRUE(throttle_created);
  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

// Verifies that embedder `FetchLater` throttle factories cancel a deferred
// request started upon renderer disconnection after `WebContents` is destroyed.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       FetchLaterThrottleCancelsAfterWebContentsDestroyed) {
  FetchLaterThrottleContentBrowserClient browser_client(
      base::BindLambdaForTesting(
          [](WebContents* wc)
              -> ContentBrowserClient::FetchLaterURLLoaderThrottleFactory {
            EXPECT_TRUE(wc);
            return base::BindRepeating([]() {
              std::vector<std::unique_ptr<blink::URLLoaderThrottle>> ret;
              ret.emplace_back(std::make_unique<ConfigurableURLLoaderThrottle>(
                  /*deferring=*/false, /*canceling_before_start=*/true,
                  /*canceling_before_redirect=*/false));
              return ret;
            });
          }));

  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  DeleteContents();
  renderer_loader_factory.reset_remote_fetch_later_loader();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return loader_service().NumLoadersForTesting() == 0u; }));

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

// Verifies that a `FetchLater` request whose `CreateLoader()` IPC arrives after
// `WebContents` destruction still enforces the factory-bound throttle.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       FetchLaterThrottleCancelsCreatedAfterWebContentsDestroyed) {
  FetchLaterThrottleContentBrowserClient browser_client(
      base::BindLambdaForTesting(
          [](WebContents* wc)
              -> ContentBrowserClient::FetchLaterURLLoaderThrottleFactory {
            return base::BindRepeating([]() {
              std::vector<std::unique_ptr<blink::URLLoaderThrottle>> ret;
              ret.emplace_back(std::make_unique<ConfigurableURLLoaderThrottle>(
                  /*deferring=*/false, /*canceling_before_start=*/true,
                  /*canceling_before_redirect=*/false));
              return ret;
            });
          }));

  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  DeleteContents();
  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  renderer_loader_factory.reset_remote_fetch_later_loader();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return loader_service().NumLoadersForTesting() == 0u; }));

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

// Verifies that dynamic rule updates made after `CreateLoader()` are observed
// even when `WebContents` is destroyed before the request starts.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       FetchLaterThrottleAppliesDynamicRuleUpdateAfterWebContentsDestroyed) {
  auto should_block = base::MakeRefCounted<base::RefCountedData<bool>>(false);
  FetchLaterThrottleContentBrowserClient browser_client(
      base::BindLambdaForTesting(
          [should_block](WebContents* wc)
              -> ContentBrowserClient::FetchLaterURLLoaderThrottleFactory {
            return base::BindRepeating(
                [](scoped_refptr<base::RefCountedData<bool>> block_flag) {
                  std::vector<std::unique_ptr<blink::URLLoaderThrottle>> ret;
                  if (block_flag->data) {
                    ret.emplace_back(
                        std::make_unique<ConfigurableURLLoaderThrottle>(
                            /*deferring=*/false,
                            /*canceling_before_start=*/true,
                            /*canceling_before_redirect=*/false));
                  }
                  return ret;
                },
                should_block);
          }));

  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Tighten the policy after the loader was created, then destroy WebContents.
  should_block->data = true;
  DeleteContents();
  renderer_loader_factory.reset_remote_fetch_later_loader();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return loader_service().NumLoadersForTesting() == 0u; }));

  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
  EXPECT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 0u);
}

// Verifies that an allowed `FetchLater` request reaches the network service
// with modifications applied by the browser-side `FetchLater` throttle.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       FetchLaterThrottleAllowsAndModifiesRequest) {
  FetchLaterThrottleContentBrowserClient browser_client(
      base::BindLambdaForTesting(
          [](WebContents* wc)
              -> ContentBrowserClient::FetchLaterURLLoaderThrottleFactory {
            return base::BindRepeating([]() {
              std::vector<std::unique_ptr<blink::URLLoaderThrottle>> ret;
              ret.emplace_back(
                  std::make_unique<HeaderModifyingURLLoaderThrottle>(
                      kTestResponseHeaderName, kTestResponseHeaderValue));
              return ret;
            });
          }));

  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  renderer_loader_factory.SendNow();
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);

  EXPECT_EQ(GetLastPendingRequest()->request.headers.GetHeader(
                kTestResponseHeaderName),
            kTestResponseHeaderValue);
}

class FetchLaterKeepAliveURLLoaderServiceRetryTest
    : public FetchLaterKeepAliveURLLoaderServiceTest {
 protected:
  void SetUp() override {
    feature_list().InitWithFeaturesAndParameters(
        {{blink::features::kFetchLaterAPI, {}},
         {blink::features::kKeepAliveInBrowserMigration,
          {{"disconnected_loader_timeout_seconds",
            base::NumberToString(
                kDisconnectedLoaderTimeoutForTesting.InSeconds())}}},
         {blink::features::kFetchRetry,
          {{"max_retry_count", "2"},
           {"min_retry_delta", "1s"},
           {"min_retry_backoff", "1.0"},
           {"max_retry_age", "1d"}}}},
        {});
    KeepAliveURLLoaderServiceTestBase::SetUp();
  }
};

// Verifies that a `FetchLater` retry scheduled after `WebContents` destruction
// still invokes the throttle factory and applies throttles to the retry.
TEST_F(FetchLaterKeepAliveURLLoaderServiceRetryTest,
       FetchLaterThrottleAppliesOnRetryAfterWebContentsDestroyed) {
  int throttle_calls = 0;
  bool saw_retry_header = false;
  FetchLaterThrottleContentBrowserClient browser_client(
      base::BindLambdaForTesting(
          [&](WebContents* wc)
              -> ContentBrowserClient::FetchLaterURLLoaderThrottleFactory {
            return base::BindLambdaForTesting([&]() {
              throttle_calls++;
              std::vector<std::unique_ptr<blink::URLLoaderThrottle>> ret;
              ret.emplace_back(
                  std::make_unique<RetryHeaderCancelingURLLoaderThrottle>(
                      &saw_retry_header));
              return ret;
            });
          }));

  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  auto request = CreateFetchLaterResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions retry_options;
  retry_options.max_attempts = 1;
  retry_options.initial_delay = base::Seconds(1);
  retry_options.retry_after_unload = true;
  request.fetch_retry_options = retry_options;

  renderer_loader_factory.CreateLoader(request);
  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(/*request_id=*/1);
  ASSERT_TRUE(loader);

  // Destroy the initiating WebContents, then open a replacement WebContents
  // with the same NetworkIsolationKey before starting the deferred request so
  // retry eligibility is satisfied while the original WebContents is gone.
  DeleteContents();
  SetContents(CreateTestWebContents());
  test_web_contents()->NavigateAndCommit(GURL("https://example.com"));

  // Disconnect the renderer loader and drain immediate UI tasks via
  // NumPending() (without advancing MOCK_TIME).
  renderer_loader_factory.reset_remote_fetch_later_loader();
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  EXPECT_EQ(throttle_calls, 1);
  ASSERT_TRUE(loader);

  // Fail attempt 1 with a retryable error to trigger retry scheduling.
  GetLastPendingRequest()->client->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_CONNECTION_REFUSED));
  ASSERT_EQ(network_url_loader_factory().NumPending(), 0);
  ASSERT_TRUE(loader);
  ASSERT_TRUE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));

  // Advance MOCK_TIME to the retry delay; attempt 2 must invoke the throttle
  // factory, see the Retry-Attempts header, and synchronously cancel.
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(loader);
  EXPECT_EQ(throttle_calls, 2);
  EXPECT_TRUE(saw_retry_header);
  EXPECT_EQ(network_url_loader_factory().NumPending(), 0);
}

// Verifies that the default `CreateFetchLaterURLLoaderThrottleFactory()` does
// not delegate to `CreateURLLoaderThrottles()`.
TEST_F(FetchLaterKeepAliveURLLoaderServiceTest,
       DefaultFetchLaterThrottleFactoryDoesNotCallNavigationThrottles) {
  NavigationOnlyThrottleContentBrowserClient browser_client;
  FakeRemoteFetchLaterLoaderFactory renderer_loader_factory;
  BindFetchLaterLoaderFactory(renderer_loader_factory);

  renderer_loader_factory.CreateLoader(
      CreateFetchLaterResourceRequest(GURL(kTestRequestUrl)));
  renderer_loader_factory.SendNow();
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);

  EXPECT_FALSE(browser_client.navigation_throttles_called());
}

// Verifies that regular keepalive factories do not run throttles from
// `CreateFetchLaterURLLoaderThrottleFactory()` because non-`fetchLater()`
// keepalive requests already run renderer-side throttles.
TEST_F(KeepAliveURLLoaderServiceTest,
       RegularKeepAliveFactoryDoesNotRunFetchLaterThrottles) {
  bool throttle_created = false;
  FetchLaterThrottleContentBrowserClient browser_client(
      base::BindLambdaForTesting(
          [&](WebContents* wc)
              -> ContentBrowserClient::FetchLaterURLLoaderThrottleFactory {
            return base::BindLambdaForTesting([&]() {
              throttle_created = true;
              std::vector<std::unique_ptr<blink::URLLoaderThrottle>> ret;
              ret.emplace_back(std::make_unique<ConfigurableURLLoaderThrottle>(
                  /*deferring=*/false, /*canceling_before_start=*/true,
                  /*canceling_before_redirect=*/false));
              return ret;
            });
          }));

  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  renderer_loader_factory.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);

  EXPECT_FALSE(throttle_created);
}

class KeepAliveURLLoaderServiceRetryTest
    : public KeepAliveURLLoaderServiceTestBase {
 protected:
  static constexpr int kMaxRetryCountForTesting = 10;
  static constexpr base::TimeDelta kMinRetryDeltaForTesting = base::Seconds(10);
  static constexpr double kMinRetryBackoffFactorForTesting = 10.0;
  static constexpr base::TimeDelta kMaxRetryAgeForTesting = base::Days(1);
  static constexpr base::TimeDelta kDisconnectedLoaderTimeoutForTesting =
      base::Seconds(30);

  void SetUp() override {
    feature_list().InitWithFeaturesAndParameters(
        {{blink::features::kKeepAliveInBrowserMigration,
          {{"disconnected_loader_timeout_seconds",
            base::NumberToString(
                kDisconnectedLoaderTimeoutForTesting.InSeconds())}}},
         {blink::features::kFetchRetry,
          {
              {"max_retry_count",
               base::NumberToString(kMaxRetryCountForTesting)},
              {"min_retry_delta",
               base::NumberToString(kMinRetryDeltaForTesting.InSeconds()) +
                   "s"},
              {"min_retry_backoff",
               base::NumberToString(kMinRetryBackoffFactorForTesting)},
              {"max_retry_age",
               base::NumberToString(kMaxRetryAgeForTesting.InDays()) + "d"},
          }}},
        {});
    KeepAliveURLLoaderServiceTestBase::SetUp();
  }
};

// Test that setting retry options above the feature-param controlled limits
// results in adjustment of some of the options.
TEST_F(KeepAliveURLLoaderServiceRetryTest, AboveRetryLimits) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = kMaxRetryCountForTesting + 10;
  options.initial_delay = kMinRetryDeltaForTesting + base::Seconds(10);
  options.backoff_factor = kMinRetryBackoffFactorForTesting + 10.0;
  options.max_age = kMaxRetryAgeForTesting + base::Seconds(10);
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  // Max attempt will adjust to the feature param-controlled max attempt,
  // instead of using the requested max attempt.
  EXPECT_NE(loader->GetMaxAttemptsForRetry(), options.max_attempts);
  EXPECT_EQ(loader->GetMaxAttemptsForRetry(), kMaxRetryCountForTesting);

  // Initial delay will follow the requested initial delay, since it's ok to
  // exceed the feature param-controlled minimum initial delay.
  EXPECT_EQ(loader->GetInitialTimeDeltaForRetry(), options.initial_delay);
  EXPECT_NE(loader->GetInitialTimeDeltaForRetry(), kMinRetryDeltaForTesting);

  // Backoff factor will follow the requested backoff factor, since it's ok to
  // exceed the feature param-controlled minimum backoff factor.
  EXPECT_EQ(loader->GetBackoffFactorForRetry(), options.backoff_factor);
  EXPECT_NE(loader->GetBackoffFactorForRetry(),
            kMinRetryBackoffFactorForTesting);

  // Max age will adjust to the feature param-controlled max age,
  // instead of using the requested max age.
  EXPECT_NE(loader->GetMaxAgeForRetry(), options.max_age);
  EXPECT_EQ(loader->GetMaxAgeForRetry(), kMaxRetryAgeForTesting);
}

// Test that setting retry options below the feature-param controlled limits
// results in adjustment of some of the options.
TEST_F(KeepAliveURLLoaderServiceRetryTest, BelowRetryLimits) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = kMaxRetryCountForTesting - 1;
  options.initial_delay = kMinRetryDeltaForTesting - base::Milliseconds(10);
  options.backoff_factor = kMinRetryBackoffFactorForTesting - 1.0;
  options.max_age = kMaxRetryAgeForTesting - base::Seconds(10);
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  // Max attempt will follow the requested options, since it's ok to go below
  // the feature param-controlled minimum max attempt.
  EXPECT_EQ(loader->GetMaxAttemptsForRetry(), options.max_attempts);
  EXPECT_NE(loader->GetMaxAttemptsForRetry(), kMaxRetryCountForTesting);

  // Initial delay will adjust to the feature param-controlled min initial
  // delay, instead of using the requested initial delay.
  EXPECT_NE(loader->GetInitialTimeDeltaForRetry(), options.initial_delay);
  EXPECT_EQ(loader->GetInitialTimeDeltaForRetry(), kMinRetryDeltaForTesting);

  // Backoff factor will adjust to the feature param-controlled min backoff
  // factor, instead of using the requested backoff factor.
  EXPECT_NE(loader->GetBackoffFactorForRetry(), options.backoff_factor);
  EXPECT_EQ(loader->GetBackoffFactorForRetry(),
            kMinRetryBackoffFactorForTesting);

  // Max age will follow the requested options, since it's ok to go below the
  // feature param-controlled minimum max age.
  EXPECT_EQ(loader->GetMaxAgeForRetry(), options.max_age);
  EXPECT_NE(loader->GetMaxAgeForRetry(), kMaxRetryAgeForTesting);
}

// Test that setting only the max attempt would cause the other options to use
// default values set by the feature params.
TEST_F(KeepAliveURLLoaderServiceRetryTest, RetryLimitsDefaults) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  // Max attempt will follow the requested options.
  EXPECT_EQ(loader->GetMaxAttemptsForRetry(), options.max_attempts);
  EXPECT_NE(loader->GetMaxAttemptsForRetry(), kMaxRetryCountForTesting);

  // All other options will use the feature param-controlled values.
  EXPECT_EQ(loader->GetInitialTimeDeltaForRetry(), kMinRetryDeltaForTesting);
  EXPECT_EQ(loader->GetBackoffFactorForRetry(),
            kMinRetryBackoffFactorForTesting);
  EXPECT_EQ(loader->GetMaxAgeForRetry(), kMaxRetryAgeForTesting);
}

// Test which errors are eligible for retry.
TEST_F(KeepAliveURLLoaderServiceRetryTest, ErrorCodeRetryEligibility) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  net::Error eligible_errors[] = {
      net::ERR_TIMED_OUT, net::ERR_CONNECTION_TIMED_OUT,
      net::ERR_CONNECTION_CLOSED, net::ERR_CONNECTION_REFUSED,
      net::ERR_CONNECTION_RESET, net::ERR_CONNECTION_FAILED,
      net::ERR_ADDRESS_UNREACHABLE, net::ERR_NETWORK_CHANGED,
      // Proxy/tunnel-specific connection issues.
      net::ERR_TUNNEL_CONNECTION_FAILED, net::ERR_PROXY_CONNECTION_FAILED,
      net::ERR_SOCKS_CONNECTION_FAILED, net::ERR_HTTP2_PING_FAILED,
      net::ERR_HTTP2_PROTOCOL_ERROR, net::ERR_QUIC_PROTOCOL_ERROR,
      // DNS failures.
      net::ERR_NAME_NOT_RESOLVED, net::ERR_INTERNET_DISCONNECTED,
      net::ERR_NAME_RESOLUTION_FAILED};
  for (net::Error error : eligible_errors) {
    ASSERT_TRUE(
        loader->IsEligibleForRetry(network::URLLoaderCompletionStatus(error)))
        << " Should be eligible for retry: " << error;
  }
  // Not passing an error code is possible for disconnect loader timeout
  // failure.
  ASSERT_TRUE(loader->IsEligibleForRetry(std::nullopt));
  // Other error codes are not eligible for retry. Testing a sample here.
  ASSERT_FALSE(
      loader->IsEligibleForRetry(network::URLLoaderCompletionStatus(net::OK)));
  ASSERT_FALSE(loader->IsEligibleForRetry(
      network::URLLoaderCompletionStatus(net::ERR_ABORTED)));
}

// Test failing with an eligible error with OnComplete causes the fetch to be
// retried.
TEST_F(KeepAliveURLLoaderServiceRetryTest, OnCompleteWillBeRetried) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  loader->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_NETWORK_CHANGED));
  EXPECT_TRUE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));
}
// Test which errors are eligible for retry when opting in to retry only if the
// server is not reached yet.
TEST_F(KeepAliveURLLoaderServiceRetryTest,
       ErrorCodeRetryEligibility_OnlyIfServerUnreached) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  options.retry_only_if_server_unreached = true;
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  net::Error eligible_errors[] = {
      net::ERR_CONNECTION_REFUSED,       net::ERR_ADDRESS_UNREACHABLE,
      net::ERR_TUNNEL_CONNECTION_FAILED, net::ERR_PROXY_CONNECTION_FAILED,
      net::ERR_SOCKS_CONNECTION_FAILED,  net::ERR_NAME_NOT_RESOLVED,
      net::ERR_NAME_RESOLUTION_FAILED};
  for (net::Error error : eligible_errors) {
    ASSERT_TRUE(
        loader->IsEligibleForRetry(network::URLLoaderCompletionStatus(error)))
        << " Should be eligible for retry: " << error;
  }
  net::Error ineligible_errors[] = {
      net::ERR_TIMED_OUT, net::ERR_CONNECTION_TIMED_OUT,
      net::ERR_CONNECTION_CLOSED, net::ERR_CONNECTION_RESET,
      net::ERR_CONNECTION_FAILED, net::ERR_NETWORK_CHANGED,
      // Proxy/tunnel-specific connection issues.
      net::ERR_HTTP2_PING_FAILED, net::ERR_HTTP2_PROTOCOL_ERROR,
      net::ERR_QUIC_PROTOCOL_ERROR,
      // DNS failures.
      net::ERR_INTERNET_DISCONNECTED};
  for (net::Error error : ineligible_errors) {
    ASSERT_FALSE(
        loader->IsEligibleForRetry(network::URLLoaderCompletionStatus(error)))
        << " Should not be eligible for retry: " << error;
  }
  // Not passing an error code is possible for disconnect loader timeout
  // failure. We can't guarantee that the server has not been reached yet since
  // there's no error information.
  ASSERT_FALSE(loader->IsEligibleForRetry(std::nullopt));
  // Other error codes are also not eligible for retry. Testing a sample here.
  ASSERT_FALSE(
      loader->IsEligibleForRetry(network::URLLoaderCompletionStatus(net::OK)));
  ASSERT_FALSE(loader->IsEligibleForRetry(
      network::URLLoaderCompletionStatus(net::ERR_ABORTED)));
}

// Test failing with an eligible error with CancelWithStatus causes the fetch to
// be retreid.
TEST_F(KeepAliveURLLoaderServiceRetryTest, CancelWithStatusWillBeRetried) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  loader->CancelWithStatus(
      network::URLLoaderCompletionStatus(net::ERR_NETWORK_CHANGED));
  EXPECT_TRUE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));
}

// Test that failing a request with no retry options won't be retried.
TEST_F(KeepAliveURLLoaderServiceRetryTest, NoRetryOptionsWillNotBeRetried) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  loader->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_NETWORK_CHANGED));
  // The loader is deleted as it can't be retried.
  EXPECT_FALSE(loader.get());
}

// Test that failing a request to non-HTTPs will not be retried.
TEST_F(KeepAliveURLLoaderServiceRetryTest, NonHTTPSWillNotBeRetried) {
#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/434660312): Re-enable on macOS 26 once issues with
  // unexpected test timeout failures are resolved.
  if (base::mac::MacOSMajorVersion() == 26) {
    GTEST_SKIP() << "Disabled on macOS Tahoe.";
  }
#endif

  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL("http://foo.com"));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  loader->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_NETWORK_CHANGED));

  // The loader is deleted after max age, as it can't be retried, and the error
  // gets forwarded at that time.
  EXPECT_FALSE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));
  EXPECT_CALL(
      renderer_loader_client,
      OnComplete(network::URLLoaderCompletionStatus(net::ERR_NETWORK_CHANGED)))
      .Times(1);
  task_environment()->FastForwardBy(loader->GetMaxAgeForRetry());
  EXPECT_FALSE(loader.get());
}

// Test that failing a request using a POST method will not be retried if the
// retry options doesn't specify it wants to retry non-idempotent failures.
TEST_F(KeepAliveURLLoaderServiceRetryTest,
       POSTWillNotBeRetriedUnlessRequested) {
#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/434660312): Re-enable on macOS 26 once issues with
  // unexpected test timeout failures are resolved.
  if (base::mac::MacOSMajorVersion() == 26) {
    GTEST_SKIP() << "Disabled on macOS Tahoe.";
  }
#endif

  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;
  resource_request.method = "POST";

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  loader->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_NETWORK_CHANGED));

  // The loader is deleted after max age, as it can't be retried, and the error
  // gets forwarded at that time.
  EXPECT_FALSE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));
  EXPECT_CALL(
      renderer_loader_client,
      OnComplete(network::URLLoaderCompletionStatus(net::ERR_NETWORK_CHANGED)))
      .Times(1);
  task_environment()->FastForwardBy(loader->GetMaxAgeForRetry());
  EXPECT_FALSE(loader.get());
}

// Test that fail all attempts will forward the last error.
TEST_F(KeepAliveURLLoaderServiceRetryTest,
       FailedMaxAttemptWillForwardLastError) {
#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/434660312): Re-enable on macOS 26 once issues with
  // unexpected test timeout failures are resolved.
  if (base::mac::MacOSMajorVersion() == 26) {
    GTEST_SKIP() << "Disabled on macOS Tahoe.";
  }
#endif
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  // First failure.
  loader->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_NETWORK_CHANGED));
  EXPECT_TRUE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));

  // Second failure.
  loader->OnComplete(network::URLLoaderCompletionStatus(net::ERR_TIMED_OUT));
  // We can only retry once, since that's the max attempt set.
  EXPECT_FALSE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));
  EXPECT_FALSE(loader->IsForwardURLLoadStarted());

  // The renderer should get the latest OnComplete call when we hit the max age.
  EXPECT_CALL(
      renderer_loader_client,
      OnComplete(network::URLLoaderCompletionStatus(net::ERR_TIMED_OUT)))
      .Times(1);
  task_environment()->FastForwardBy(loader->GetMaxAgeForRetry());
  // Note that we can't check IsForwardURLLoadStarted() here as we delete the
  // loader after the OnComplete is forwarded.
  EXPECT_FALSE(loader.get());
}

// Test that failing a request after it has received a response will not be
// retried.
TEST_F(KeepAliveURLLoaderServiceRetryTest, ReceivedResponseWillNotBeRetried) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  loader->OnReceiveResponse(
      CreateResponseHead({{kTestResponseHeaderName, kTestResponseHeaderValue}}),
      /*body=*/{}, std::nullopt);
  loader->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_NETWORK_CHANGED));

  // The loader can't be retried. Note that it won't be immediately deleted like
  // in other cases, because it will forward the response to the renderer.
  EXPECT_TRUE(loader->IsForwardURLLoadStarted());
}

// Regression test for crbug.com/511819962: Test that retrying a request after a
// redirect resets the per-attempt request state, so that the retried response
// is forwarded with only the redirects from the retried attempt.
TEST_F(KeepAliveURLLoaderServiceRetryTest,
       RetryAfterRedirectResetsPerAttemptState) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);

  // Simulate the first attempt receiving a redirect, then failing with a
  // retriable error before the redirected request completes.
  loader->EndReceiveRedirect(CreateRedirectInfo(GURL(kTestRedirectRequestUrl)),
                             CreateResponseHead({{kTestResponseHeaderName,
                                                  kTestResponseHeaderValue}}));
  loader->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_NAME_NOT_RESOLVED));
  ASSERT_TRUE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));
  ASSERT_FALSE(loader->IsForwardURLLoadStarted());

  // Fast-forward so the scheduled retry runs and starts a new request from the
  // original URL. The first attempt's loader has been reset, so only the
  // retried request remains pending.
  task_environment()->FastForwardBy(kMinRetryDeltaForTesting);
  ASSERT_TRUE(loader.get());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  EXPECT_EQ(GetLastPendingRequest()->request.url, GURL(kTestRequestUrl));

  // Simulate the retried request receiving a response without redirecting.
  // The renderer should only see the response from the retried attempt and not
  // the redirect from the failed first attempt.
  EXPECT_CALL(renderer_loader_client, OnReceiveRedirect(_, _)).Times(0);
  EXPECT_CALL(renderer_loader_client,
              OnReceiveResponse(ResponseHasHeader(kTestResponseHeaderName,
                                                  kTestResponseHeaderValue),
                                _, Eq(std::nullopt)))
      .Times(1);
  loader->OnReceiveResponse(
      CreateResponseHead({{kTestResponseHeaderName, kTestResponseHeaderValue}}),
      /*body=*/{}, std::nullopt);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return loader && loader->IsForwardURLLoadStarted(); }));
}

// Test that hitting the redirect limit won't trigger a retry.
TEST_F(KeepAliveURLLoaderServiceRetryTest,
       ExceededRedirectLimitWillNotBeRetried) {
#if BUILDFLAG(IS_MAC)
  // TODO(crbug.com/434660312): Re-enable on macOS 26 once issues with
  // unexpected test timeout failures are resolved.
  if (base::mac::MacOSMajorVersion() == 26) {
    GTEST_SKIP() << "Disabled on macOS Tahoe.";
  }
#endif
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 2;
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);

  // Simulate hitting kMaxRedirects - 1 redirects, then failing the request.
  for (int i = 1; i < net::URLRequest::kMaxRedirects; ++i) {
    loader->EndReceiveRedirect(
        CreateRedirectInfo(GURL(kTestRedirectRequestUrl)),
        CreateResponseHead(
            {{kTestResponseHeaderName, kTestResponseHeaderValue}}));
  }
  loader->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_NETWORK_CHANGED));
  // The load should be eligible for retry still.
  EXPECT_TRUE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));
  EXPECT_FALSE(loader->IsForwardURLLoadStarted());

  // But if we hit another redirect, the loader will fail with
  // TOO_MANY_REDIRECTS, which is not retriable.
  loader->EndReceiveRedirect(CreateRedirectInfo(GURL(kTestRedirectRequestUrl)),
                             CreateResponseHead({{kTestResponseHeaderName,
                                                  kTestResponseHeaderValue}}));

  // The loader can't be retried. Note that it won't be immediately deleted like
  // in other cases, because it will forward the redirects to the renderer, but
  // only after it reached the max age.
  EXPECT_FALSE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));
  EXPECT_FALSE(loader->IsForwardURLLoadStarted());

  // After hitting max age, the redirects will be forwarded.
  EXPECT_CALL(renderer_loader_client, OnReceiveRedirect(_, _)).Times(1);
  task_environment()->FastForwardBy(loader->GetMaxAgeForRetry());
  EXPECT_TRUE(loader->IsForwardURLLoadStarted());
}

// Check that a retrying loader will be deleted when it reaches max age.
TEST_F(KeepAliveURLLoaderServiceRetryTest, SelfDeletionOnMaxAge) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 10;
  options.max_age = base::Seconds(10);
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Simmulate failure that will cause the loader to attempt retry.
  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  loader->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_NETWORK_CHANGED));
  EXPECT_TRUE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));

  // Fast forwards to just before the max age timeout fires.
  task_environment()->FastForwardBy(options.max_age.value() - base::Seconds(5));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  EXPECT_TRUE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));

  // Fast forward to after the max age timeout fires.
  task_environment()->FastForwardBy(base::Seconds(10));

  // The loader should be deleted after hitting max age.
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(loader.get());
}

// Test that when a request completes with an error ineligible for retry, and
// the renderer subsequently disconnects, the loader will not attempt to retry.
TEST_F(KeepAliveURLLoaderServiceRetryTest,
       IneligibleErrorWillNotBeRetriedOnDisconnect) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 10;
  options.max_age = base::Days(1);
  options.retry_after_unload = true;
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  EXPECT_EQ(network_url_loader_factory().NumPending(), 1);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);

  // Complete with an ineligible error.
  loader->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_NETWORK_ACCESS_REVOKED));

  // The request is not eligible for retry, but the loader is kept alive to
  // delay sending the error until max_age is reached.
  EXPECT_FALSE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // Disconnects and unbinds the receiver client & remote loader.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  {
    base::RunLoop run_loop;
    run_loop.QuitWhenIdle();
    run_loop.Run();
  }

  // Fast forward by the disconnect timeout so OnDisconnectedLoaderTimerFired
  // runs.
  task_environment()->FastForwardBy(kDisconnectedLoaderTimeoutForTesting);

  // Because the previous completion status was an ineligible error,
  // OnDisconnectedLoaderTimerFired should not schedule a retry and should
  // delete the loader.
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_FALSE(loader.get());
}

// Test that when no completion result is received before renderer
// disconnection, the loader will attempt a retry upon disconnect timer firing
// if configured.
TEST_F(KeepAliveURLLoaderServiceRetryTest, NoResultWillBeRetriedOnDisconnect) {
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 10;
  options.max_age = base::Days(1);
  options.retry_after_unload = true;
  resource_request.fetch_retry_options = options;

  // Loads keepalive request:
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  EXPECT_EQ(network_url_loader_factory().NumPending(), 1);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);

  // Disconnect without completing the request.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  {
    base::RunLoop run_loop;
    run_loop.QuitWhenIdle();
    run_loop.Run();
  }

  // Fast forward by the disconnect timeout so OnDisconnectedLoaderTimerFired
  // runs.
  task_environment()->FastForwardBy(kDisconnectedLoaderTimeoutForTesting);

  // Because there was no completion status yet, OnDisconnectedLoaderTimerFired
  // should schedule a retry and keep the loader alive.
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  EXPECT_TRUE(loader.get());
  if (loader) {
    EXPECT_TRUE(loader->IsAttemptingRetry(/*include_failed_retry=*/false));
  }
}

TEST_F(KeepAliveURLLoaderServiceRetryTest,
       ClearKeepAliveURLLoadersInactiveOnlyAbortsScheduledRetry) {
  FakeRemoteURLLoaderFactory renderer_loader_factory_1;
  MockReceiverURLLoaderClient renderer_loader_client_1;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory_1);

  FakeRemoteURLLoaderFactory renderer_loader_factory_2;
  MockReceiverURLLoaderClient renderer_loader_client_2;
  renderer_loader_factory_1.Clone(
      renderer_loader_factory_2.BindNewPipeAndPassReceiver());
  renderer_loader_factory_1.FlushForTesting();

  // Loader 1: active in-flight request (no retry).
  renderer_loader_factory_1.CreateLoaderAndStart(
      CreateResourceRequest(GURL(kTestRequestUrl)),
      renderer_loader_client_1.BindNewPipeAndPassRemote());

  // Loader 2: request with retry options that fails and waits to retry (so its
  // network URLLoader is reset).
  auto retry_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 3;
  retry_request.fetch_retry_options = options;
  renderer_loader_factory_2.CreateLoaderAndStart(
      retry_request, renderer_loader_client_2.BindNewPipeAndPassRemote());
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 2u);

  GetLastPendingRequest()->client->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_NAME_NOT_RESOLVED));
  GetLastPendingRequest()->client.FlushForTesting();
  ASSERT_EQ(loader_service().NumLoadersAttemptingRetryForTesting(
                /*include_failed_retry=*/false),
            1u);

  // Clearing only inactive loaders (`DATA_TYPE_AVOID_CLOSING_CONNECTIONS`) must
  // abort the waiting-to-retry loader without aborting the active in-flight
  // loader.
  std::vector<base::UnguessableToken> cancelled_tokens =
      loader_service().ClearKeepAliveURLLoaders(
          base::NullCallback(), /*clear_active_loaders=*/false,
          /*clear_inactive_loaders=*/true);
  EXPECT_TRUE(cancelled_tokens.empty());
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  EXPECT_EQ(loader_service().NumLoadersAttemptingRetryForTesting(
                /*include_failed_retry=*/false),
            0u);
}

namespace {

enum class KeepAliveDestroyHookPoint {
  kOnKeepaliveRequestFinished,
  kOnKeepAliveRequestTokenReleased,
};

class TokenKeepAliveBrowserClient : public ContentBrowserClient {
 public:
  explicit TokenKeepAliveBrowserClient(
      std::optional<KeepAliveDestroyHookPoint> nested_loop_hook = std::nullopt)
      : nested_loop_hook_(nested_loop_hook) {}

  base::ScopedClosureRunner AcquireFetchKeepAliveRequestHold(
      BrowserContext&) override {
    ++created_count_;
    return base::ScopedClosureRunner(base::BindLambdaForTesting([this]() {
      ++released_count_;
      if (nested_loop_hook_ ==
          KeepAliveDestroyHookPoint::kOnKeepAliveRequestTokenReleased) {
        SpinNestedRunLoop();
      }
    }));
  }

  void OnKeepaliveRequestFinished() override {
    ++finished_count_;
    if (nested_loop_hook_ ==
        KeepAliveDestroyHookPoint::kOnKeepaliveRequestFinished) {
      SpinNestedRunLoop();
    }
  }

  int created_count() const { return created_count_; }
  int released_count() const { return released_count_; }
  int finished_count() const { return finished_count_; }
  bool nested_loop_ran() const { return nested_loop_ran_; }

 private:
  void SpinNestedRunLoop() {
    nested_loop_ran_ = true;
    base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
    run_loop.QuitWhenIdle();
    run_loop.Run();
  }

  std::optional<KeepAliveDestroyHookPoint> nested_loop_hook_;
  int created_count_ = 0;
  int released_count_ = 0;
  int finished_count_ = 0;
  bool nested_loop_ran_ = false;
};

}  // namespace

TEST_F(KeepAliveURLLoaderServiceRetryTest,
       FetchRetryReleasesKeepAliveTokenOnDisconnectTimeout) {
  TokenKeepAliveBrowserClient browser_client;
  ScopedContentBrowserClientSetting client_setting(&browser_client);
  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 10;
  options.max_age = base::Days(1);
  options.retry_after_unload = true;
  resource_request.fetch_retry_options = options;

  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);
  EXPECT_EQ(browser_client.created_count(), 1);
  EXPECT_EQ(browser_client.released_count(), 0);

  // Disconnect and fast forward past the disconnect timeout so the loader
  // enters FetchRetry wait and releases the token early.
  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  task_environment()->FastForwardBy(kDisconnectedLoaderTimeoutForTesting);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);
  EXPECT_EQ(browser_client.released_count(), 1);

  // Later destroying the loader must not run the token a second time.
  loader_service().ClearKeepAliveURLLoaders(base::NullCallback(),
                                            /*clear_active_loaders=*/false,
                                            /*clear_inactive_loaders=*/true);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
  EXPECT_EQ(browser_client.released_count(), 1);
}

// Verifies that `SetPriority()` is a safe no-op after a throttle synchronously
// cancels a retry-enabled request and resets `url_loader_` while the loader
// remains alive to delay the error notification.
TEST_F(KeepAliveURLLoaderServiceRetryTest,
       SetPriorityAfterSynchronousThrottleCancellation) {
  SetConfigurableThrottleForTesting(/*deferring=*/false,
                                    /*canceling_before_start=*/true,
                                    /*canceling_before_redirect=*/false);

  FakeRemoteURLLoaderFactory renderer_loader_factory;
  MockReceiverURLLoaderClient renderer_loader_client;
  BindKeepAliveURLLoaderFactory(renderer_loader_factory);

  auto resource_request = CreateResourceRequest(GURL(kTestRequestUrl));
  network::FetchRetryOptions options;
  options.max_attempts = 1;
  options.max_age = base::Seconds(10);
  resource_request.fetch_retry_options = options;

  // Throttle synchronously cancels before start with net::ERR_ABORTED, which
  // resets `url_loader_` while keeping the loader alive until `max_age`.
  renderer_loader_factory.CreateLoaderAndStart(
      resource_request, renderer_loader_client.BindNewPipeAndPassRemote());
  ASSERT_EQ(network_url_loader_factory().NumPending(), 0);
  ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);

  base::WeakPtr<KeepAliveURLLoader> loader =
      loader_service().GetLoaderWithRequestIdForTesting(
          FakeRemoteURLLoaderFactory::kRequestId);
  ASSERT_TRUE(loader);

  // Forwarding SetPriority() over Mojo after `url_loader_.reset()` must not
  // crash.
  renderer_loader_factory.SetPriority(net::RequestPriority::LOW,
                                      /*intra_priority_value=*/0);
  ASSERT_TRUE(loader);
  EXPECT_EQ(loader_service().NumLoadersForTesting(), 1u);

  // After max_age, CancelWithStatusInternal() starts forwarding and renderer
  // disconnection cleans up the loader.
  task_environment()->FastForwardBy(options.max_age.value());
  ASSERT_TRUE(loader);

  renderer_loader_client.ResetReceiver();
  renderer_loader_factory.reset_remote_url_loader();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return loader_service().NumLoadersForTesting() == 0u; }));
  EXPECT_FALSE(loader);
}

namespace {

class KeepAliveURLLoaderServiceNestedRunLoopTest
    : public KeepAliveURLLoaderServiceTest,
      public testing::WithParamInterface<KeepAliveDestroyHookPoint> {
 protected:
  template <typename QueueEventsFn>
  void RunNestedLoopTest(QueueEventsFn queue_events) {
    TokenKeepAliveBrowserClient browser_client(GetParam());
    ScopedContentBrowserClientSetting client_setting(&browser_client);
    FakeRemoteURLLoaderFactory renderer_loader_factory;
    MockReceiverURLLoaderClient renderer_loader_client;
    BindKeepAliveURLLoaderFactory(renderer_loader_factory);

    renderer_loader_factory.CreateLoaderAndStart(
        CreateResourceRequest(GURL(kTestRequestUrl)),
        renderer_loader_client.BindNewPipeAndPassRemote());
    ASSERT_EQ(network_url_loader_factory().NumPending(), 1);
    ASSERT_EQ(loader_service().NumLoadersForTesting(), 1u);
    base::WeakPtr<KeepAliveURLLoader> loader =
        loader_service().GetLoaderWithRequestIdForTesting(
            FakeRemoteURLLoaderFactory::kRequestId);
    ASSERT_TRUE(loader);

    queue_events(renderer_loader_factory, renderer_loader_client);

    // Flush pending Mojo tasks without advancing mock time so
    // `disconnected_loader_timer_` cannot fire ahead of the queued response.
    task_environment()->FastForwardBy(base::TimeDelta());
    EXPECT_FALSE(loader);
    EXPECT_EQ(loader_service().NumLoadersForTesting(), 0u);
    EXPECT_TRUE(browser_client.nested_loop_ran());
    EXPECT_EQ(browser_client.finished_count(), 1);
    EXPECT_EQ(browser_client.released_count(), 1);
  }
};

// Regression tests for crbug.com/595843667: a nested run loop inside
// `~KeepAliveURLLoader()` embedder teardown hooks must not dispatch queued Mojo
// messages or timers onto the partially-destroyed loader.
TEST_P(KeepAliveURLLoaderServiceNestedRunLoopTest,
       DeleteSelfDuringOnReceiveResponseWithPendingOnComplete) {
  RunNestedLoopTest([&](FakeRemoteURLLoaderFactory& renderer_loader_factory,
                        MockReceiverURLLoaderClient& renderer_loader_client) {
    renderer_loader_client.ResetReceiver();
    renderer_loader_factory.reset_remote_url_loader();
    // Flush pending disconnect notifications without advancing mock time past
    // `disconnected_loader_timer_`.
    task_environment()->FastForwardBy(base::TimeDelta());
    ASSERT_EQ(loader_service().NumDisconnectedLoadersForTesting(), 1u);

    auto* pending_request = GetLastPendingRequest();
    pending_request->client->OnReceiveResponse(
        CreateResponseHead(
            {{kTestResponseHeaderName, kTestResponseHeaderValue}}),
        /*body=*/{}, std::nullopt);
    pending_request->client->OnComplete(
        network::URLLoaderCompletionStatus(net::OK));
  });
}

TEST_P(KeepAliveURLLoaderServiceNestedRunLoopTest,
       DeleteSelfDuringForwardURLLoadWithPendingDisconnect) {
  RunNestedLoopTest([&](FakeRemoteURLLoaderFactory&,
                        MockReceiverURLLoaderClient& renderer_loader_client) {
    EXPECT_CALL(renderer_loader_client, OnComplete(_)).Times(1);
    auto* pending_request = GetLastPendingRequest();
    pending_request->client->OnComplete(
        network::URLLoaderCompletionStatus(net::ERR_FAILED));
    pending_request->client.reset();
  });
}

INSTANTIATE_TEST_SUITE_P(
    All,
    KeepAliveURLLoaderServiceNestedRunLoopTest,
    testing::Values(
        KeepAliveDestroyHookPoint::kOnKeepaliveRequestFinished,
        KeepAliveDestroyHookPoint::kOnKeepAliveRequestTokenReleased));

}  // namespace

}  // namespace content
