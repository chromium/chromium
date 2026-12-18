// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/loader/navigation_url_loader_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/variations/net/variations_http_headers.h"
#include "components/variations/variations.mojom.h"
#include "components/variations/variations_client.h"
#include "content/browser/loader/navigation_loader_interceptor.h"
#include "content/browser/loader/navigation_url_loader.h"
#include "content/browser/renderer_host/document_associated_data.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/navigation_request_info.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_package/prefetched_signed_exchange_cache.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_ui_data.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/url_loader_throttles.h"
#include "content/public/common/buildflags.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_client_hints_controller_delegate.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/test/test_navigation_url_loader_delegate.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/base/load_flags.h"
#include "net/base/mock_network_change_notifier.h"
#include "net/base/net_errors.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/proxy_resolution/configured_proxy_resolution_service.h"
#include "net/storage_access_api/status.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/redirect_info.h"
#include "net/url_request/url_request_context.h"
#include "net/url_request/url_request_context_builder.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/cookie_settings.h"
#include "services/network/pervasive_resources/shared_resource_checker.h"
#include "services/network/public/cpp/cors/origin_access_list.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/single_request_url_loader_factory.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/accept_ch_frame_observer.mojom.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/link_header.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/public/mojom/web_client_hints_types.mojom-shared.h"
#include "services/network/resource_scheduler/resource_scheduler_client.h"
#include "services/network/test/url_loader_context_for_tests.h"
#include "services/network/url_loader.h"
#include "services/network/url_request_context_owner.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/blink/public/common/navigation/navigation_params.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/loader/mixed_content.mojom.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_PLUGINS)
#include "content/public/browser/plugin_service.h"
#endif

namespace content {

using testing::Optional;

namespace {
class TestAcceptCHFrameInterceptor;
}  // namespace

class NavigationURLLoaderImplTest : public testing::Test {
 public:
  NavigationURLLoaderImplTest()
      : NavigationURLLoaderImplTest(
            BrowserTaskEnvironment::TimeSource::SYSTEM_TIME) {}

 protected:
  // Tests in this suite talk to real background test servers on separate
  // threads. Using real time by default prevents simulated clocks from
  // auto-advancing and prematurely firing navigation timeouts while the main
  // thread waits for server responses.
  explicit NavigationURLLoaderImplTest(
      BrowserTaskEnvironment::TimeSource time_source)
      : task_environment_(std::make_unique<BrowserTaskEnvironment>(
            base::test::TaskEnvironment::MainThreadType::IO,
            time_source)),
        network_change_notifier_(
            net::test::MockNetworkChangeNotifier::Create()) {
    browser_context_ = std::make_unique<TestBrowserContext>();
    http_test_server_.AddDefaultHandlers(
        base::FilePath(FILE_PATH_LITERAL("content/test/data")));
    dummy_navigation_server_.AddDefaultHandlers(
        base::FilePath(FILE_PATH_LITERAL("content/test/data")));

#if BUILDFLAG(ENABLE_PLUGINS)
    PluginService::GetInstance()->Init();
#endif
  }

 public:
  ~NavigationURLLoaderImplTest() override {
    browser_context_.reset();
    // Reset the BrowserTaskEnvironment to force destruction of the local
    // NetworkService, which is held in SequenceLocalStorage. This must happen
    // before destruction of |network_change_notifier_|, to allow observers to
    // be unregistered.
    task_environment_.reset();
  }

  void SetUp() override {
    // Do not create TestNavigationURLLoaderFactory as this tests creates
    // NavigationURLLoaders explicitly and TestNavigationURLLoaderFactory
    // interferes with that.
    rvh_test_enabler_ = std::make_unique<RenderViewHostTestEnabler>(
        RenderViewHostTestEnabler::NavigationURLLoaderFactoryType::kNone);
    web_contents_ = TestWebContents::Create(
        browser_context_.get(),
        SiteInstanceImpl::Create(browser_context_.get()));
  }

  void TearDown() override {
    pending_navigation_.reset();
    web_contents_.reset();
    if (client_hints_controller_delegate_.get()) {
      browser_context_->SetClientHintsControllerDelegate(nullptr);
      client_hints_controller_delegate_.reset();
    }
    rvh_test_enabler_.reset();
  }

  std::unique_ptr<NavigationURLLoaderImpl> CreateTestLoader(
      const GURL& url,
      const std::string& headers,
      const std::string& method,
      NavigationURLLoaderDelegate* delegate,
      blink::NavigationDownloadPolicy download_policy =
          blink::NavigationDownloadPolicy(),
      bool is_main_frame = true,
      bool upgrade_if_insecure = false,
      bool is_ad_tagged = false,
      std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors =
          {},
      std::optional<blink::LocalFrameToken> initiator_frame_token =
          std::nullopt,
      std::optional<url::Origin> initiator_origin = std::nullopt) {
    // NavigationURLLoader assumes that the corresponding FrameTreeNode has an
    // associated NavigationRequest. Use a hanging local URL rather than an
    // external domain so the background loader does not fail with DNS
    // resolution error and clear `FrameTreeNode::navigation_request()` while
    // the test runs nested message loops.
    // NOTE: This also creates and starts another `NavigationURLLoaderImpl`
    // (`NavigationRequest::loader_`) but it's not the `NavigationURLLoaderImpl`
    // being tested (=the return value of this method).
    if (!dummy_navigation_server_.Started()) {
      EXPECT_TRUE(dummy_navigation_server_.Start());
    }
    pending_navigation_ = NavigationSimulator::CreateBrowserInitiated(
        dummy_navigation_server_.GetURL("/hung"), web_contents_.get());
    pending_navigation_->Start();

    blink::mojom::BeginNavigationParamsPtr begin_params =
        blink::mojom::BeginNavigationParams::New(
            initiator_frame_token, std::nullopt /* initiator_state_token */,
            std::nullopt /* initiator_document_token */, headers,
            net::LOAD_NORMAL, false /* skip_service_worker */,
            blink::mojom::RequestContextType::LOCATION,
            blink::mojom::MixedContentContextType::kBlockable,
            false /* is_form_submission */,
            false /* was_initiated_by_link_click */,
            blink::mojom::ForceHistoryPush::kNo,
            GURL() /* searchable_form_url */,
            std::string() /* searchable_form_encoding */,
            GURL() /* client_side_redirect_url */,
            std::nullopt /* devtools_initiator_info */,
            nullptr /* trust_token_params */,
            base::TimeTicks() /* renderer_before_unload_start */,
            base::TimeTicks() /* renderer_before_unload_end */,
            base::TimeTicks() /* before_unload_dialog_opened */,
            base::TimeTicks() /* before_unload_dialog_closed */,
            false /* started_with_transient_activation */,
            false /* started_by_ad */, false /* is_container_initiated */,
            false /* has_rel_opener */,
            std::nullopt /* script_tool_invocation_id */,
            /*script_injector_host=*/"");

    auto common_params = blink::CreateCommonNavigationParams();
    common_params->url = url;
    common_params->initiator_origin = initiator_origin.has_value()
                                          ? *initiator_origin
                                          : url::Origin::Create(url);
    common_params->method = method;
    common_params->download_policy = download_policy;
    common_params->request_destination =
        network::mojom::RequestDestination::kDocument;
    url::Origin origin = url::Origin::Create(url);

    FrameTreeNodeId frame_tree_node_id =
        web_contents_->GetPrimaryMainFrame()->GetFrameTreeNodeId();

    bool is_primary_main_frame = is_main_frame;
    bool is_outermost_main_frame = is_main_frame;

    std::unique_ptr<NavigationRequestInfo> request_info(
        std::make_unique<NavigationRequestInfo>(
            std::move(common_params), std::move(begin_params),
            network::mojom::WebSandboxFlags::kNone,
            net::IsolationInfo::Create(
                net::IsolationInfo::RequestType::kMainFrame, origin, origin,
                net::SiteForCookies::FromUrl(url)),
            is_primary_main_frame, is_outermost_main_frame, is_main_frame,
            false /* are_ancestors_secure */, frame_tree_node_id,
            false /* report_raw_headers */,
            upgrade_if_insecure /* upgrade_if_insecure */,
            nullptr /* blob_url_loader_factory */,
            base::UnguessableToken::Create() /* devtools_navigation_token */,
            base::UnguessableToken::Create() /* devtools_frame_token */,
            nullptr /* client_security_state */, false /* is_pdf */,
            ChildProcessId() /* initiator_process_id */,
            std::nullopt /* initiator_document_token */,
            false /* allow_cookies_from_browser */,
            pending_navigation_->GetNavigationHandle()
                ->GetNavigationId() /* navigation_id */,
            is_ad_tagged /* is_ad_tagged */, false /* force_no_https_upgrade */,
            true /* is_visible */));

    return std::make_unique<NavigationURLLoaderImpl>(
        browser_context_.get(), browser_context_->GetDefaultStoragePartition(),
        std::move(request_info), nullptr /* navigation_ui_data */,
        nullptr /* service_worker_handle */,
        nullptr /* prefetched_signed_exchange_cache */, delegate,
        mojo::NullRemote() /* cookie_access_obsever */,
        mojo::NullRemote() /* trust_token_observer */,
        mojo::NullRemote() /* shared_dictionary_observer */,
        mojo::NullRemote() /* url_loader_network_observer */,
        /*devtools_observer=*/mojo::NullRemote(),
        /*device_bound_session_observer=*/mojo::NullRemote(),
        std::move(interceptors));
  }

  std::unique_ptr<NavigationURLLoaderImpl> CreateTestLoaderWithInterceptors(
      const GURL& url,
      NavigationURLLoaderDelegate* delegate,
      std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors) {
    return CreateTestLoader(url, std::string(), "GET", delegate,
                            blink::NavigationDownloadPolicy(),
                            /*is_main_frame=*/true,
                            /*upgrade_if_insecure=*/false,
                            /*is_ad_tagged=*/false, std::move(interceptors));
  }

  void AuthorizeBypassForPendingNavigation(const GURL& from_url,
                                           const GURL& target_url) {
    NavigationHandle* handle = pending_navigation_->GetNavigationHandle();
    NavigationHandle::SetBypassRedirectChecksForNextRedirect(
        handle->GetFrameTreeNodeId(), handle->GetNavigationId(), from_url,
        target_url);
  }

  // Requests |redirect_url|, which must return a HTTP 3xx redirect. It's also
  // used as the initial origin.
  // |request_method| is the method to use for the initial request.
  // |expected_redirect_method| is the method that is expected to be used for
  // the second request, after redirection.
  // |expected_origin_value| is the expected value for the Origin header after
  // redirection. If empty, expects that there will be no Origin header.
  // Returns the last `network::ResourceRequest` used.
  network::ResourceRequest HTTPRedirectOriginHeaderTest(
      const GURL& redirect_url,
      const std::string& request_method,
      const std::string& expected_redirect_method,
      const std::string& expected_origin_value,
      bool expect_request_fail = false) {
    TestNavigationURLLoaderDelegate delegate;
    auto loader = CreateTestLoader(
        redirect_url,
        base::StringPrintf(
            "%s: %s", net::HttpRequestHeaders::kOrigin,
            redirect_url.DeprecatedGetOriginAsURL().spec().c_str()),
        request_method, &delegate);
    loader->Start();
    delegate.WaitForRequestRedirected();
    loader->FollowRedirect({});

    EXPECT_EQ(expected_redirect_method, delegate.redirect_info().new_method);

    if (expect_request_fail) {
      delegate.WaitForRequestFailed();
    } else {
      delegate.WaitForResponseStarted();
    }

    network::ResourceRequest resource_request =
        loader->GetResourceRequestForTesting();

    // Note that there is no check for request success here because, for
    // purposes of testing, the request very well may fail. For example, if the
    // test redirects to an HTTPS server from an HTTP origin, thus it is cross
    // origin, there is not an HTTPS server in this unit test framework, so the
    // request would fail. However, that's fine, as long as the request headers
    // are in order and pass the checks below.
    if (expected_origin_value.empty()) {
      EXPECT_FALSE(
          resource_request.headers.HasHeader(net::HttpRequestHeaders::kOrigin));
    } else {
      EXPECT_THAT(
          resource_request.headers.GetHeader(net::HttpRequestHeaders::kOrigin),
          Optional(expected_origin_value));
    }
    return resource_request;
  }

  net::RedirectInfo NavigateAndReturnRedirectInfo(const GURL& url,
                                                  bool upgrade_if_insecure,
                                                  bool expect_request_fail) {
    TestNavigationURLLoaderDelegate delegate;
    auto loader = CreateTestLoader(
        url,
        base::StringPrintf("%s: %s", net::HttpRequestHeaders::kOrigin,
                           url.DeprecatedGetOriginAsURL().spec().c_str()),
        "GET", &delegate, blink::NavigationDownloadPolicy(),
        true /*is_main_frame*/, upgrade_if_insecure);
    loader->Start();
    delegate.WaitForRequestRedirected();
    loader->FollowRedirect({});

    if (expect_request_fail) {
      delegate.WaitForRequestFailed();
    } else {
      delegate.WaitForResponseStarted();
    }
    return delegate.redirect_info();
  }

 protected:
  // A started loader whose only interceptor is a
  // `TestAcceptCHFrameInterceptor`.
  struct AcceptCHFrameTestLoader {
    std::unique_ptr<NavigationURLLoaderImpl> loader;
    // Owned by `loader`.
    raw_ptr<TestAcceptCHFrameInterceptor> interceptor;
  };

  // Creates and starts a loader for `url` with a `TestAcceptCHFrameInterceptor`
  // and waits until the interceptor has received the first request.
  AcceptCHFrameTestLoader StartAcceptCHFrameTestLoaderAndWaitForRequest(
      const GURL& url,
      TestNavigationURLLoaderDelegate* delegate);

  void SetupClientHintsControllerDelegate(
      const std::vector<network::mojom::WebClientHintsType>& client_hints) {
    blink::UserAgentMetadata ua_metadata;
    client_hints_controller_delegate_ =
        std::make_unique<MockClientHintsControllerDelegate>(ua_metadata);
    client_hints_controller_delegate_->SetAdditionalClientHints(client_hints);
    browser_context_->SetClientHintsControllerDelegate(
        client_hints_controller_delegate_.get());
  }

  std::unique_ptr<BrowserTaskEnvironment> task_environment_;
  std::unique_ptr<net::test::MockNetworkChangeNotifier>
      network_change_notifier_;
  std::unique_ptr<MockClientHintsControllerDelegate>
      client_hints_controller_delegate_;
  std::unique_ptr<TestBrowserContext> browser_context_;
  net::EmbeddedTestServer http_test_server_;
  net::EmbeddedTestServer dummy_navigation_server_;
  std::unique_ptr<RenderViewHostTestEnabler> rvh_test_enabler_;
  std::unique_ptr<TestWebContents> web_contents_;
  // NavigationURLLoaderImpl relies on the existence of the
  // |frame_tree_node->navigation_request()|.
  std::unique_ptr<NavigationSimulator> pending_navigation_;
};

// 304 responses should abort the navigation, rather than display the page.
TEST_F(NavigationURLLoaderImplTest, Response304) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL url = http_test_server_.GetURL("/page304.html");
  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(url, std::string(), "GET", &delegate);
  loader->Start();
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_ABORTED, delegate.net_error());
}

TEST_F(NavigationURLLoaderImplTest, IsolationInfoOfMainFrameNavigation) {
  ASSERT_TRUE(http_test_server_.Start());

  const GURL url = http_test_server_.GetURL("/foo");
  const url::Origin origin = url::Origin::Create(url);

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(
      url,
      base::StringPrintf("%s: %s", net::HttpRequestHeaders::kOrigin,
                         url.DeprecatedGetOriginAsURL().spec().c_str()),
      "GET", &delegate, blink::NavigationDownloadPolicy(),
      true /*is_main_frame*/, false /*upgrade_if_insecure*/);
  loader->Start();
  delegate.WaitForResponseStarted();

  ASSERT_TRUE(loader->GetResourceRequestForTesting().trusted_params);
  EXPECT_TRUE(net::IsolationInfo::Create(
                  net::IsolationInfo::RequestType::kMainFrame, origin, origin,
                  net::SiteForCookies::FromOrigin(origin))
                  .IsEqualForTesting(loader->GetResourceRequestForTesting()
                                         .trusted_params->isolation_info));
}

TEST_F(NavigationURLLoaderImplTest,
       IsolationInfoOfRedirectedMainFrameNavigation) {
  ASSERT_TRUE(http_test_server_.Start());

  const GURL url = http_test_server_.GetURL("/redirect301-to-echo");
  const GURL final_url = http_test_server_.GetURL("/echo");
  const url::Origin origin = url::Origin::Create(url);

  network::ResourceRequest resource_request = HTTPRedirectOriginHeaderTest(
      url, "GET", "GET", url.DeprecatedGetOriginAsURL().spec());

  ASSERT_TRUE(resource_request.trusted_params);
  EXPECT_TRUE(
      net::IsolationInfo::Create(net::IsolationInfo::RequestType::kMainFrame,
                                 origin, origin,
                                 net::SiteForCookies::FromOrigin(origin))
          .IsEqualForTesting(resource_request.trusted_params->isolation_info));
}

TEST_F(NavigationURLLoaderImplTest, EnsureEnabledClientHints) {
  base::test::ScopedFeatureList feature_list{
      network::features::kOffloadAcceptCHFrameCheck};
  ASSERT_TRUE(http_test_server_.Start());

  const GURL url = http_test_server_.GetURL("/foo");
  const url::Origin origin = url::Origin::Create(url);

  std::vector<network::mojom::WebClientHintsType> expected_client_hints = {
      network::mojom::WebClientHintsType::kUAArch,
      network::mojom::WebClientHintsType::kUAWoW64,
  };
  SetupClientHintsControllerDelegate(expected_client_hints);
  TestNavigationURLLoaderDelegate delegate;
  auto loader =
      CreateTestLoader(url, /*headers=*/"", /*method=*/"GET", &delegate);
  loader->Start();
  delegate.WaitForResponseStarted();

  ASSERT_TRUE(loader->GetResourceRequestForTesting().trusted_params);
  EXPECT_TRUE(loader->GetResourceRequestForTesting()
                  .trusted_params->enabled_client_hints.has_value());
  // The default types are added in addition, and that is why `IsSupersetOf()`
  // is used.
  EXPECT_THAT(loader->GetResourceRequestForTesting()
                  .trusted_params->enabled_client_hints->hints,
              testing::IsSupersetOf(expected_client_hints));
  EXPECT_EQ(origin, loader->GetResourceRequestForTesting()
                        .trusted_params->enabled_client_hints->origin);
}

TEST_F(NavigationURLLoaderImplTest, EnsureEnabledClientHintsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {network::features::kOffloadAcceptCHFrameCheck});
  ASSERT_TRUE(http_test_server_.Start());

  const GURL url = http_test_server_.GetURL("/foo");
  const url::Origin origin = url::Origin::Create(url);

  std::vector<network::mojom::WebClientHintsType> client_hints = {
      network::mojom::WebClientHintsType::kUAArch,
      network::mojom::WebClientHintsType::kUAWoW64,
  };
  SetupClientHintsControllerDelegate(client_hints);
  blink::UserAgentMetadata ua_metadata;
  TestNavigationURLLoaderDelegate delegate;
  auto loader =
      CreateTestLoader(url, /*headers=*/"", /*method=*/"GET", &delegate);
  loader->Start();
  delegate.WaitForResponseStarted();

  ASSERT_TRUE(loader->GetResourceRequestForTesting().trusted_params);
  EXPECT_FALSE(loader->GetResourceRequestForTesting()
                   .trusted_params->enabled_client_hints.has_value());
}

TEST_F(NavigationURLLoaderImplTest, EnsureEnabledClientHintsOnRedirect) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      network::features::kOffloadAcceptCHFrameCheck,
      {{"AcceptCHOffloadWithRedirect", "true"}});
  ASSERT_TRUE(http_test_server_.Start());

  const GURL url = http_test_server_.GetURL("/redirect301-to-echo");
  const GURL final_url = http_test_server_.GetURL("/echo");
  const url::Origin final_origin = url::Origin::Create(final_url);

  std::vector<network::mojom::WebClientHintsType> expected_client_hints = {
      network::mojom::WebClientHintsType::kUAArch,
      network::mojom::WebClientHintsType::kUAWoW64,
  };
  SetupClientHintsControllerDelegate(expected_client_hints);
  TestNavigationURLLoaderDelegate delegate;
  auto loader =
      CreateTestLoader(url, /*headers=*/"", /*method=*/"GET", &delegate);
  loader->Start();
  delegate.WaitForRequestRedirected();
  loader->FollowRedirect({});
  delegate.WaitForResponseStarted();

  const auto& resource_request = loader->GetResourceRequestForTesting();
  ASSERT_TRUE(resource_request.trusted_params);
  EXPECT_TRUE(
      resource_request.trusted_params->enabled_client_hints.has_value());
  // The default types are added in addition, and that is why `IsSupersetOf()`
  // is used.
  EXPECT_THAT(resource_request.trusted_params->enabled_client_hints->hints,
              testing::IsSupersetOf(expected_client_hints));
  EXPECT_EQ(final_origin,
            resource_request.trusted_params->enabled_client_hints->origin);
}

TEST_F(NavigationURLLoaderImplTest,
       EnsureEnabledClientHintsOnCrossOriginRedirect) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      network::features::kOffloadAcceptCHFrameCheck,
      {{"AcceptCHOffloadWithRedirect", "true"}});
  ASSERT_TRUE(http_test_server_.Start());
  net::EmbeddedTestServer http_test_server2;
  http_test_server2.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("content/test/data")));
  ASSERT_TRUE(http_test_server2.Start());

  const GURL final_url = http_test_server2.GetURL("/echo");
  const GURL url =
      http_test_server_.GetURL("/server-redirect?" + final_url.spec());
  const url::Origin final_origin = url::Origin::Create(final_url);

  std::vector<network::mojom::WebClientHintsType> expected_client_hints = {
      network::mojom::WebClientHintsType::kUAArch,
      network::mojom::WebClientHintsType::kUAWoW64,
  };
  SetupClientHintsControllerDelegate(expected_client_hints);
  TestNavigationURLLoaderDelegate delegate;
  auto loader =
      CreateTestLoader(url, /*headers=*/"", /*method=*/"GET", &delegate);
  loader->Start();
  delegate.WaitForRequestRedirected();
  loader->FollowRedirect({});
  delegate.WaitForResponseStarted();

  const auto& resource_request_after_redirect =
      loader->GetResourceRequestForTesting();
  ASSERT_TRUE(resource_request_after_redirect.trusted_params);
  EXPECT_TRUE(resource_request_after_redirect.trusted_params
                  ->enabled_client_hints.has_value());
  // The default types are added in addition, and that is why `IsSupersetOf()`
  // is used.
  EXPECT_THAT(resource_request_after_redirect.trusted_params
                  ->enabled_client_hints->hints,
              testing::IsSupersetOf(expected_client_hints));
  EXPECT_EQ(final_origin, resource_request_after_redirect.trusted_params
                              ->enabled_client_hints->origin);
}

// TODO(crbug.com/539424101): Flaky / timing out on macOS.
#if !BUILDFLAG(IS_MAC)
TEST_F(NavigationURLLoaderImplTest, Redirect301Tests) {
  ASSERT_TRUE(http_test_server_.Start());

  const GURL url = http_test_server_.GetURL("/redirect301-to-echo");
  const GURL https_redirect_url =
      http_test_server_.GetURL("/redirect301-to-https");

  HTTPRedirectOriginHeaderTest(url, "GET", "GET",
                               url.DeprecatedGetOriginAsURL().spec());
  HTTPRedirectOriginHeaderTest(https_redirect_url, "GET", "GET", "null", true);
  HTTPRedirectOriginHeaderTest(url, "POST", "GET", std::string());
  HTTPRedirectOriginHeaderTest(https_redirect_url, "POST", "GET", std::string(),
                               true);
}

TEST_F(NavigationURLLoaderImplTest, Redirect302Tests) {
  ASSERT_TRUE(http_test_server_.Start());

  const GURL url = http_test_server_.GetURL("/redirect302-to-echo");
  const GURL https_redirect_url =
      http_test_server_.GetURL("/redirect302-to-https");

  HTTPRedirectOriginHeaderTest(url, "GET", "GET",
                               url.DeprecatedGetOriginAsURL().spec());
  HTTPRedirectOriginHeaderTest(https_redirect_url, "GET", "GET", "null", true);
  HTTPRedirectOriginHeaderTest(url, "POST", "GET", std::string());
  HTTPRedirectOriginHeaderTest(https_redirect_url, "POST", "GET", std::string(),
                               true);
}

TEST_F(NavigationURLLoaderImplTest, Redirect303Tests) {
  ASSERT_TRUE(http_test_server_.Start());

  const GURL url = http_test_server_.GetURL("/redirect303-to-echo");
  const GURL https_redirect_url =
      http_test_server_.GetURL("/redirect303-to-https");

  HTTPRedirectOriginHeaderTest(url, "GET", "GET",
                               url.DeprecatedGetOriginAsURL().spec());
  HTTPRedirectOriginHeaderTest(https_redirect_url, "GET", "GET", "null", true);
  HTTPRedirectOriginHeaderTest(url, "POST", "GET", std::string());
  HTTPRedirectOriginHeaderTest(https_redirect_url, "POST", "GET", std::string(),
                               true);
}

TEST_F(NavigationURLLoaderImplTest, Redirect307Tests) {
  ASSERT_TRUE(http_test_server_.Start());

  const GURL url = http_test_server_.GetURL("/redirect307-to-echo");
  const GURL https_redirect_url =
      http_test_server_.GetURL("/redirect307-to-https");

  HTTPRedirectOriginHeaderTest(url, "GET", "GET",
                               url.DeprecatedGetOriginAsURL().spec());
  HTTPRedirectOriginHeaderTest(https_redirect_url, "GET", "GET", "null", true);
  HTTPRedirectOriginHeaderTest(url, "POST", "POST",
                               url.DeprecatedGetOriginAsURL().spec());
  HTTPRedirectOriginHeaderTest(https_redirect_url, "POST", "POST", "null",
                               true);
}

TEST_F(NavigationURLLoaderImplTest, Redirect308Tests) {
  ASSERT_TRUE(http_test_server_.Start());

  const GURL url = http_test_server_.GetURL("/redirect308-to-echo");
  const GURL https_redirect_url =
      http_test_server_.GetURL("/redirect308-to-https");

  HTTPRedirectOriginHeaderTest(url, "GET", "GET",
                               url.DeprecatedGetOriginAsURL().spec());
  HTTPRedirectOriginHeaderTest(https_redirect_url, "GET", "GET", "null", true);
  HTTPRedirectOriginHeaderTest(url, "POST", "POST",
                               url.DeprecatedGetOriginAsURL().spec());
  HTTPRedirectOriginHeaderTest(https_redirect_url, "POST", "POST", "null",
                               true);
}
#endif  // !BUILDFLAG(IS_MAC)

namespace {

// A `NavigationLoaderInterceptor` to test operations during an interceptor is
// running (between `MaybeCreateLoader()` call and its callback invocation, i.e.
// between `WaitUntilMaybeCreateLoader()` and `Unblock()`).
class TestAsyncInterceptor final : public NavigationLoaderInterceptor {
 public:
  TestAsyncInterceptor() { ResetRunLoop(); }
  ~TestAsyncInterceptor() override = default;

  // Waits until the start of `MaybeCreateLoader()`.
  void WaitUntilMaybeCreateLoader() { run_loop_->Run(); }

  // Finishes `MaybeCreateLoader()` without intercepting the request.
  void Unblock() {
    // Allow `WaitUntilMaybeCreateLoader()` for the next redirect request.
    ResetRunLoop();
    std::move(loader_callback_).Run(std::nullopt);
  }

 private:
  void MaybeCreateLoader(
      const network::ResourceRequest& tentative_resource_request,
      BrowserContext* browser_context,
      LoaderCallback loader_callback,
      FallbackCallback fallback_callback) override {
    run_loop_->Quit();
    loader_callback_ = std::move(loader_callback);
  }

  bool MaybeCreateLoaderForResponse(
      const network::URLLoaderCompletionStatus& status,
      const network::ResourceRequest& request,
      network::mojom::URLResponseHeadPtr* response_head,
      mojo::ScopedDataPipeConsumerHandle* response_body,
      mojo::PendingReceiver<network::mojom::URLLoaderClient>* client_receiver,
      blink::ThrottlingURLLoader* url_loader,
      bool* skip_other_interceptors) override {
    return false;
  }

  void ResetRunLoop() { run_loop_ = std::make_unique<base::RunLoop>(); }

  std::unique_ptr<base::RunLoop> run_loop_;
  LoaderCallback loader_callback_;
};

// A `NavigationLoaderInterceptor` to test `MaybeCreateLoaderForResponse()`
// triggering redirects.
class TestResponseInterceptor final : public NavigationLoaderInterceptor {
 public:
  explicit TestResponseInterceptor(
      const GURL& redirect_url,
      base::OnceClosure on_response_intercepted = base::NullCallback())
      : redirect_url_(redirect_url),
        on_response_intercepted_(std::move(on_response_intercepted)) {}
  ~TestResponseInterceptor() override = default;

  int response_count() const { return response_count_; }
  void set_should_redirect(bool should_redirect) {
    should_redirect_ = should_redirect;
  }

 private:
  void MaybeCreateLoader(
      const network::ResourceRequest& tentative_resource_request,
      BrowserContext* browser_context,
      LoaderCallback callback,
      FallbackCallback fallback_callback) override {
    std::move(callback).Run(std::nullopt);
  }

  bool MaybeCreateLoaderForResponse(
      const network::URLLoaderCompletionStatus& status,
      const network::ResourceRequest& request,
      network::mojom::URLResponseHeadPtr* response_head,
      mojo::ScopedDataPipeConsumerHandle* response_body,
      mojo::PendingReceiver<network::mojom::URLLoaderClient>* client_receiver,
      blink::ThrottlingURLLoader* url_loader,
      bool* skip_other_interceptors) override {
    if (!should_redirect_) {
      return false;
    }

    ++response_count_;
    if (on_response_intercepted_) {
      std::move(on_response_intercepted_).Run();
    }

    mojo::Remote<network::mojom::URLLoaderClient> client;
    *client_receiver = client.BindNewPipeAndPassReceiver();

    // Create an artificial redirect back to the fallback URL.
    auto new_response_head = network::mojom::URLResponseHead::New();
    net::RedirectInfo redirect_info = net::RedirectInfo::ComputeRedirectInfo(
        request.method, request.url, request.site_for_cookies,
        request.update_first_party_url_on_redirect
            ? net::RedirectInfo::FirstPartyURLPolicy::UPDATE_URL_ON_REDIRECT
            : net::RedirectInfo::FirstPartyURLPolicy::NEVER_CHANGE_URL,
        request.referrer_policy, request.referrer.spec(),
        request.request_initiator, net::HTTP_TEMPORARY_REDIRECT, redirect_url_,
        /*referrer_policy_header=*/std::nullopt,
        /*insecure_scheme_was_upgraded=*/false);
    client->OnReceiveRedirect(redirect_info, std::move(new_response_head));
    return true;
  }

  const GURL redirect_url_;
  base::OnceClosure on_response_intercepted_;
  int response_count_ = 0;
  bool should_redirect_ = true;
};

// A `NavigationLoaderInterceptor` that intercepts only the first request via
// `MaybeCreateLoader()` and immediately issues a redirect to `redirect_url`,
// optionally authorizing redirect-check bypass for
// `(authorized_from_url, authorized_redirect_url)` (defaulting to
// `(request.url, redirect_info.new_url)`).
// Subsequent requests, including the redirected one, are not intercepted.
class TestRedirectInterceptor final : public NavigationLoaderInterceptor {
 public:
  TestRedirectInterceptor(
      const GURL& redirect_url,
      bool bypass_redirect_checks,
      int64_t* navigation_id_ptr = nullptr,
      FrameTreeNodeId* frame_tree_node_id = nullptr,
      std::optional<GURL> authorized_redirect_url = std::nullopt,
      std::optional<GURL> authorized_from_url = std::nullopt)
      : redirect_url_(redirect_url),
        bypass_redirect_checks_(bypass_redirect_checks),
        navigation_id_ptr_(navigation_id_ptr),
        frame_tree_node_id_ptr_(frame_tree_node_id),
        authorized_redirect_url_(std::move(authorized_redirect_url)),
        authorized_from_url_(std::move(authorized_from_url)) {}
  ~TestRedirectInterceptor() override = default;

 private:
  void MaybeCreateLoader(
      const network::ResourceRequest& tentative_resource_request,
      BrowserContext* browser_context,
      LoaderCallback callback,
      FallbackCallback fallback_callback) override {
    if (intercepted_) {
      std::move(callback).Run(std::nullopt);
      return;
    }
    intercepted_ = true;
    auto factory = base::MakeRefCounted<network::SingleRequestURLLoaderFactory>(
        base::BindOnce(&TestRedirectInterceptor::HandleRequest,
                       base::Unretained(this)));
    std::move(callback).Run(NavigationLoaderInterceptor::Result(
        std::move(factory), SubresourceLoaderParams()));
  }

  bool MaybeCreateLoaderForResponse(
      const network::URLLoaderCompletionStatus& status,
      const network::ResourceRequest& request,
      network::mojom::URLResponseHeadPtr* response_head,
      mojo::ScopedDataPipeConsumerHandle* response_body,
      mojo::PendingReceiver<network::mojom::URLLoaderClient>* client_receiver,
      blink::ThrottlingURLLoader* url_loader,
      bool* skip_other_interceptors) override {
    return false;
  }

  void HandleRequest(
      const network::ResourceRequest& request,
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client) {
    loader_receiver_ = std::move(loader);
    client_.Bind(std::move(client));

    auto head = network::mojom::URLResponseHead::New();
    net::RedirectInfo redirect_info = net::RedirectInfo::ComputeRedirectInfo(
        request.method, request.url, request.site_for_cookies,
        request.update_first_party_url_on_redirect
            ? net::RedirectInfo::FirstPartyURLPolicy::UPDATE_URL_ON_REDIRECT
            : net::RedirectInfo::FirstPartyURLPolicy::NEVER_CHANGE_URL,
        request.referrer_policy, request.referrer.spec(),
        request.request_initiator, net::HTTP_TEMPORARY_REDIRECT, redirect_url_,
        /*referrer_policy_header=*/std::nullopt,
        /*insecure_scheme_was_upgraded=*/false);
    if (bypass_redirect_checks_ && navigation_id_ptr_ &&
        *navigation_id_ptr_ != 0 && frame_tree_node_id_ptr_) {
      NavigationHandle::SetBypassRedirectChecksForNextRedirect(
          *frame_tree_node_id_ptr_, *navigation_id_ptr_,
          authorized_from_url_.value_or(request.url),
          authorized_redirect_url_.value_or(redirect_info.new_url));
    }
    client_->OnReceiveRedirect(redirect_info, std::move(head));
  }

  const GURL redirect_url_;
  const bool bypass_redirect_checks_;
  bool intercepted_ = false;
  const raw_ptr<int64_t> navigation_id_ptr_;
  const raw_ptr<FrameTreeNodeId> frame_tree_node_id_ptr_;
  const std::optional<GURL> authorized_redirect_url_;
  const std::optional<GURL> authorized_from_url_;
  mojo::PendingReceiver<network::mojom::URLLoader> loader_receiver_;
  mojo::Remote<network::mojom::URLLoaderClient> client_;
};

std::pair<net::RedirectInfo, network::mojom::URLResponseHeadPtr>
Create302Redirect(const GURL& from_url,
                  const GURL& to_url,
                  const std::string& method = "GET") {
  auto head = network::mojom::URLResponseHead::New();
  head->headers = net::HttpResponseHeaders::TryToCreate(base::StringPrintf(
      "HTTP/1.1 302 Found\r\nLocation: %s\r\n\r\n", to_url.spec().c_str()));
  net::RedirectInfo redirect_info = net::RedirectInfo::ComputeRedirectInfo(
      method, from_url, net::SiteForCookies(),
      net::RedirectInfo::FirstPartyURLPolicy::NEVER_CHANGE_URL,
      net::ReferrerPolicy::CLEAR_ON_TRANSITION_FROM_SECURE_TO_INSECURE,
      std::string(), /*original_initiator=*/std::nullopt, net::HTTP_FOUND,
      to_url,
      /*referrer_policy_header=*/std::nullopt,
      /*insecure_scheme_was_upgraded=*/false);
  return {redirect_info, std::move(head)};
}

class TestDoubleRedirectInterceptor final : public NavigationLoaderInterceptor {
 public:
  TestDoubleRedirectInterceptor(const GURL& r1_url, const GURL& r2_url)
      : r1_url_(r1_url), r2_url_(r2_url) {}
  ~TestDoubleRedirectInterceptor() override = default;

  int request_count() const { return request_count_; }
  const std::vector<GURL>& requested_urls() const { return requested_urls_; }

  void SendSecondRedirect() {
    auto [redirect_info, head] = Create302Redirect(r1_url_, r2_url_);
    client_->OnReceiveRedirect(redirect_info, std::move(head));
  }

  void SendResponse() {
    auto head = network::mojom::URLResponseHead::New();
    mojo::ScopedDataPipeConsumerHandle consumer_handle;
    mojo::ScopedDataPipeProducerHandle producer_handle;
    CHECK_EQ(MOJO_RESULT_OK,
             mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle));
    client_->OnReceiveResponse(std::move(head), std::move(consumer_handle),
                               /*cached_metadata=*/std::nullopt);
  }

 private:
  void MaybeCreateLoader(
      const network::ResourceRequest& tentative_resource_request,
      BrowserContext* browser_context,
      LoaderCallback callback,
      FallbackCallback fallback_callback) override {
    ++request_count_;
    requested_urls_.push_back(tentative_resource_request.url);
    auto factory = base::MakeRefCounted<network::SingleRequestURLLoaderFactory>(
        base::BindOnce(&TestDoubleRedirectInterceptor::HandleRequest,
                       base::Unretained(this)));
    std::move(callback).Run(NavigationLoaderInterceptor::Result(
        std::move(factory), SubresourceLoaderParams()));
  }

  void HandleRequest(
      const network::ResourceRequest& request,
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client) {
    loader_receiver_ = std::move(loader);
    client_.reset();
    client_.Bind(std::move(client));

    if (request_count_ == 1) {
      auto [redirect_info, head] =
          Create302Redirect(request.url, r1_url_, request.method);
      client_->OnReceiveRedirect(redirect_info, std::move(head));
    }
  }

  const GURL r1_url_;
  const GURL r2_url_;
  int request_count_ = 0;
  std::vector<GURL> requested_urls_;
  mojo::PendingReceiver<network::mojom::URLLoader> loader_receiver_;
  mojo::Remote<network::mojom::URLLoaderClient> client_;
};

// Intercepts navigation requests, clones `accept_ch_frame_observer` on each
// request copy (matching `ResourceRequest` copies such as Service Worker
// navigation preload), and allows tests to drive redirects and responses.
class TestAcceptCHFrameInterceptor final : public NavigationLoaderInterceptor {
 public:
  TestAcceptCHFrameInterceptor() = default;
  TestAcceptCHFrameInterceptor(const TestAcceptCHFrameInterceptor&) = delete;
  TestAcceptCHFrameInterceptor& operator=(const TestAcceptCHFrameInterceptor&) =
      delete;
  ~TestAcceptCHFrameInterceptor() override = default;

  int request_count() const { return static_cast<int>(requests_.size()); }
  const std::vector<network::ResourceRequest>& requests() const {
    return requests_;
  }
  mojo::Remote<network::mojom::AcceptCHFrameObserver>& observer_at(
      size_t index) {
    return cloned_observers_.at(index);
  }

  void WaitForRequestCount(int expected_count) {
    if (request_count() >= expected_count) {
      return;
    }
    expected_request_count_ = expected_count;
    request_wait_loop_ = std::make_unique<base::RunLoop>();
    request_wait_loop_->Run();
    request_wait_loop_.reset();
  }

  void SendRedirect(const GURL& to_url) {
    ASSERT_THAT(requests_, testing::Not(testing::IsEmpty()));
    auto [redirect_info, head] = Create302Redirect(requests_.back().url, to_url,
                                                   requests_.back().method);
    client_->OnReceiveRedirect(redirect_info, std::move(head));
  }

  void SendResponse() {
    auto head = network::mojom::URLResponseHead::New();
    head->mime_type = "text/html";
    head->headers = net::HttpResponseHeaders::TryToCreate(
        "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n");
    mojo::ScopedDataPipeConsumerHandle consumer_handle;
    mojo::ScopedDataPipeProducerHandle producer_handle;
    ASSERT_EQ(MOJO_RESULT_OK,
              mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle));
    producer_handle.reset();
    client_->OnReceiveResponse(std::move(head), std::move(consumer_handle),
                               /*cached_metadata=*/std::nullopt);
  }

 private:
  void MaybeCreateLoader(
      const network::ResourceRequest& tentative_resource_request,
      BrowserContext* browser_context,
      LoaderCallback callback,
      FallbackCallback fallback_callback) override {
    auto factory = base::MakeRefCounted<network::SingleRequestURLLoaderFactory>(
        base::BindOnce(&TestAcceptCHFrameInterceptor::HandleRequest,
                       base::Unretained(this)));
    std::move(callback).Run(NavigationLoaderInterceptor::Result(
        std::move(factory), SubresourceLoaderParams()));
  }

  void HandleRequest(
      const network::ResourceRequest& request,
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client) {
    // Copying `request` clones `trusted_params->accept_ch_frame_observer` via
    // `AcceptCHFrameObserver::Clone()`, mirroring navigation preload copies.
    requests_.push_back(request);
    mojo::Remote<network::mojom::AcceptCHFrameObserver> observer_remote;
    if (requests_.back().trusted_params &&
        requests_.back().trusted_params->accept_ch_frame_observer) {
      observer_remote.Bind(
          std::move(requests_.back().trusted_params->accept_ch_frame_observer));
    }
    cloned_observers_.push_back(std::move(observer_remote));

    loader_receiver_ = std::move(loader);
    client_.reset();
    client_.Bind(std::move(client));

    if (request_wait_loop_ && request_count() >= expected_request_count_) {
      request_wait_loop_->Quit();
    }
  }

  std::vector<network::ResourceRequest> requests_;
  std::vector<mojo::Remote<network::mojom::AcceptCHFrameObserver>>
      cloned_observers_;
  int expected_request_count_ = 0;
  std::unique_ptr<base::RunLoop> request_wait_loop_;
  mojo::PendingReceiver<network::mojom::URLLoader> loader_receiver_;
  mojo::Remote<network::mojom::URLLoaderClient> client_;
};

// Intercepts response handling via `MaybeCreateLoaderForResponse()` and holds
// `client_receiver` open without sending redirects or responses, keeping
// `LoaderHolder` in `State::kLoadingViaReceiver`.
class TestHoldingResponseInterceptor final
    : public NavigationLoaderInterceptor {
 public:
  TestHoldingResponseInterceptor() = default;
  TestHoldingResponseInterceptor(const TestHoldingResponseInterceptor&) =
      delete;
  TestHoldingResponseInterceptor& operator=(
      const TestHoldingResponseInterceptor&) = delete;
  ~TestHoldingResponseInterceptor() override = default;

  int response_count() const { return response_count_; }

 private:
  void MaybeCreateLoader(
      const network::ResourceRequest& tentative_resource_request,
      BrowserContext* browser_context,
      LoaderCallback callback,
      FallbackCallback fallback_callback) override {
    std::move(callback).Run(std::nullopt);
  }

  bool MaybeCreateLoaderForResponse(
      const network::URLLoaderCompletionStatus& status,
      const network::ResourceRequest& request,
      network::mojom::URLResponseHeadPtr* response_head,
      mojo::ScopedDataPipeConsumerHandle* response_body,
      mojo::PendingReceiver<network::mojom::URLLoaderClient>* client_receiver,
      blink::ThrottlingURLLoader* url_loader,
      bool* skip_other_interceptors) override {
    ++response_count_;
    *client_receiver = client_.BindNewPipeAndPassReceiver();
    return true;
  }

  int response_count_ = 0;
  mojo::Remote<network::mojom::URLLoaderClient> client_;
};

// This sets the timeout timer but doesn't expect the timer is fired
// automatically. If needed, the timer should be fired explicitly e.g. via
// `TriggerTimeoutForTesting()`.
void SetLargeNavigationTimeout(NavigationURLLoaderImpl& loader) {
  loader.SetNavigationTimeout(base::Seconds(1000));
}

constexpr char kTestHeader[] = "X-Test-Header";

// A `blink::URLLoaderThrottle` that adds `kTestHeader` to the request in
// `WillStartRequest()` when the request URL is `header_url`, and removes the
// header on the first redirect it observes. This mimics throttles that add a
// header for some URLs and remove it only once, when redirected away from such
// a URL.
class TestHeaderThrottle final : public blink::URLLoaderThrottle {
 public:
  explicit TestHeaderThrottle(const GURL& header_url)
      : header_url_(header_url) {}
  TestHeaderThrottle(const TestHeaderThrottle&) = delete;
  TestHeaderThrottle& operator=(const TestHeaderThrottle&) = delete;
  ~TestHeaderThrottle() override = default;

  // blink::URLLoaderThrottle:
  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    if (request->url == header_url_) {
      request->headers.SetHeader(kTestHeader, "1");
      header_added_ = true;
    }
  }

  void WillRedirectRequest(
      net::RedirectInfo* redirect_info,
      const network::mojom::URLResponseHead& response_head,
      bool* defer,
      network::HttpRequestHeadersUpdateParams* headers_update_params) override {
    if (header_added_ && !header_removed_) {
      headers_update_params->removed_headers.push_back(kTestHeader);
      header_removed_ = true;
    }
  }

 private:
  const GURL header_url_;
  bool header_added_ = false;
  bool header_removed_ = false;
};

// A `blink::URLLoaderThrottle` that adds `kTestHeader` to the request in
// `WillStartRequest()` when the request URL is `header_url`, removes the
// header on every redirect to another URL, and restarts the request from the
// original URL via `RestartWithURLReset` on the first response. This mimics
// throttles that rely on the restarted request having the headers added in
// `WillStartRequest()`, which isn't called again on the restart.
class TestRestartWithURLResetHeaderThrottle final
    : public blink::URLLoaderThrottle {
 public:
  explicit TestRestartWithURLResetHeaderThrottle(const GURL& header_url)
      : header_url_(header_url) {}
  TestRestartWithURLResetHeaderThrottle(
      const TestRestartWithURLResetHeaderThrottle&) = delete;
  TestRestartWithURLResetHeaderThrottle& operator=(
      const TestRestartWithURLResetHeaderThrottle&) = delete;
  ~TestRestartWithURLResetHeaderThrottle() override = default;

  // blink::URLLoaderThrottle:
  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    if (request->url == header_url_) {
      request->headers.SetHeader(kTestHeader, "1");
    }
  }

  void WillRedirectRequest(
      net::RedirectInfo* redirect_info,
      const network::mojom::URLResponseHead& response_head,
      bool* defer,
      network::HttpRequestHeadersUpdateParams* headers_update_params) override {
    if (redirect_info->new_url != header_url_) {
      headers_update_params->removed_headers.push_back(kTestHeader);
    }
  }

  void BeforeWillProcessResponse(
      const GURL& response_url,
      const network::mojom::URLResponseHead& response_head,
      RestartWithURLReset* restart_with_url_reset) override {
    if (!restarted_) {
      restarted_ = true;
      *restart_with_url_reset = RestartWithURLReset(true);
    }
  }

 private:
  const GURL header_url_;
  bool restarted_ = false;
};

// A `ContentBrowserClient` that creates a `ThrottleType` throttle, constructed
// with `header_url`, for each `CreateURLLoaderThrottles()` call.
template <typename ThrottleType>
class TestThrottleContentBrowserClient : public ContentBrowserClient {
 public:
  explicit TestThrottleContentBrowserClient(const GURL& header_url)
      : header_url_(header_url) {}
  TestThrottleContentBrowserClient(const TestThrottleContentBrowserClient&) =
      delete;
  TestThrottleContentBrowserClient& operator=(
      const TestThrottleContentBrowserClient&) = delete;
  ~TestThrottleContentBrowserClient() override = default;

  // ContentBrowserClient:
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      BrowserContext* browser_context,
      const base::RepeatingCallback<WebContents*()>& wc_getter,
      NavigationUIData* navigation_ui_data,
      FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles;
    throttles.push_back(std::make_unique<ThrottleType>(header_url_));
    return throttles;
  }

 private:
  const GURL header_url_;
};

// A `NavigationLoaderInterceptor` that records the tentative requests passed
// to `MaybeCreateLoader()`, and intercepts (and records) only the requests to
// `intercept_url`. Other requests fall back to the default loader.
class TestRecordingInterceptor final : public NavigationLoaderInterceptor {
 public:
  explicit TestRecordingInterceptor(const GURL& intercept_url)
      : intercept_url_(intercept_url) {}
  TestRecordingInterceptor(const TestRecordingInterceptor&) = delete;
  TestRecordingInterceptor& operator=(const TestRecordingInterceptor&) = delete;
  ~TestRecordingInterceptor() override = default;

  const std::vector<network::ResourceRequest>& tentative_requests() const {
    return tentative_requests_;
  }
  const std::vector<network::ResourceRequest>& intercepted_requests() const {
    return intercepted_requests_;
  }

  void WaitForInterceptedRequest() {
    if (!intercepted_requests_.empty()) {
      return;
    }
    base::RunLoop run_loop;
    on_intercepted_request_ = run_loop.QuitClosure();
    run_loop.Run();
  }

 private:
  // NavigationLoaderInterceptor:
  void MaybeCreateLoader(
      const network::ResourceRequest& tentative_resource_request,
      BrowserContext* browser_context,
      LoaderCallback callback,
      FallbackCallback fallback_callback) override {
    tentative_requests_.push_back(tentative_resource_request);
    if (tentative_resource_request.url != intercept_url_) {
      std::move(callback).Run(std::nullopt);
      return;
    }
    auto factory = base::MakeRefCounted<network::SingleRequestURLLoaderFactory>(
        base::BindOnce(&TestRecordingInterceptor::HandleRequest,
                       base::Unretained(this)));
    std::move(callback).Run(NavigationLoaderInterceptor::Result(
        std::move(factory), SubresourceLoaderParams()));
  }

  void HandleRequest(
      const network::ResourceRequest& request,
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client) {
    intercepted_requests_.push_back(request);
    loader_receiver_ = std::move(loader);
    client_.reset();
    client_.Bind(std::move(client));
    if (on_intercepted_request_) {
      std::move(on_intercepted_request_).Run();
    }
  }

  const GURL intercept_url_;
  std::vector<network::ResourceRequest> tentative_requests_;
  std::vector<network::ResourceRequest> intercepted_requests_;
  base::OnceClosure on_intercepted_request_;
  mojo::PendingReceiver<network::mojom::URLLoader> loader_receiver_;
  mojo::Remote<network::mojom::URLLoaderClient> client_;
};

#if BUILDFLAG(IS_ANDROID)
class TestContentUriContentBrowserClient : public ContentBrowserClient {
 public:
  explicit TestContentUriContentBrowserClient(bool is_allowed)
      : is_allowed_(is_allowed) {}

  bool IsContentSchemeURLNavigationAllowed(const GURL& url) override {
    call_count_++;
    last_url_ = url;
    return is_allowed_;
  }

  int call_count() const { return call_count_; }
  const GURL& last_url() const { return last_url_; }

 private:
  const bool is_allowed_;
  int call_count_ = 0;
  GURL last_url_;
};
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace

NavigationURLLoaderImplTest::AcceptCHFrameTestLoader
NavigationURLLoaderImplTest::StartAcceptCHFrameTestLoaderAndWaitForRequest(
    const GURL& url,
    TestNavigationURLLoaderDelegate* delegate) {
  auto interceptor = std::make_unique<TestAcceptCHFrameInterceptor>();
  auto* interceptor_ptr = interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(interceptor));
  auto loader = CreateTestLoader(
      url, std::string(), "GET", delegate, blink::NavigationDownloadPolicy(),
      /*is_main_frame=*/true, /*upgrade_if_insecure=*/false,
      /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();
  interceptor_ptr->WaitForRequestCount(1);
  return {std::move(loader), interceptor_ptr};
}

// Timeout case (failure) while waiting for the response from URLLoader.
TEST_F(NavigationURLLoaderImplTest, TimeoutDuringURLLoader) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL final_url = http_test_server_.GetURL("/echo");
  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(final_url, std::string(), "GET", &delegate);
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Simulate timeout during the async operation.
  // `delegate` shouldn't be notified synchronously.
  static_cast<NavigationURLLoaderImpl*>(loader.get())
      ->TriggerTimeoutForTesting();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Wait for the failure due to the timeout is notified.
  //
  // Note [*1]:
  // In the expected non-test scenario, the operations below should occur
  // between `TriggerTimeoutForTesting()` and `WaitForRequestFailed()` (which
  // should be quite rare though), because `NavigationRequest` destroys
  // `NavigationURLLoaderImpl` upon `OnRequestFailed()`.
  // In tests, `WaitForRequestFailed()` is called before the operations below to
  // avoid race conditions, but we can consider as if the `OnRequestFailed()`
  // waited here is received after the operations below, because
  // `OnRequestFailed()` can delay as a pending posted task without interfering
  // with other parts of `NavigationURLLoaderImpl`.
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_TIMED_OUT, delegate.net_error());
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Check that no further loading should occur.
  task_environment_->RunUntilIdle();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Timeout + MaybeCreateLoaderForResponse() + redirect case (failure) while
// waiting for the response from URLLoader.
TEST_F(NavigationURLLoaderImplTest, RedirectDuringURLLoader) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL final_url = http_test_server_.GetURL("/echo");
  const GURL interceptor_url = http_test_server_.GetURL("/foo");
  TestNavigationURLLoaderDelegate delegate;
  auto response_interceptor =
      std::make_unique<TestResponseInterceptor>(interceptor_url);
  auto* response_interceptor_ptr = response_interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(response_interceptor));
  auto loader =
      CreateTestLoader(final_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Simulate timeout during the async operation.
  // `delegate` shouldn't be notified synchronously.
  static_cast<NavigationURLLoaderImpl*>(loader.get())
      ->TriggerTimeoutForTesting();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Interceptor's MaybeCreateLoaderForResponse() is processed synchronously,
  // which triggers `OnReceiveRedirect()` asynchronously.
  ASSERT_EQ(response_interceptor_ptr->response_count(), 1);

  // Note [*2]:
  // Avoid `MaybeCreateLoaderForResponse()` intercepting the response below, to
  // simplify the expectation a bit. The main thing to test is possibly
  // triggering `MaybeCreateLoaderForResponse()` from `OnComplete()` (i.e. from
  // `TriggerTimeoutForTesting()` above), not the response possibly received
  // (unexpectedly) below after the timeout.
  response_interceptor_ptr->set_should_redirect(false);

  // Wait for the redirect due to the timeout + interceptor is notified.
  delegate.WaitForRequestRedirected();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Check that no further loading should occur.
  task_environment_->RunUntilIdle();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);
}

// Timeout case (failure) with async `OnRequestRedirected()` ->
// `FollowRedirect()`.
TEST_F(NavigationURLLoaderImplTest, TimeoutDuringFollowRedirect) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL redirect_url = http_test_server_.GetURL("/redirect301-to-echo");
  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(redirect_url, std::string(), "GET", &delegate);
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Wait for the async operation starts.
  delegate.WaitForRequestRedirected();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Simulate timeout during the async operation.
  // `delegate` shouldn't be notified synchronously.
  static_cast<NavigationURLLoaderImpl*>(loader.get())
      ->TriggerTimeoutForTesting();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Wait for the failure due to the timeout is notified (See Note [*1] above).
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_TIMED_OUT, delegate.net_error());
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Finish the async operation.
  loader->FollowRedirect({});

  // Check that no further loading should occur.
  task_environment_->RunUntilIdle();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Timeout + MaybeCreateLoaderForResponse() + redirect case (failure) with async
// `OnRequestRedirected()` -> `FollowRedirect()`.
TEST_F(NavigationURLLoaderImplTest, RedirectDuringFollowRedirect) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL redirect_url = http_test_server_.GetURL("/redirect301-to-echo");
  const GURL interceptor_url = http_test_server_.GetURL("/foo");
  TestNavigationURLLoaderDelegate delegate;
  auto response_interceptor =
      std::make_unique<TestResponseInterceptor>(interceptor_url);
  auto* response_interceptor_ptr = response_interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(response_interceptor));
  auto loader =
      CreateTestLoader(redirect_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Wait for the async operation starts.
  delegate.WaitForRequestRedirected();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Simulate timeout during the async operation.
  // `delegate` shouldn't be notified synchronously.
  static_cast<NavigationURLLoaderImpl*>(loader.get())
      ->TriggerTimeoutForTesting();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // `MaybeCreateLoaderForResponse()` shouldn't be called during an exclusive
  // task.
  ASSERT_EQ(response_interceptor_ptr->response_count(), 0);

  // See Note [*2] above.
  response_interceptor_ptr->set_should_redirect(false);

  // Wait for the failure due to the timeout is notified (See Note [*1] above).
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_TIMED_OUT, delegate.net_error());
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Finish the async operation.
  loader->FollowRedirect({});

  // Check that no further loading should occur.
  task_environment_->RunUntilIdle();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Successful case with async `ParseHeaders()`.
TEST_F(NavigationURLLoaderImplTest, ForceAsyncParseHeaders) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL redirect_url = http_test_server_.GetURL("/redirect301-to-echo");
  const GURL final_url = http_test_server_.GetURL("/echo");
  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(redirect_url, std::string(), "GET", &delegate);
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Force the async ParseHeaders() path for redirects.
  delegate.set_clear_parsed_headers_on_redirect(true);

  // Wait for the async operation starts.
  delegate.WaitForOnReceiveRedirect();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Finish the async operation (`ParseHeaders()` automatically completes while
  // running the task queue) and wait for redirect/response received after the
  // async `ParseHeaders()`.
  delegate.WaitForRequestRedirected();
  EXPECT_EQ(delegate.redirect_info().new_url, final_url);
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  loader->FollowRedirect({});
  delegate.WaitForResponseStarted();
  EXPECT_EQ(net::OK, delegate.net_error());
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Timouet case (failure) with async `ParseHeaders()`.
TEST_F(NavigationURLLoaderImplTest, TimeoutDuringParseHeaders) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL redirect_url = http_test_server_.GetURL("/redirect301-to-echo");
  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(redirect_url, std::string(), "GET", &delegate);
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Force the async ParseHeaders() path for redirects.
  delegate.set_clear_parsed_headers_on_redirect(true);

  // Wait for the async operation starts.
  delegate.WaitForOnReceiveRedirect();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Simulate timeout during the async operation.
  static_cast<NavigationURLLoaderImpl*>(loader.get())
      ->TriggerTimeoutForTesting();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Wait for the failure due to the timeout is notified (See Note [*1] above).
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_TIMED_OUT, delegate.net_error());
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Finish the async operation (`ParseHeaders()` automatically completes while
  // running the task queue). No further loading should occur.
  task_environment_->RunUntilIdle();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Timeout + MaybeCreateLoaderForResponse() + redirect case (failure) with async
// `ParseHeaders()`.
TEST_F(NavigationURLLoaderImplTest, RedirectDuringParseHeaders) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL redirect_url = http_test_server_.GetURL("/redirect301-to-echo");
  const GURL interceptor_url = http_test_server_.GetURL("/foo");
  TestNavigationURLLoaderDelegate delegate;
  auto response_interceptor =
      std::make_unique<TestResponseInterceptor>(interceptor_url);
  auto* response_interceptor_ptr = response_interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(response_interceptor));
  auto loader =
      CreateTestLoader(redirect_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Force the async ParseHeaders() path for redirects.
  delegate.set_clear_parsed_headers_on_redirect(true);

  // Wait for the async operation starts.
  delegate.WaitForOnReceiveRedirect();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);
  EXPECT_EQ(response_interceptor_ptr->response_count(), 0);

  // Simulate timeout during the async operation.
  // `delegate` shouldn't be notified synchronously.
  static_cast<NavigationURLLoaderImpl*>(loader.get())
      ->TriggerTimeoutForTesting();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // `MaybeCreateLoaderForResponse()` shouldn't be called during an exclusive
  // task.
  ASSERT_EQ(response_interceptor_ptr->response_count(), 0);

  // Wait for the failure due to the timeout is notified (See Note [*1] above).
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_TIMED_OUT, delegate.net_error());
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Finish the async operation (`ParseHeaders()` automatically completes while
  // running the task queue). No further loading should occur.
  task_environment_->RunUntilIdle();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Successful case with an async interceptor (initial request).
TEST_F(NavigationURLLoaderImplTest, ForceAsyncInterceptor) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL final_url = http_test_server_.GetURL("/echo");
  TestNavigationURLLoaderDelegate delegate;
  auto async_interceptor = std::make_unique<TestAsyncInterceptor>();
  auto* async_interceptor_ptr = async_interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(async_interceptor));
  auto loader =
      CreateTestLoader(final_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Wait for the async operation starts.
  async_interceptor_ptr->WaitUntilMaybeCreateLoader();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Finish the async operation.
  async_interceptor_ptr->Unblock();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Wait for response received after the interceptor.
  delegate.WaitForResponseStarted();
  EXPECT_EQ(net::OK, delegate.net_error());
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Timeout case (failure) with an async interceptor (initial request).
TEST_F(NavigationURLLoaderImplTest, TimeoutDuringAsyncInterceptor) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL final_url = http_test_server_.GetURL("/echo");
  TestNavigationURLLoaderDelegate delegate;
  auto async_interceptor = std::make_unique<TestAsyncInterceptor>();
  auto* async_interceptor_ptr = async_interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(async_interceptor));
  auto loader =
      CreateTestLoader(final_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Wait for the async operation starts.
  async_interceptor_ptr->WaitUntilMaybeCreateLoader();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Simulate timeout during the async operation.
  // `delegate` shouldn't be notified synchronously.
  static_cast<NavigationURLLoaderImpl*>(loader.get())
      ->TriggerTimeoutForTesting();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Wait for the failure due to the timeout is notified (See Note [*1] above).
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_TIMED_OUT, delegate.net_error());
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Finish the async operation.
  async_interceptor_ptr->Unblock();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Check that no further loading should occur.
  task_environment_->RunUntilIdle();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Timeout + MaybeCreateLoaderForResponse() + redirect case (failure) with an
// async interceptor (initial request).
TEST_F(NavigationURLLoaderImplTest, RedirectDuringAsyncInterceptor) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL final_url = http_test_server_.GetURL("/echo");
  const GURL interceptor_url = http_test_server_.GetURL("/foo");
  TestNavigationURLLoaderDelegate delegate;
  auto response_interceptor =
      std::make_unique<TestResponseInterceptor>(interceptor_url);
  auto* response_interceptor_ptr = response_interceptor.get();
  auto async_interceptor = std::make_unique<TestAsyncInterceptor>();
  auto* async_interceptor_ptr = async_interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(response_interceptor));
  interceptors.push_back(std::move(async_interceptor));
  auto loader =
      CreateTestLoader(final_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Wait for the async operation starts.
  async_interceptor_ptr->WaitUntilMaybeCreateLoader();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Simulate timeout during the async operation.
  // `delegate` shouldn't be notified synchronously.
  static_cast<NavigationURLLoaderImpl*>(loader.get())
      ->TriggerTimeoutForTesting();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Interceptor's MaybeCreateLoaderForResponse() isn't processed here, because
  // `default_loader_used_` is false. Therefore falling back to the same
  // scenario as the `TimeoutDuringAsyncInterceptor` test above.
  // Anyway, `MaybeCreateLoaderForResponse()` shouldn't be called during an
  // exclusive task.
  ASSERT_EQ(response_interceptor_ptr->response_count(), 0);

  // See Note [*2] above.
  response_interceptor_ptr->set_should_redirect(false);

  // Wait for the failure due to the timeout is notified (See Note [*1] above).
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_TIMED_OUT, delegate.net_error());
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Finish the async operation.
  async_interceptor_ptr->Unblock();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Check that no further loading should occur.
  task_environment_->RunUntilIdle();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Successful case with an async interceptor (redirected request).
TEST_F(NavigationURLLoaderImplTest, ForceAsyncInterceptorForRedirect) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL redirect_url = http_test_server_.GetURL("/redirect301-to-echo");
  const GURL final_url = http_test_server_.GetURL("/echo");
  TestNavigationURLLoaderDelegate delegate;
  auto async_interceptor = std::make_unique<TestAsyncInterceptor>();
  auto* async_interceptor_ptr = async_interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(async_interceptor));
  auto loader =
      CreateTestLoader(redirect_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Process the initial request.
  async_interceptor_ptr->WaitUntilMaybeCreateLoader();
  async_interceptor_ptr->Unblock();
  delegate.WaitForRequestRedirected();
  loader->FollowRedirect({});
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Wait for the async operation starts.
  // This processes the redirected request until the async interceptor starts.
  async_interceptor_ptr->WaitUntilMaybeCreateLoader();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Finish the async operation.
  async_interceptor_ptr->Unblock();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Wait for response received after the interceptor.
  delegate.WaitForResponseStarted();
  EXPECT_EQ(net::OK, delegate.net_error());
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Timeout case (failure) with an async interceptor (redirect request).
TEST_F(NavigationURLLoaderImplTest, TimeoutDuringAsyncInterceptorForRedirect) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL redirect_url = http_test_server_.GetURL("/redirect301-to-echo");
  const GURL final_url = http_test_server_.GetURL("/echo");
  TestNavigationURLLoaderDelegate delegate;
  auto async_interceptor = std::make_unique<TestAsyncInterceptor>();
  auto* async_interceptor_ptr = async_interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(async_interceptor));
  auto loader =
      CreateTestLoader(redirect_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Process the initial request.
  async_interceptor_ptr->WaitUntilMaybeCreateLoader();
  async_interceptor_ptr->Unblock();
  delegate.WaitForRequestRedirected();
  loader->FollowRedirect({});
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Wait for the async operation starts.
  // This processes the redirected request until the async interceptor starts.
  async_interceptor_ptr->WaitUntilMaybeCreateLoader();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Simulate timeout during the async operation.
  // `delegate` shouldn't be notified synchronously.
  static_cast<NavigationURLLoaderImpl*>(loader.get())
      ->TriggerTimeoutForTesting();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Wait for the failure due to the timeout is notified (See Note [*1] above).
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_TIMED_OUT, delegate.net_error());
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Finish the async operation.
  async_interceptor_ptr->Unblock();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Check that no further loading should occur.
  task_environment_->RunUntilIdle();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Timeout + MaybeCreateLoaderForResponse() + redirect case (failure) with an
// async interceptor (redirect request).
TEST_F(NavigationURLLoaderImplTest, RedirectDuringAsyncInterceptorForRedirect) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL redirect_url = http_test_server_.GetURL("/redirect301-to-echo");
  const GURL final_url = http_test_server_.GetURL("/echo");
  const GURL interceptor_url = http_test_server_.GetURL("/foo");
  TestNavigationURLLoaderDelegate delegate;
  auto response_interceptor =
      std::make_unique<TestResponseInterceptor>(interceptor_url);
  auto* response_interceptor_ptr = response_interceptor.get();
  auto async_interceptor = std::make_unique<TestAsyncInterceptor>();
  auto* async_interceptor_ptr = async_interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(response_interceptor));
  interceptors.push_back(std::move(async_interceptor));
  auto loader =
      CreateTestLoader(redirect_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  // Process the initial request.
  async_interceptor_ptr->WaitUntilMaybeCreateLoader();
  async_interceptor_ptr->Unblock();
  delegate.WaitForRequestRedirected();
  loader->FollowRedirect({});
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Wait for the async operation starts.
  // This processes the redirected request until the async interceptor starts.
  async_interceptor_ptr->WaitUntilMaybeCreateLoader();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);
  EXPECT_EQ(response_interceptor_ptr->response_count(), 0);

  // Simulate timeout during the async operation.
  // `delegate` shouldn't be notified synchronously.
  static_cast<NavigationURLLoaderImpl*>(loader.get())
      ->TriggerTimeoutForTesting();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // `MaybeCreateLoaderForResponse()` shouldn't be called during an exclusive
  // task.
  ASSERT_EQ(response_interceptor_ptr->response_count(), 0);

  // See Note [*2] above.
  response_interceptor_ptr->set_should_redirect(false);

  // Wait for the failure due to the timeout is notified (See Note [*1] above).
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_TIMED_OUT, delegate.net_error());
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Finish the async operation.
  async_interceptor_ptr->Unblock();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);

  // Check that no further loading should occur.
  task_environment_->RunUntilIdle();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

TEST_F(NavigationURLLoaderImplTest, RedirectModifiedHeaders) {
  ASSERT_TRUE(http_test_server_.Start());

  const GURL redirect_url = http_test_server_.GetURL("/redirect301-to-echo");

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(
      redirect_url, "Header1: Value1\r\nHeader2: Value2", "GET", &delegate);
  loader->Start();
  delegate.WaitForRequestRedirected();

  // Initial request should only have initial headers.
  EXPECT_THAT(
      loader->GetResourceRequestForTesting().headers.GetHeader("Header1"),
      Optional(std::string("Value1")));
  EXPECT_THAT(
      loader->GetResourceRequestForTesting().headers.GetHeader("Header2"),
      Optional(std::string("Value2")));
  EXPECT_FALSE(
      loader->GetResourceRequestForTesting().headers.HasHeader("Header3"));

  // Overwrite Header2 and add Header3.
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.modified_headers.SetHeader("Header2", "");
  headers_update_params.modified_headers.SetHeader("Header3", "Value3");
  loader->FollowRedirect(std::move(headers_update_params));
  delegate.WaitForResponseStarted();

  // Redirected request should also have modified headers.
  EXPECT_THAT(
      loader->GetResourceRequestForTesting().headers.GetHeader("Header1"),
      Optional(std::string("Value1")));
  EXPECT_THAT(
      loader->GetResourceRequestForTesting().headers.GetHeader("Header2"),
      Optional(std::string("")));
  EXPECT_THAT(
      loader->GetResourceRequestForTesting().headers.GetHeader("Header3"),
      Optional(std::string("Value3")));
}

// `URLResponseHead::bypass_redirect_checks` is delivered over the
// `URLLoaderClient` pipe and must not by itself allow a redirect to a target
// that fails `IsSafeRedirectTarget()`. The per-request bit is only honored when
// the loader factory in use was created with `bypass_redirect_checks` set
// (i.e., a browser-process proxy is responsible for the redirect).
TEST_F(NavigationURLLoaderImplTest,
       PerRequestBypassRedirectChecksRequiresFactoryFlag) {
  base::test::ScopedFeatureList feature_list{
      features::kBypassRedirectChecksPerRequest};
  ASSERT_TRUE(http_test_server_.Start());

  for (bool bypass : {true, false}) {
    SCOPED_TRACE(testing::Message() << "bypass_redirect_checks=" << bypass);
    TestNavigationURLLoaderDelegate delegate;
    std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
    interceptors.push_back(std::make_unique<TestRedirectInterceptor>(
        GURL("file:///"), /*bypass_redirect_checks=*/bypass));
    auto loader =
        CreateTestLoader(http_test_server_.GetURL("/echo"), std::string(),
                         "GET", &delegate, blink::NavigationDownloadPolicy(),
                         /*is_main_frame=*/true,
                         /*upgrade_if_insecure=*/false,
                         /*is_ad_tagged=*/false, std::move(interceptors));
    loader->Start();
    delegate.WaitForRequestFailed();
    EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
    EXPECT_EQ(delegate.on_request_handled_counter(), 1);
    EXPECT_EQ(net::ERR_UNSAFE_REDIRECT, delegate.net_error());
  }
}

// When a browser-process proxy authorizes bypassing redirect checks via
// authorizes bypassing redirect checks via
// `NavigationHandle::SetBypassRedirectChecksForNextRedirect()`, the redirect is
// allowed even if `IsSafeRedirectTarget()` would normally fail.
TEST_F(NavigationURLLoaderImplTest,
       PerRequestBypassRedirectChecksSucceedsWhenAuthorizedByProxy) {
  base::test::ScopedFeatureList feature_list{
      features::kBypassRedirectChecksPerRequest};
  ASSERT_TRUE(http_test_server_.Start());

  int64_t navigation_id = 0;
  FrameTreeNodeId frame_tree_node_id;
  TestNavigationURLLoaderDelegate delegate;
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::make_unique<TestRedirectInterceptor>(
      GURL("file:///"), /*bypass_redirect_checks=*/true, &navigation_id,
      &frame_tree_node_id));
  auto loader =
      CreateTestLoader(http_test_server_.GetURL("/echo"), std::string(), "GET",
                       &delegate, blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  navigation_id = pending_navigation_->GetNavigationHandle()->GetNavigationId();
  frame_tree_node_id =
      pending_navigation_->GetNavigationHandle()->GetFrameTreeNodeId();
  loader->Start();
  delegate.WaitForRequestRedirected();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
}

// Redirect-check bypass authorization must match the authorized source and
// target URLs (allowing only `from_url`'s carried-over non-empty fragment onto
// a fragment-less authorized target, or a same-origin/path/fragment query-only
// rewrite from a URLLoaderThrottle).
TEST_F(NavigationURLLoaderImplTest,
       PerRequestBypassRedirectChecksTargetUrlMatching) {
  base::test::ScopedFeatureList feature_list{
      features::kBypassRedirectChecksPerRequest};
  ASSERT_TRUE(http_test_server_.Start());

  struct TestCase {
    const char* name;
    const char* start_path;
    GURL authorized_url;
    GURL actual_redirect_url;
    bool expect_allowed;
    const char* expected_redirect_url = nullptr;
    std::optional<GURL> authorized_from_url = std::nullopt;
  };
  const TestCase kCases[] = {
      {"SafeAuthorizedUnsafeActual", "/echo",
       http_test_server_.GetURL("/echo?clean=1"), GURL("file:///"), false},
      {"DifferentUnsafeUrls", "/echo", GURL("file:///authorized"),
       GURL("file:///other"), false},
      {"DifferentBaseWithPreservedFragmentRejected", "/echo#section",
       GURL("file:///authorized"), GURL("file:///other"), false},
      {"PreservedFragmentFromSourceUrl", "/echo#section",
       GURL("file:///index.html"), GURL("file:///index.html"), true,
       "file:///index.html#section"},
      {"EmptyFragmentOnSourceUrlMatchesFragmentlessTarget", "/echo#",
       GURL("file:///index.html"), GURL("file:///index.html"), true,
       "file:///index.html"},
      {"EmptyFragmentOnSourceUrlRejectsAddedHash", "/echo#",
       GURL("file:///index.html"), GURL("file:///index.html#"), false},
      {"DifferentFragmentRejected", "/echo#section", GURL("file:///index.html"),
       GURL("file:///index.html#other"), false},
      {"AddedFragmentWhenSourceHasNoneRejected", "/echo",
       GURL("file:///index.html"), GURL("file:///index.html#other"), false},
      {"AuthorizedUrlFragmentCannotBeOverridden", "/echo#section",
       GURL("file:///index.html#expected"), GURL("file:///index.html#section"),
       false},
      {"MismatchedFromUrlPathRejected", "/echo", GURL("file:///index.html"),
       GURL("file:///index.html"), false, nullptr,
       http_test_server_.GetURL("/other")},
      {"MismatchedFromUrlFragmentGraftRejected", "/echo#section",
       GURL("file:///index.html"), GURL("file:///index.html"), false, nullptr,
       http_test_server_.GetURL("/echo")},
      {"SameOriginPathRefQueryRewriteAllowed", "/echo?q=1",
       GURL("file:///index.html"), GURL("file:///index.html"), true,
       "file:///index.html", http_test_server_.GetURL("/echo?q=1&safe=active")},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    int64_t navigation_id = 0;
    FrameTreeNodeId frame_tree_node_id;
    TestNavigationURLLoaderDelegate delegate;
    std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
    interceptors.push_back(std::make_unique<TestRedirectInterceptor>(
        test_case.actual_redirect_url, /*bypass_redirect_checks=*/true,
        &navigation_id, &frame_tree_node_id, test_case.authorized_url,
        test_case.authorized_from_url));
    auto loader = CreateTestLoaderWithInterceptors(
        http_test_server_.GetURL(test_case.start_path), &delegate,
        std::move(interceptors));
    navigation_id =
        pending_navigation_->GetNavigationHandle()->GetNavigationId();
    frame_tree_node_id =
        pending_navigation_->GetNavigationHandle()->GetFrameTreeNodeId();
    loader->Start();
    if (test_case.expect_allowed) {
      delegate.WaitForRequestRedirected();
      EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
      EXPECT_EQ(GURL(test_case.expected_redirect_url),
                delegate.redirect_info().new_url);
    } else {
      delegate.WaitForRequestFailed();
      EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
      EXPECT_EQ(delegate.on_request_handled_counter(), 1);
      EXPECT_EQ(net::ERR_UNSAFE_REDIRECT, delegate.net_error());
    }
  }
}

// Pending bypass authorizations are cleared across redirect hops, loader
// restarts (`FollowRedirect()`), response interception
// (`MaybeCreateLoaderForResponse()`), and non-intercepted fallback
// (`FallbackToNonInterceptedRequest()`), while calls with invalid URLs or for
// already-safe redirects are ignored.
TEST_F(NavigationURLLoaderImplTest,
       PerRequestBypassRedirectChecksClearedAcrossTransitions) {
  base::test::ScopedFeatureList feature_list{
      features::kBypassRedirectChecksPerRequest};
  ASSERT_TRUE(http_test_server_.Start());

  const GURL safe_hop_url = http_test_server_.GetURL("/echo");
  const GURL unsafe_url("file:///");

  // Case 1: Mismatched safe hop clears the unused authorization.
  {
    const GURL start_url = http_test_server_.GetURL("/title1.html");
    int64_t navigation_id = 0;
    FrameTreeNodeId frame_tree_node_id;
    TestNavigationURLLoaderDelegate delegate;
    std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
    interceptors.push_back(std::make_unique<TestRedirectInterceptor>(
        safe_hop_url, /*bypass_redirect_checks=*/true, &navigation_id,
        &frame_tree_node_id, unsafe_url));
    auto loader = CreateTestLoaderWithInterceptors(start_url, &delegate,
                                                   std::move(interceptors));
    navigation_id =
        pending_navigation_->GetNavigationHandle()->GetNavigationId();
    frame_tree_node_id =
        pending_navigation_->GetNavigationHandle()->GetFrameTreeNodeId();
    loader->Start();
    delegate.WaitForRequestRedirected();
    EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
    EXPECT_FALSE(
        NavigationRequest::From(pending_navigation_->GetNavigationHandle())
            ->ConsumeBypassRedirectChecksForNextRedirect(start_url,
                                                         unsafe_url));
  }

  // Case 2: Stale authorization armed before `FollowRedirect()` is cleared by
  // `Restart()` before Hop 2.
  {
    TestNavigationURLLoaderDelegate delegate;
    std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
    interceptors.push_back(std::make_unique<TestRedirectInterceptor>(
        safe_hop_url, /*bypass_redirect_checks=*/false));
    interceptors.push_back(std::make_unique<TestRedirectInterceptor>(
        unsafe_url, /*bypass_redirect_checks=*/false));
    auto loader = CreateTestLoaderWithInterceptors(safe_hop_url, &delegate,
                                                   std::move(interceptors));
    loader->Start();
    delegate.WaitForRequestRedirected();
    EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);

    AuthorizeBypassForPendingNavigation(safe_hop_url, unsafe_url);
    loader->FollowRedirect({});
    delegate.WaitForRequestFailed();
    EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
    EXPECT_EQ(net::ERR_UNSAFE_REDIRECT, delegate.net_error());
  }

  // Case 3: Stale authorization is cleared when an interceptor claims the
  // response via `MaybeCreateLoaderForResponse()`.
  {
    TestNavigationURLLoaderDelegate delegate;
    std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
    interceptors.push_back(std::make_unique<TestResponseInterceptor>(
        unsafe_url, base::BindLambdaForTesting([&] {
          AuthorizeBypassForPendingNavigation(safe_hop_url, unsafe_url);
        })));
    auto loader = CreateTestLoaderWithInterceptors(safe_hop_url, &delegate,
                                                   std::move(interceptors));
    loader->Start();
    delegate.WaitForRequestFailed();
    EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
    EXPECT_EQ(net::ERR_UNSAFE_REDIRECT, delegate.net_error());
  }

  // Case 4: Stale authorization armed before an interceptor falls back is
  // cleared by `FallbackToNonInterceptedRequest()`.
  {
    class TestFallbackInterceptor final : public NavigationLoaderInterceptor {
     public:
      TestFallbackInterceptor(base::OnceClosure on_before_fallback,
                              bool* fallback_ran)
          : on_before_fallback_(std::move(on_before_fallback)),
            fallback_ran_(fallback_ran) {}
      ~TestFallbackInterceptor() override = default;

     private:
      void MaybeCreateLoader(
          const network::ResourceRequest& tentative_resource_request,
          BrowserContext* browser_context,
          LoaderCallback callback,
          FallbackCallback fallback_callback) override {
        fallback_callback_ = std::move(fallback_callback);
        auto factory =
            base::MakeRefCounted<network::SingleRequestURLLoaderFactory>(
                base::BindOnce(&TestFallbackInterceptor::HandleRequest,
                               base::Unretained(this)));
        std::move(callback).Run(NavigationLoaderInterceptor::Result(
            std::move(factory), SubresourceLoaderParams()));
      }

      void HandleRequest(
          const network::ResourceRequest& request,
          mojo::PendingReceiver<network::mojom::URLLoader> loader,
          mojo::PendingRemote<network::mojom::URLLoaderClient> client) {
        std::move(on_before_fallback_).Run();
        network::mojom::URLLoaderFactory* factory =
            std::move(fallback_callback_).Run(ResponseHeadUpdateParams());
        ASSERT_TRUE(factory);
        *fallback_ran_ = true;
        factory->CreateLoaderAndStart(std::move(loader), /*request_id=*/0,
                                      /*options=*/0, request, std::move(client),
                                      net::MutableNetworkTrafficAnnotationTag(
                                          TRAFFIC_ANNOTATION_FOR_TESTS));
      }

      base::OnceClosure on_before_fallback_;
      const raw_ptr<bool> fallback_ran_;
      FallbackCallback fallback_callback_;
    };

    const GURL fallback_redirect_url =
        http_test_server_.GetURL("/server-redirect?file:///");
    TestNavigationURLLoaderDelegate delegate;
    bool fallback_ran = false;
    std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
    interceptors.push_back(std::make_unique<TestFallbackInterceptor>(
        base::BindLambdaForTesting([&] {
          AuthorizeBypassForPendingNavigation(fallback_redirect_url,
                                              unsafe_url);
        }),
        &fallback_ran));
    auto loader = CreateTestLoaderWithInterceptors(
        fallback_redirect_url, &delegate, std::move(interceptors));
    loader->Start();
    delegate.WaitForRequestFailed();
    EXPECT_TRUE(fallback_ran);
    EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
    EXPECT_EQ(net::ERR_UNSAFE_REDIRECT, delegate.net_error());
  }

  // Case 5: Invalid URLs and already-safe redirects are ignored and do not
  // clobber a pending unsafe authorization.
  {
    AuthorizeBypassForPendingNavigation(safe_hop_url, unsafe_url);
    AuthorizeBypassForPendingNavigation(safe_hop_url, GURL());
    AuthorizeBypassForPendingNavigation(GURL(), unsafe_url);
    AuthorizeBypassForPendingNavigation(
        safe_hop_url, http_test_server_.GetURL("/echo?clean=1"));
    EXPECT_TRUE(
        NavigationRequest::From(pending_navigation_->GetNavigationHandle())
            ->ConsumeBypassRedirectChecksForNextRedirect(safe_hop_url,
                                                         unsafe_url));
  }
}

// Tests that the Upgrade If Insecure flag is obeyed.
TEST_F(NavigationURLLoaderImplTest, UpgradeIfInsecureTest) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL url = http_test_server_.GetURL("/redirect301-to-http");
  GURL expected_url = GURL("http://test.test/test");
  // We expect the request to fail since there is no server listening at
  // test.test, but for the purpose of this test we only need to validate the
  // redirect URL was not changed.
  net::RedirectInfo redirect_info = NavigateAndReturnRedirectInfo(
      url, false /* upgrade_if_insecure */, true /* expect_request_fail */);
  EXPECT_FALSE(redirect_info.insecure_scheme_was_upgraded);
  EXPECT_EQ(expected_url, redirect_info.new_url);
  GURL::Replacements replacements;
  replacements.SetSchemeStr("https");
  expected_url = expected_url.ReplaceComponents(replacements);
  redirect_info = NavigateAndReturnRedirectInfo(
      url, true /* upgrade_if_insecure */, true /* expect_request_fail */);
  // Same as above, but validating the URL is upgraded to https.
  EXPECT_TRUE(redirect_info.insecure_scheme_was_upgraded);
  EXPECT_EQ(expected_url, redirect_info.new_url);
}

// Uses a simulated clock so timeout expiration can be verified without waiting
// in real time. Only safe for tests whose requests never expect a server
// response before the timeout fires; tests that wait on real background test
// server responses must use the real-time base fixture to avoid premature
// clock advancement.
class NavigationURLLoaderImplMockTimeTest : public NavigationURLLoaderImplTest {
 public:
  NavigationURLLoaderImplMockTimeTest()
      : NavigationURLLoaderImplTest(
            BrowserTaskEnvironment::TimeSource::MOCK_TIME) {}
};

// Tests that when a navigation timeout is set and the navigation takes longer
// than that timeout, then the navigation load fails with ERR_TIMED_OUT.
TEST_F(NavigationURLLoaderImplMockTimeTest, NavigationTimeoutTest) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL url = http_test_server_.GetURL("/hung");
  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(url, std::string(), "GET", &delegate);
  loader->Start();
  loader->SetNavigationTimeout(base::Seconds(3));
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_TIMED_OUT, delegate.net_error());
}

// Like NavigationTimeoutTest but the navigation initially results in a redirect
// before hanging, to test a slightly more complicated navigation.
TEST_F(NavigationURLLoaderImplTest, NavigationTimeoutRedirectTest) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL hang_url = http_test_server_.GetURL("/hung");
  const GURL redirect_url =
      http_test_server_.GetURL("/server-redirect?" + hang_url.spec());
  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(redirect_url, std::string(), "GET", &delegate);
  loader->Start();
  SetLargeNavigationTimeout(*loader);
  delegate.WaitForRequestRedirected();
  loader->FollowRedirect({});
  // Trigger the timeout explicitly after following the redirect so we verify
  // the timer stayed active across the redirect without waiting in real time.
  EXPECT_TRUE(loader->IsNavigationTimeoutRunningForTesting());
  loader->TriggerTimeoutForTesting();
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_TIMED_OUT, delegate.net_error());
}

TEST_F(NavigationURLLoaderImplTest, NavigationTimeoutAfterResponseStartedTest) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL url = http_test_server_.GetURL("/echo");
  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(url, std::string(), "GET", &delegate);
  loader->Start();
  SetLargeNavigationTimeout(*loader);
  EXPECT_TRUE(loader->IsNavigationTimeoutRunningForTesting());
  delegate.WaitForResponseStarted();

  // Once a response has started, the navigation timeout should be canceled so
  // it cannot later trigger a request failure.
  EXPECT_FALSE(loader->IsNavigationTimeoutRunningForTesting());
  EXPECT_EQ(net::OK, delegate.net_error());
}

// Verify that UKMs are recorded when OnAcceptCHFrameReceived is called.
TEST_F(NavigationURLLoaderImplTest, OnAcceptCHFrameReceivedUKM) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL url = http_test_server_.GetURL("/foo");
  const url::Origin origin = url::Origin::Create(url);
  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(
      url,
      base::StringPrintf("%s: %s", net::HttpRequestHeaders::kOrigin,
                         url.DeprecatedGetOriginAsURL().spec().c_str()),
      "GET", &delegate, blink::NavigationDownloadPolicy(),
      true /*is_main_frame*/, false /*upgrade_if_insecure*/);
  loader->Start();

  // Try recording no hints.
  {
    ukm::TestAutoSetUkmRecorder ukm_recorder;
    static_cast<NavigationURLLoaderImpl*>(loader.get())
        ->OnAcceptCHFrameReceived(origin, {},
                                  base::BindOnce([](int32_t) { return; }));
    auto ukm_entries = ukm_recorder.GetEntriesByName(
        ukm::builders::ClientHints_AcceptCHFrameUsage::kEntryName);
    ASSERT_EQ(ukm_entries.size(), 0u);
  }

  // Try recording one hint.
  {
    ukm::TestAutoSetUkmRecorder ukm_recorder;
    static_cast<NavigationURLLoaderImpl*>(loader.get())
        ->OnAcceptCHFrameReceived(origin,
                                  {network::mojom::WebClientHintsType::kDpr},
                                  base::BindOnce([](int32_t) { return; }));
    auto ukm_entries = ukm_recorder.GetEntriesByName(
        ukm::builders::ClientHints_AcceptCHFrameUsage::kEntryName);
    ASSERT_EQ(ukm_entries.size(), 1u);
    EXPECT_EQ(*ukm_recorder.GetEntryMetric(
                  ukm_entries[0],
                  ukm::builders::ClientHints_AcceptCHFrameUsage::kTypeName),
              static_cast<int64_t>(network::mojom::WebClientHintsType::kDpr));
  }

  // Try recording all hints.
  {
    ukm::TestAutoSetUkmRecorder ukm_recorder;
    std::vector<network::mojom::WebClientHintsType> accept_ch_frame;
    for (int64_t i = 0; i <= static_cast<int64_t>(
                                 network::mojom::WebClientHintsType::kMaxValue);
         ++i) {
      accept_ch_frame.push_back(
          static_cast<network::mojom::WebClientHintsType>(i));
    }
    static_cast<NavigationURLLoaderImpl*>(loader.get())
        ->OnAcceptCHFrameReceived(origin, accept_ch_frame,
                                  base::BindOnce([](int32_t) { return; }));
    auto ukm_entries = ukm_recorder.GetEntriesByName(
        ukm::builders::ClientHints_AcceptCHFrameUsage::kEntryName);
    // If you're here because the test is failing when you added a new client
    // hint be sure to increment the number below and add your new hint to the
    // enum WebClientHintsType in tools/metrics/histograms/enums.xml.
    ASSERT_EQ(ukm_entries.size(), 31u);
    for (int64_t i = 0; i <= static_cast<int64_t>(
                                 network::mojom::WebClientHintsType::kMaxValue);
         ++i) {
      EXPECT_EQ(*ukm_recorder.GetEntryMetric(
                    ukm_entries[i],
                    ukm::builders::ClientHints_AcceptCHFrameUsage::kTypeName),
                i);
    }
  }
}

TEST_F(NavigationURLLoaderImplTest, AdTaggedNavigation) {
  ASSERT_TRUE(http_test_server_.Start());

  const GURL redirect_url = http_test_server_.GetURL("/foo");

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(redirect_url, "", "GET", &delegate,
                                 blink::NavigationDownloadPolicy(),
                                 /*is_main_frame=*/true,
                                 /*upgrade_if_insecure=*/false,
                                 /*is_ad_tagged=*/true);
  loader->Start();
  delegate.WaitForResponseStarted();

  EXPECT_TRUE(loader->GetResourceRequestForTesting().is_ad_tagged);
}

TEST_F(NavigationURLLoaderImplTest, PopulatePermissionsPolicyOnRequest) {
  // TODO(crbug.com/382291442): Remove `scoped_feature_list` once launched.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      network::features::kPopulatePermissionsPolicyOnRequest);

  ASSERT_TRUE(http_test_server_.Start());

  const GURL url = http_test_server_.GetURL("/foo");
  const url::Origin origin = url::Origin::Create(url);

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(
      url,
      base::StringPrintf("%s: %s", net::HttpRequestHeaders::kOrigin,
                         url.DeprecatedGetOriginAsURL().spec().c_str()),
      "GET", &delegate, blink::NavigationDownloadPolicy(),
      /*is_main_frame=*/true, /*upgrade_if_insecure=*/false);
  loader->Start();
  delegate.WaitForResponseStarted();

  EXPECT_EQ(loader->GetResourceRequestForTesting().permissions_policy,
            std::make_optional(
                *web_contents_->GetPrimaryMainFrame()->GetPermissionsPolicy()));
}

// TODO(crbug.com/382291442): Remove test once feature is launched.
TEST_F(NavigationURLLoaderImplTest,
       PopulatePermissionsPolicyOnRequest_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      network::features::kPopulatePermissionsPolicyOnRequest);

  ASSERT_TRUE(http_test_server_.Start());

  const GURL url = http_test_server_.GetURL("/foo");
  const url::Origin origin = url::Origin::Create(url);

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(
      url,
      base::StringPrintf("%s: %s", net::HttpRequestHeaders::kOrigin,
                         url.DeprecatedGetOriginAsURL().spec().c_str()),
      "GET", &delegate, blink::NavigationDownloadPolicy(),
      /*is_main_frame=*/true, /*upgrade_if_insecure=*/false);
  loader->Start();
  delegate.WaitForResponseStarted();

  EXPECT_FALSE(loader->GetResourceRequestForTesting().permissions_policy);
}

TEST_F(NavigationURLLoaderImplTest, StorageAccessApiStatus_AccessViaAPI) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL url = http_test_server_.GetURL("/foo");

  TestRenderFrameHost* rfh =
      static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame());
  rfh->SetLastCommittedOriginForTesting(url::Origin::Create(url));
  rfh->document_associated_data().PutCookieSettingOverride(
      net::CookieSettingOverride::kStorageAccessGrantEligible);

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(
      url, "", "GET", &delegate, blink::NavigationDownloadPolicy(),
      /*is_main_frame=*/true,
      /*upgrade_if_insecure=*/false,
      /*is_ad_tagged=*/false, {}, rfh->GetFrameToken());
  loader->Start();
  delegate.WaitForResponseStarted();

  EXPECT_EQ(loader->GetResourceRequestForTesting().storage_access_api_status,
            net::StorageAccessApiStatus::kAccessViaAPI);
}

TEST_F(NavigationURLLoaderImplTest,
       StorageAccessApiStatus_None_MismatchedFrameToken) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL url = http_test_server_.GetURL("/foo");

  TestRenderFrameHost* rfh =
      static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame());
  rfh->SetLastCommittedOriginForTesting(url::Origin::Create(url));
  rfh->document_associated_data().PutCookieSettingOverride(
      net::CookieSettingOverride::kStorageAccessGrantEligible);

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(
      url, "", "GET", &delegate, blink::NavigationDownloadPolicy(),
      /*is_main_frame=*/true,
      /*upgrade_if_insecure=*/false,
      /*is_ad_tagged=*/false, {}, blink::LocalFrameToken());
  loader->Start();
  delegate.WaitForResponseStarted();

  EXPECT_EQ(loader->GetResourceRequestForTesting().storage_access_api_status,
            net::StorageAccessApiStatus::kNone);
}

TEST_F(NavigationURLLoaderImplTest, StorageAccessApiStatus_None_CrossOrigin) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL url = http_test_server_.GetURL("/foo");

  TestRenderFrameHost* rfh =
      static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame());
  rfh->SetLastCommittedOriginForTesting(
      url::Origin::Create(GURL("http://a.com")));
  rfh->document_associated_data().PutCookieSettingOverride(
      net::CookieSettingOverride::kStorageAccessGrantEligible);

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(
      url, "", "GET", &delegate, blink::NavigationDownloadPolicy(),
      /*is_main_frame=*/true,
      /*upgrade_if_insecure=*/false,
      /*is_ad_tagged=*/false, {}, rfh->GetFrameToken(),
      url::Origin::Create(GURL("http://a.com")));
  loader->Start();
  delegate.WaitForResponseStarted();

  EXPECT_EQ(loader->GetResourceRequestForTesting().storage_access_api_status,
            net::StorageAccessApiStatus::kNone);
}

TEST_F(NavigationURLLoaderImplTest, EarlyHintsIgnoredForNonHttpSchemes) {
  TestNavigationURLLoaderDelegate delegate;
  for (const char* url_str :
       {"blob:https://example.com/00000000-0000-0000-0000-000000000000",
        "filesystem:https://example.com/temporary/test",
        "data:text/html,sample_data", "file:///test/path", "about:blank"}) {
    auto loader =
        CreateTestLoader(GURL(url_str), std::string(), "GET", &delegate);

    auto link_header = network::mojom::LinkHeader::New(
        GURL("https://example.com/script.js"),
        network::mojom::LinkRelAttribute::kPreload,
        network::mojom::LinkAsAttribute::kScript,
        network::mojom::CrossOriginAttribute::kUnspecified,
        network::mojom::FetchPriorityAttribute::kAuto,
        /*mime_type=*/std::nullopt);
    auto hints = network::mojom::EarlyHints::New();
    hints->headers = network::mojom::ParsedHeaders::New();
    hints->headers->link_headers.push_back(std::move(link_header));
    hints->ip_address_space = network::mojom::IPAddressSpace::kLoopback;

    static_cast<network::mojom::URLLoaderClient*>(loader.get())
        ->OnReceiveEarlyHints(std::move(hints));
    EXPECT_FALSE(loader->HasEarlyHintsManagerForTesting());
  }
}

// Regression test for b/553115724: Receiving a second OnReceiveRedirect
// message from a compromised network service while ParseHeaders() for the first
// redirect is still in flight.
TEST_F(NavigationURLLoaderImplTest, DoubleRedirectWhileParseHeadersPending) {
  const GURL start_url("http://example.com/start");
  const GURL r1_url("http://example.com/r1");
  const GURL r2_url("chrome-extension://abcd/manifest.json");

  TestNavigationURLLoaderDelegate delegate;
  auto interceptor =
      std::make_unique<TestDoubleRedirectInterceptor>(r1_url, r2_url);
  auto* interceptor_ptr = interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(interceptor));

  auto loader =
      CreateTestLoader(start_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();

  // Force the async ParseHeaders() path for redirects.
  delegate.set_clear_parsed_headers_on_redirect(true);

  // Wait for the first redirect (R1) to be received by NavigationURLLoaderImpl.
  delegate.WaitForOnReceiveRedirect();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);

  // While ParseHeaders(R1) is still in flight, send a second redirect (R2).
  interceptor_ptr->SendSecondRedirect();

  // The second redirect arrives while the first redirect's ParseHeaders is
  // in flight. This must immediately fail with ERR_UNEXPECTED instead of
  // corrupting the loader's redirect state.
  delegate.WaitForRequestFailed();
  EXPECT_EQ(delegate.net_error(), net::ERR_UNEXPECTED);
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);

  // No further request (such as R2) should be issued.
  EXPECT_EQ(interceptor_ptr->request_count(), 1);
  EXPECT_EQ(interceptor_ptr->requested_urls().size(), 1u);
}

// Test receiving a second redirect after ParseHeaders() has completed and
// OnRequestRedirected() has been dispatched to the delegate, but before
// FollowRedirect() is invoked (e.g. while NavigationThrottles are executing).
TEST_F(NavigationURLLoaderImplTest, DoubleRedirectWhileThrottleChecksPending) {
  const GURL start_url("http://example.com/start");
  const GURL r1_url("http://example.com/r1");
  const GURL r2_url("chrome-extension://abcd/manifest.json");

  TestNavigationURLLoaderDelegate delegate;
  auto interceptor =
      std::make_unique<TestDoubleRedirectInterceptor>(r1_url, r2_url);
  auto* interceptor_ptr = interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(interceptor));

  auto loader =
      CreateTestLoader(start_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();

  // Wait for R1's ParseHeaders to finish and OnRequestRedirected to be called.
  delegate.WaitForRequestRedirected();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  EXPECT_EQ(delegate.redirect_info().new_url, r1_url);

  // Send R2 while waiting for FollowRedirect(). HasExclusiveTask() is still
  // true.
  interceptor_ptr->SendSecondRedirect();

  delegate.WaitForRequestFailed();
  EXPECT_EQ(delegate.net_error(), net::ERR_UNEXPECTED);

  // If a racing throttle callback invokes FollowRedirect() afterwards,
  // ShouldCancelExclusiveTask must cleanly drop the call without restarting.
  loader->FollowRedirect({});

  EXPECT_EQ(interceptor_ptr->request_count(), 1);
  EXPECT_EQ(interceptor_ptr->requested_urls().size(), 1u);
}

// Test receiving OnReceiveResponse while ParseHeaders() for a redirect is in
// flight.
TEST_F(NavigationURLLoaderImplTest, ResponseWhileRedirectParseHeadersPending) {
  const GURL start_url("http://example.com/start");
  const GURL r1_url("http://example.com/r1");

  TestNavigationURLLoaderDelegate delegate;
  auto interceptor =
      std::make_unique<TestDoubleRedirectInterceptor>(r1_url, r1_url);
  auto* interceptor_ptr = interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(interceptor));

  auto loader =
      CreateTestLoader(start_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();

  // Force the async ParseHeaders() path for redirects.
  delegate.set_clear_parsed_headers_on_redirect(true);

  // Wait for R1 to be received by NavigationURLLoaderImpl.
  delegate.WaitForOnReceiveRedirect();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);

  // While ParseHeaders(R1) is still in flight, send OnReceiveResponse.
  interceptor_ptr->SendResponse();

  delegate.WaitForRequestFailed();
  EXPECT_EQ(delegate.net_error(), net::ERR_UNEXPECTED);
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 0);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Verify that a cloned AcceptCHFrameObserver on an active intercepted loader
// (such as Service Worker navigation preload prior to response settlement)
// restarts the navigation, closes the superseded leg's observer pipe, and
// attaches the requested client hint header.
TEST_F(NavigationURLLoaderImplTest,
       ClonedAcceptCHFrameObserverRestartsActiveLoader) {
  SetupClientHintsControllerDelegate(/*client_hints=*/{});
  const GURL target_url("https://a.example/page");

  TestNavigationURLLoaderDelegate delegate;
  auto [loader, interceptor_ptr] =
      StartAcceptCHFrameTestLoaderAndWaitForRequest(target_url, &delegate);
  ASSERT_TRUE(interceptor_ptr->observer_at(0).is_bound());
  interceptor_ptr->observer_at(0).FlushForTesting();
  ASSERT_TRUE(interceptor_ptr->observer_at(0).is_connected());
  EXPECT_FALSE(
      interceptor_ptr->requests()[0].headers.HasHeader("sec-ch-ua-arch"));

  base::test::TestFuture<int32_t> status_future;
  interceptor_ptr->observer_at(0)->OnAcceptCHFrameReceived(
      url::Origin::Create(target_url),
      {network::mojom::WebClientHintsType::kUAArch},
      status_future.GetCallback());
  EXPECT_EQ(status_future.Get(), net::ERR_ABORTED);

  interceptor_ptr->WaitForRequestCount(2);
  interceptor_ptr->observer_at(0).FlushForTesting();
  EXPECT_FALSE(interceptor_ptr->observer_at(0).is_connected());
  EXPECT_TRUE(
      interceptor_ptr->requests()[1].headers.HasHeader("sec-ch-ua-arch"));

  ASSERT_NO_FATAL_FAILURE(interceptor_ptr->SendResponse());
  delegate.WaitForResponseStarted();
  EXPECT_EQ(delegate.net_error(), net::OK);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Verify that cloned AcceptCHFrameObserver pipes from an intercepted leg are
// closed immediately on redirect (even while redirect ParseHeaders() is
// pending), and that new Clone() requests while redirect ParseHeaders() is
// active are dropped.
TEST_F(NavigationURLLoaderImplTest,
       ClonedAcceptCHFrameObserverRevokedOnRedirectWhileParseHeadersPending) {
  SetupClientHintsControllerDelegate(/*client_hints=*/{});
  const GURL initial_url("https://a.example/start");
  const GURL redirected_url("https://b.example/target");

  TestNavigationURLLoaderDelegate delegate;
  auto [loader, interceptor_ptr] =
      StartAcceptCHFrameTestLoaderAndWaitForRequest(initial_url, &delegate);
  ASSERT_TRUE(interceptor_ptr->observer_at(0).is_bound());
  interceptor_ptr->observer_at(0).FlushForTesting();
  ASSERT_TRUE(interceptor_ptr->observer_at(0).is_connected());

  // Pause during redirect ParseHeaders() (ExclusiveTaskType::kRedirect).
  delegate.set_clear_parsed_headers_on_redirect(true);
  ASSERT_NO_FATAL_FAILURE(interceptor_ptr->SendRedirect(redirected_url));
  delegate.WaitForOnReceiveRedirect();

  // Cloning while an exclusive task (redirect ParseHeaders()) is in progress
  // must drop the new receiver even before received_response_ is set.
  mojo::Remote<network::mojom::AcceptCHFrameObserver> during_redirect_observer;
  static_cast<network::mojom::AcceptCHFrameObserver*>(loader.get())
      ->Clone(during_redirect_observer.BindNewPipeAndPassReceiver());

  // Sending OnAcceptCHFrameReceived on leg 1's observer pipe while redirect
  // ParseHeaders() is in flight must be ignored because the non-default
  // loader's observer pipe was already closed on redirect.
  bool leg1_callback_ran = false;
  interceptor_ptr->observer_at(0)->OnAcceptCHFrameReceived(
      url::Origin::Create(initial_url),
      {network::mojom::WebClientHintsType::kUAArch},
      base::BindOnce([](bool* ran, int32_t) { *ran = true; },
                     &leg1_callback_ran));

  delegate.WaitForRequestRedirected();
  EXPECT_EQ(delegate.on_redirect_handled_counter(), 1);
  interceptor_ptr->observer_at(0).FlushForTesting();
  EXPECT_FALSE(interceptor_ptr->observer_at(0).is_connected());
  EXPECT_FALSE(leg1_callback_ran);
  during_redirect_observer.FlushForTesting();
  EXPECT_FALSE(during_redirect_observer.is_connected());

  loader->FollowRedirect({});
  interceptor_ptr->WaitForRequestCount(2);
  ASSERT_TRUE(interceptor_ptr->observer_at(1).is_bound());
  interceptor_ptr->observer_at(1).FlushForTesting();
  ASSERT_TRUE(interceptor_ptr->observer_at(1).is_connected());
  EXPECT_EQ(interceptor_ptr->requests()[1].url, redirected_url);

  ASSERT_NO_FATAL_FAILURE(interceptor_ptr->SendResponse());
  delegate.WaitForResponseStarted();
  EXPECT_EQ(delegate.net_error(), net::OK);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Verify that cross-origin and opaque-origin OnAcceptCHFrameReceived calls
// return net::OK without restarting or adding headers, and record the
// kInactiveOrOriginMismatch return location bucket.
TEST_F(NavigationURLLoaderImplTest,
       AcceptCHFrameCrossOriginOrOpaqueOriginIgnored) {
  SetupClientHintsControllerDelegate(/*client_hints=*/{});
  const GURL target_url("https://b.example/target");
  const GURL cross_origin_url("https://a.example/other");

  TestNavigationURLLoaderDelegate delegate;
  auto [loader, interceptor_ptr] =
      StartAcceptCHFrameTestLoaderAndWaitForRequest(target_url, &delegate);
  ASSERT_TRUE(interceptor_ptr->observer_at(0).is_bound());
  interceptor_ptr->observer_at(0).FlushForTesting();
  ASSERT_TRUE(interceptor_ptr->observer_at(0).is_connected());

  base::HistogramTester histogram_tester;
  {
    base::test::TestFuture<int32_t> cross_origin_status;
    interceptor_ptr->observer_at(0)->OnAcceptCHFrameReceived(
        url::Origin::Create(cross_origin_url),
        {network::mojom::WebClientHintsType::kUAArch},
        cross_origin_status.GetCallback());
    EXPECT_EQ(cross_origin_status.Get(), net::OK);
  }
  {
    base::test::TestFuture<int32_t> opaque_origin_status;
    interceptor_ptr->observer_at(0)->OnAcceptCHFrameReceived(
        url::Origin(), {network::mojom::WebClientHintsType::kUAArch},
        opaque_origin_status.GetCallback());
    EXPECT_EQ(opaque_origin_status.Get(), net::OK);
  }
  EXPECT_EQ(interceptor_ptr->request_count(), 1);
  EXPECT_FALSE(loader->GetResourceRequestForTesting().headers.HasHeader(
      "sec-ch-ua-arch"));
  histogram_tester.ExpectUniqueSample(
      "Navigation.URLLoader.OnAcceptCHFrameReceived.ReturnLocation",
      NavigationURLLoaderImpl::OnAcceptCHFrameReceivedReturnLocation::
          kInactiveOrOriginMismatch,
      2);
  histogram_tester.ExpectTotalCount(
      "Navigation.URLLoader.OnAcceptCHFrameReceived.ExecutionTime", 2);

  ASSERT_NO_FATAL_FAILURE(interceptor_ptr->SendResponse());
  delegate.WaitForResponseStarted();
  EXPECT_EQ(delegate.net_error(), net::OK);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Verify that once OnReceiveResponse unbinds the loader and async
// ParseHeaders() is pending, cloned AcceptCHFrameObserver remotes are
// disconnected, late Clone() calls drop their receivers, and
// OnAcceptCHFrameReceived cannot reset LoaderHolder or restart the navigation.
TEST_F(NavigationURLLoaderImplTest,
       AcceptCHFrameIgnoredWhileResponseParseHeadersPending) {
  SetupClientHintsControllerDelegate(/*client_hints=*/{});
  const GURL initial_url("https://a.example/start");
  const GURL inner_url("https://a.example/inner.html");

  TestNavigationURLLoaderDelegate delegate;
  auto [loader, interceptor_ptr] =
      StartAcceptCHFrameTestLoaderAndWaitForRequest(initial_url, &delegate);
  ASSERT_TRUE(interceptor_ptr->observer_at(0).is_bound());
  interceptor_ptr->observer_at(0).FlushForTesting();
  ASSERT_TRUE(interceptor_ptr->observer_at(0).is_connected());

  // Redirect to the second leg.
  ASSERT_NO_FATAL_FAILURE(interceptor_ptr->SendRedirect(inner_url));
  delegate.WaitForRequestRedirected();
  loader->FollowRedirect({});
  interceptor_ptr->WaitForRequestCount(2);
  ASSERT_TRUE(interceptor_ptr->observer_at(1).is_bound());
  interceptor_ptr->observer_at(1).FlushForTesting();
  ASSERT_TRUE(interceptor_ptr->observer_at(1).is_connected());

  // Force async ParseHeaders() on the response so execution pauses while
  // LoaderHolder is in State::kUnbound.
  delegate.set_clear_parsed_headers_on_response(true);
  ASSERT_NO_FATAL_FAILURE(interceptor_ptr->SendResponse());
  delegate.WaitForOnReceiveResponse();
  EXPECT_EQ(delegate.on_request_handled_counter(), 0);

  // Late Clone() after OnReceiveResponse() must drop the receiver.
  mojo::Remote<network::mojom::AcceptCHFrameObserver> post_response_observer;
  static_cast<network::mojom::AcceptCHFrameObserver*>(loader.get())
      ->Clone(post_response_observer.BindNewPipeAndPassReceiver());

  // Queue OnAcceptCHFrameReceived over both Mojo remotes while ParseHeaders()
  // is still pending, and also verify direct invocation returns net::OK without
  // hitting LoaderHolder::CheckState() or restarting.
  bool leg1_callback_ran = false;
  interceptor_ptr->observer_at(0)->OnAcceptCHFrameReceived(
      url::Origin::Create(initial_url),
      {network::mojom::WebClientHintsType::kUAArch},
      base::BindOnce([](bool* ran, int32_t) { *ran = true; },
                     &leg1_callback_ran));
  bool leg2_callback_ran = false;
  interceptor_ptr->observer_at(1)->OnAcceptCHFrameReceived(
      url::Origin::Create(inner_url),
      {network::mojom::WebClientHintsType::kUAArch},
      base::BindOnce([](bool* ran, int32_t) { *ran = true; },
                     &leg2_callback_ran));

  base::HistogramTester histogram_tester;
  std::optional<int32_t> direct_status;
  static_cast<network::mojom::AcceptCHFrameObserver*>(loader.get())
      ->OnAcceptCHFrameReceived(
          url::Origin::Create(inner_url),
          {network::mojom::WebClientHintsType::kUAArch},
          base::BindOnce([](std::optional<int32_t>* out,
                            int32_t status) { *out = status; },
                         &direct_status));
  EXPECT_EQ(direct_status, net::OK);
  EXPECT_EQ(interceptor_ptr->request_count(), 2);
  EXPECT_FALSE(loader->GetResourceRequestForTesting().headers.HasHeader(
      "sec-ch-ua-arch"));
  histogram_tester.ExpectUniqueSample(
      "Navigation.URLLoader.OnAcceptCHFrameReceived.ReturnLocation",
      NavigationURLLoaderImpl::OnAcceptCHFrameReceivedReturnLocation::
          kInactiveOrOriginMismatch,
      1);

  // Allow ParseHeaders() to finish and verify the response commits normally.
  delegate.WaitForResponseStarted();
  EXPECT_EQ(delegate.net_error(), net::OK);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
  EXPECT_EQ(interceptor_ptr->request_count(), 2);

  interceptor_ptr->observer_at(0).FlushForTesting();
  EXPECT_FALSE(interceptor_ptr->observer_at(0).is_connected());
  EXPECT_FALSE(leg1_callback_ran);
  interceptor_ptr->observer_at(1).FlushForTesting();
  EXPECT_FALSE(interceptor_ptr->observer_at(1).is_connected());
  EXPECT_FALSE(leg2_callback_ran);
  post_response_observer.FlushForTesting();
  EXPECT_FALSE(post_response_observer.is_connected());
}

// Verify that non-HTTP(S) navigations leave `accept_ch_frame_observer` unbound
// in `CreateThrottlingLoaderAndStart()` and ignore `OnAcceptCHFrameReceived()`
// with `net::OK` even when `origin.IsSameOriginWith(url_)` is true.
TEST_F(NavigationURLLoaderImplTest, AcceptCHFrameUnboundAndIgnoredForNonHttp) {
  SetupClientHintsControllerDelegate(/*client_hints=*/{});
  const GURL blob_url(
      "blob:https://a.example/00000000-0000-0000-0000-000000000000");
  const url::Origin blob_origin = url::Origin::Create(blob_url);
  ASSERT_TRUE(blob_origin.IsSameOriginWith(blob_url));

  TestNavigationURLLoaderDelegate delegate;
  auto [loader, interceptor_ptr] =
      StartAcceptCHFrameTestLoaderAndWaitForRequest(blob_url, &delegate);
  EXPECT_FALSE(interceptor_ptr->observer_at(0).is_bound());

  base::HistogramTester histogram_tester;
  std::optional<int32_t> status;
  static_cast<network::mojom::AcceptCHFrameObserver*>(loader.get())
      ->OnAcceptCHFrameReceived(
          blob_origin, {network::mojom::WebClientHintsType::kUAArch},
          base::BindOnce(
              [](std::optional<int32_t>* out, int32_t val) { *out = val; },
              &status));
  EXPECT_EQ(status, net::OK);
  EXPECT_EQ(interceptor_ptr->request_count(), 1);
  histogram_tester.ExpectUniqueSample(
      "Navigation.URLLoader.OnAcceptCHFrameReceived.ReturnLocation",
      NavigationURLLoaderImpl::OnAcceptCHFrameReceivedReturnLocation::
          kInactiveOrOriginMismatch,
      1);

  ASSERT_NO_FATAL_FAILURE(interceptor_ptr->SendResponse());
  delegate.WaitForResponseStarted();
  EXPECT_EQ(delegate.net_error(), net::OK);
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
}

// Verify that `OnAcceptCHFrameReceived()` arriving over a cloned pipe while a
// reused default loader is executing an exclusive task replies `net::OK`
// without aborting when no restart is needed, and replies `net::ERR_ABORTED`
// before `OnComplete()` closes the observer pipes and fails the navigation when
// a restart would otherwise be triggered.
TEST_F(NavigationURLLoaderImplTest,
       AcceptCHFrameDuringExclusiveTaskAbortsNavigation) {
  ASSERT_TRUE(http_test_server_.Start());
  SetupClientHintsControllerDelegate(/*client_hints=*/{});
  const GURL redirect_url = http_test_server_.GetURL("/redirect301-to-echo");
  const GURL final_url = http_test_server_.GetURL("/echo");

  TestNavigationURLLoaderDelegate delegate;
  auto async_interceptor = std::make_unique<TestAsyncInterceptor>();
  auto* async_interceptor_ptr = async_interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(async_interceptor));

  auto loader =
      CreateTestLoader(redirect_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();

  async_interceptor_ptr->WaitUntilMaybeCreateLoader();
  async_interceptor_ptr->Unblock();

  // Default loader is now active (`State::kLoadingViaLoader`, no exclusive
  // task). Clone an `AcceptCHFrameObserver` pipe and follow the redirect into
  // the next interceptor check so `State::kLoadingViaLoader` and
  // `ExclusiveTaskType::kInterceptor` are active simultaneously.
  mojo::Remote<network::mojom::AcceptCHFrameObserver> cloned_observer;
  static_cast<network::mojom::AcceptCHFrameObserver*>(loader.get())
      ->Clone(cloned_observer.BindNewPipeAndPassReceiver());

  delegate.WaitForRequestRedirected();
  loader->FollowRedirect({});
  async_interceptor_ptr->WaitUntilMaybeCreateLoader();
  cloned_observer.FlushForTesting();
  ASSERT_TRUE(cloned_observer.is_connected());

  // When no critical hints are missing (no restart needed), the call should
  // still reply `net::OK` without aborting the navigation.
  {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<int32_t> ok_future;
    cloned_observer->OnAcceptCHFrameReceived(url::Origin::Create(final_url),
                                             /*accept_ch_frame=*/{},
                                             ok_future.GetCallback());
    EXPECT_EQ(ok_future.Get(), net::OK);
    EXPECT_EQ(delegate.on_request_handled_counter(), 0);
    EXPECT_TRUE(cloned_observer.is_connected());
    histogram_tester.ExpectUniqueSample(
        "Navigation.URLLoader.OnAcceptCHFrameReceived.ReturnLocation",
        NavigationURLLoaderImpl::OnAcceptCHFrameReceivedReturnLocation::
            kNoCriticalHintsMissing,
        1);
  }

  base::HistogramTester histogram_tester;
  base::test::TestFuture<int32_t> status_future;
  cloned_observer->OnAcceptCHFrameReceived(
      url::Origin::Create(final_url),
      {network::mojom::WebClientHintsType::kUAArch},
      status_future.GetCallback());
  EXPECT_EQ(status_future.Get(), net::ERR_ABORTED);

  cloned_observer.FlushForTesting();
  EXPECT_FALSE(cloned_observer.is_connected());
  if (delegate.on_request_handled_counter() == 0) {
    delegate.WaitForRequestFailed();
  }
  EXPECT_EQ(delegate.on_request_handled_counter(), 1);
  EXPECT_EQ(delegate.net_error(), net::ERR_ABORTED);
  histogram_tester.ExpectUniqueSample(
      "Navigation.URLLoader.OnAcceptCHFrameReceived.ReturnLocation",
      NavigationURLLoaderImpl::OnAcceptCHFrameReceivedReturnLocation::
          kDuringExclusiveTask,
      1);

  async_interceptor_ptr->Unblock();
}

// Verify that `LoaderHolder::BindReceiver()` (`MaybeCreateLoaderForResponse()`)
// closes cloned `AcceptCHFrameObserver` pipes and rejects subsequent `Clone()`
// and `OnAcceptCHFrameReceived()` calls while in `State::kLoadingViaReceiver`.
TEST_F(NavigationURLLoaderImplTest,
       ClonedAcceptCHFrameObserverRevokedOnBindReceiver) {
  ASSERT_TRUE(http_test_server_.Start());
  SetupClientHintsControllerDelegate(/*client_hints=*/{});
  const GURL hung_url = http_test_server_.GetURL("/hung");

  TestNavigationURLLoaderDelegate delegate;
  auto response_interceptor =
      std::make_unique<TestHoldingResponseInterceptor>();
  auto* response_interceptor_ptr = response_interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(response_interceptor));

  auto loader =
      CreateTestLoader(hung_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  loader->Start();
  SetLargeNavigationTimeout(*loader);

  mojo::Remote<network::mojom::AcceptCHFrameObserver> cloned_observer;
  static_cast<network::mojom::AcceptCHFrameObserver*>(loader.get())
      ->Clone(cloned_observer.BindNewPipeAndPassReceiver());
  cloned_observer.FlushForTesting();
  ASSERT_TRUE(cloned_observer.is_connected());

  // Trigger `OnComplete(ERR_TIMED_OUT)` -> `MaybeCreateLoaderForResponse()` ->
  // `LoaderHolder::BindReceiver()`, transitioning to `kLoadingViaReceiver`
  // while `received_response_` is still false.
  static_cast<NavigationURLLoaderImpl*>(loader.get())
      ->TriggerTimeoutForTesting();
  ASSERT_EQ(response_interceptor_ptr->response_count(), 1);
  cloned_observer.FlushForTesting();
  EXPECT_FALSE(cloned_observer.is_connected());

  mojo::Remote<network::mojom::AcceptCHFrameObserver> post_bind_observer;
  static_cast<network::mojom::AcceptCHFrameObserver*>(loader.get())
      ->Clone(post_bind_observer.BindNewPipeAndPassReceiver());
  post_bind_observer.FlushForTesting();
  EXPECT_FALSE(post_bind_observer.is_connected());

  base::HistogramTester histogram_tester;
  std::optional<int32_t> status;
  static_cast<network::mojom::AcceptCHFrameObserver*>(loader.get())
      ->OnAcceptCHFrameReceived(url::Origin::Create(hung_url),
                                {network::mojom::WebClientHintsType::kUAArch},
                                base::BindOnce([](std::optional<int32_t>* out,
                                                  int32_t val) { *out = val; },
                                               &status));
  EXPECT_EQ(status, net::OK);
  histogram_tester.ExpectUniqueSample(
      "Navigation.URLLoader.OnAcceptCHFrameReceived.ReturnLocation",
      NavigationURLLoaderImpl::OnAcceptCHFrameReceivedReturnLocation::
          kInactiveOrOriginMismatch,
      1);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(NavigationURLLoaderImplTest, DisallowedContentUriNavigation) {
  TestContentUriContentBrowserClient test_browser_client(/*is_allowed=*/false);
  ScopedContentBrowserClientSetting setting(&test_browser_client);
  TestNavigationURLLoaderDelegate delegate;
  const GURL url("content://blocked.authority/path");
  std::unique_ptr<NavigationURLLoaderImpl> loader =
      CreateTestLoader(url, std::string(), "GET", &delegate);
  loader->Start();
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, delegate.net_error());
  EXPECT_EQ(1, test_browser_client.call_count());
  EXPECT_EQ(url, test_browser_client.last_url());
}

TEST_F(NavigationURLLoaderImplTest, AllowedContentUriNavigation) {
  TestContentUriContentBrowserClient test_browser_client(/*is_allowed=*/true);
  ScopedContentBrowserClientSetting setting(&test_browser_client);
  TestNavigationURLLoaderDelegate delegate;
  const GURL url("content://allowed.authority/path");
  std::unique_ptr<NavigationURLLoaderImpl> loader =
      CreateTestLoader(url, std::string(), "GET", &delegate);
  loader->Start();
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_FILE_NOT_FOUND, delegate.net_error());
  EXPECT_EQ(1, test_browser_client.call_count());
  EXPECT_EQ(url, test_browser_client.last_url());
}

TEST_F(NavigationURLLoaderImplTest, RedirectToDisallowedContentUri) {
  base::test::ScopedFeatureList feature_list{
      features::kBypassRedirectChecksPerRequest};
  ASSERT_TRUE(http_test_server_.Start());
  TestContentUriContentBrowserClient test_browser_client(/*is_allowed=*/false);
  ScopedContentBrowserClientSetting setting(&test_browser_client);

  int64_t navigation_id = 0;
  FrameTreeNodeId frame_tree_node_id;
  TestNavigationURLLoaderDelegate delegate;
  const GURL content_url("content://blocked.authority/path");
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::make_unique<TestRedirectInterceptor>(
      content_url, /*bypass_redirect_checks=*/true, &navigation_id,
      &frame_tree_node_id));
  std::unique_ptr<NavigationURLLoaderImpl> loader =
      CreateTestLoader(http_test_server_.GetURL("/echo"), std::string(), "GET",
                       &delegate, blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  navigation_id = pending_navigation_->GetNavigationHandle()->GetNavigationId();
  frame_tree_node_id =
      pending_navigation_->GetNavigationHandle()->GetFrameTreeNodeId();
  loader->Start();
  delegate.WaitForRequestRedirected();
  loader->FollowRedirect({});
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, delegate.net_error());
  EXPECT_EQ(1, test_browser_client.call_count());
  EXPECT_EQ(content_url, test_browser_client.last_url());
}

TEST_F(NavigationURLLoaderImplTest, RedirectToAllowedContentUri) {
  base::test::ScopedFeatureList feature_list{
      features::kBypassRedirectChecksPerRequest};
  ASSERT_TRUE(http_test_server_.Start());
  TestContentUriContentBrowserClient test_browser_client(/*is_allowed=*/true);
  ScopedContentBrowserClientSetting setting(&test_browser_client);

  int64_t navigation_id = 0;
  FrameTreeNodeId frame_tree_node_id;
  TestNavigationURLLoaderDelegate delegate;
  const GURL content_url("content://allowed.authority/path");
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::make_unique<TestRedirectInterceptor>(
      content_url, /*bypass_redirect_checks=*/true, &navigation_id,
      &frame_tree_node_id));
  std::unique_ptr<NavigationURLLoaderImpl> loader =
      CreateTestLoader(http_test_server_.GetURL("/echo"), std::string(), "GET",
                       &delegate, blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  navigation_id = pending_navigation_->GetNavigationHandle()->GetNavigationId();
  frame_tree_node_id =
      pending_navigation_->GetNavigationHandle()->GetFrameTreeNodeId();
  loader->Start();
  delegate.WaitForRequestRedirected();
  loader->FollowRedirect({});
  delegate.WaitForRequestFailed();
  EXPECT_EQ(net::ERR_FILE_NOT_FOUND, delegate.net_error());
  EXPECT_EQ(1, test_browser_client.call_count());
  EXPECT_EQ(content_url, test_browser_client.last_url());
}
#endif  // BUILDFLAG(IS_ANDROID)

// Tests that header removals requested by a throttle on a redirect which is
// followed by the current (default) loader are reflected to the navigation's
// `ResourceRequest`, which is used when the request is restarted later.
TEST_F(NavigationURLLoaderImplTest,
       ThrottleHeaderRemovalOnRedirectUpdatesResourceRequest) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL final_url = http_test_server_.GetURL("/echo");
  const GURL start_url =
      http_test_server_.GetURL("/server-redirect?" + final_url.spec());

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(start_url, std::string(), "GET", &delegate);
  TestThrottleContentBrowserClient<TestHeaderThrottle> test_browser_client(
      start_url);
  ScopedContentBrowserClientSetting setting(&test_browser_client);

  loader->Start();

  delegate.WaitForRequestRedirected();
  EXPECT_TRUE(
      loader->GetResourceRequestForTesting().headers.HasHeader(kTestHeader));
  loader->FollowRedirect({});
  EXPECT_EQ(final_url, loader->GetResourceRequestForTesting().url);
  EXPECT_FALSE(
      loader->GetResourceRequestForTesting().headers.HasHeader(kTestHeader));

  delegate.WaitForResponseStarted();
  EXPECT_EQ(net::OK, delegate.net_error());
  EXPECT_FALSE(
      loader->GetResourceRequestForTesting().headers.HasHeader(kTestHeader));
}

// Tests that a header removed by a throttle on a redirect followed by the
// default loader isn't sent to an interceptor which intercepts the request on
// a later redirect (e.g. a service worker).
TEST_F(NavigationURLLoaderImplTest,
       ThrottleHeaderRemovalOnRedirectIsKeptForInterceptedRequest) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL intercepted_url = http_test_server_.GetURL("/intercepted");
  const GURL second_url =
      http_test_server_.GetURL("/server-redirect?" + intercepted_url.spec());
  const GURL start_url =
      http_test_server_.GetURL("/server-redirect?" + second_url.spec());

  auto interceptor =
      std::make_unique<TestRecordingInterceptor>(intercepted_url);
  auto* interceptor_ptr = interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(interceptor));

  TestNavigationURLLoaderDelegate delegate;
  auto loader =
      CreateTestLoader(start_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  TestThrottleContentBrowserClient<TestHeaderThrottle> test_browser_client(
      start_url);
  ScopedContentBrowserClientSetting setting(&test_browser_client);

  loader->Start();

  // The first redirect is followed by the default loader. The throttle removes
  // the header on this redirect.
  delegate.WaitForRequestRedirected();
  EXPECT_EQ(second_url, delegate.redirect_info().new_url);
  EXPECT_TRUE(
      loader->GetResourceRequestForTesting().headers.HasHeader(kTestHeader));
  loader->FollowRedirect({});
  EXPECT_FALSE(
      loader->GetResourceRequestForTesting().headers.HasHeader(kTestHeader));

  // The second redirect is intercepted, and the request is restarted with a new
  // loader.
  delegate.WaitForRequestRedirected();
  EXPECT_EQ(intercepted_url, delegate.redirect_info().new_url);
  loader->FollowRedirect({});
  interceptor_ptr->WaitForInterceptedRequest();

  ASSERT_EQ(1u, interceptor_ptr->intercepted_requests().size());
  EXPECT_EQ(intercepted_url, interceptor_ptr->intercepted_requests()[0].url);
  EXPECT_FALSE(interceptor_ptr->intercepted_requests()[0].headers.HasHeader(
      kTestHeader));
}

// Tests that a header removed by a throttle on a redirect followed by the
// default loader isn't resurrected when the navigation is restarted by an
// ACCEPT_CH frame on a later redirect leg.
TEST_F(NavigationURLLoaderImplTest,
       ThrottleHeaderRemovalOnRedirectIsKeptOnAcceptCHFrameRestart) {
  SetupClientHintsControllerDelegate(/*client_hints=*/{});
  ASSERT_TRUE(http_test_server_.Start());
  const GURL hung_url = http_test_server_.GetURL("/hung");
  const GURL start_url =
      http_test_server_.GetURL("/server-redirect?" + hung_url.spec());

  // Doesn't intercept anything, but records the tentative requests.
  auto interceptor = std::make_unique<TestRecordingInterceptor>(GURL());
  auto* interceptor_ptr = interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(interceptor));

  TestNavigationURLLoaderDelegate delegate;
  auto loader =
      CreateTestLoader(start_url, std::string(), "GET", &delegate,
                       blink::NavigationDownloadPolicy(),
                       /*is_main_frame=*/true,
                       /*upgrade_if_insecure=*/false,
                       /*is_ad_tagged=*/false, std::move(interceptors));
  TestThrottleContentBrowserClient<TestHeaderThrottle> test_browser_client(
      start_url);
  ScopedContentBrowserClientSetting setting(&test_browser_client);

  loader->Start();

  // The redirect is followed by the default loader. The throttle removes the
  // header on this redirect.
  delegate.WaitForRequestRedirected();
  EXPECT_TRUE(
      loader->GetResourceRequestForTesting().headers.HasHeader(kTestHeader));
  loader->FollowRedirect({});
  EXPECT_FALSE(
      loader->GetResourceRequestForTesting().headers.HasHeader(kTestHeader));
  const size_t tentative_request_count_before_restart =
      interceptor_ptr->tentative_requests().size();

  // Restart the navigation on the second leg (`hung_url`).
  base::test::TestFuture<int32_t> status_future;
  static_cast<network::mojom::AcceptCHFrameObserver*>(loader.get())
      ->OnAcceptCHFrameReceived(url::Origin::Create(hung_url),
                                {network::mojom::WebClientHintsType::kUAArch},
                                status_future.GetCallback());
  EXPECT_EQ(net::ERR_ABORTED, status_future.Get());

  ASSERT_EQ(tentative_request_count_before_restart + 1,
            interceptor_ptr->tentative_requests().size());
  const network::ResourceRequest& restarted_request =
      interceptor_ptr->tentative_requests().back();
  EXPECT_EQ(hung_url, restarted_request.url);
  EXPECT_TRUE(restarted_request.headers.HasHeader("sec-ch-ua-arch"));
  EXPECT_FALSE(restarted_request.headers.HasHeader(kTestHeader));
  EXPECT_FALSE(
      loader->GetResourceRequestForTesting().headers.HasHeader(kTestHeader));
}

// Tests that a restart with `RestartWithURLReset` (e.g. for Critical-CH)
// replays the original request, including the headers added by throttles in
// `WillStartRequest()`, even after a throttle removed the headers on a
// redirect followed by the default loader.
TEST_F(NavigationURLLoaderImplTest,
       RestartWithURLResetReplaysOriginalHeadersAfterRedirect) {
  struct ObservedRequest {
    std::string path;
    bool has_test_header;
  };
  base::Lock lock;
  std::vector<ObservedRequest> observed_requests;
  http_test_server_.RegisterRequestMonitor(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request) {
        base::AutoLock auto_lock(lock);
        observed_requests.push_back(
            {.path = std::string(request.GetURL().path()),
             .has_test_header = request.headers.contains(kTestHeader)});
      }));
  ASSERT_TRUE(http_test_server_.Start());
  const GURL final_url = http_test_server_.GetURL("/echo");
  const GURL start_url =
      http_test_server_.GetURL("/server-redirect-307?" + final_url.spec());

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(start_url, std::string(), "GET", &delegate);
  TestThrottleContentBrowserClient<TestRestartWithURLResetHeaderThrottle>
      test_browser_client(start_url);
  ScopedContentBrowserClientSetting setting(&test_browser_client);

  loader->Start();

  // The redirect to `final_url` is followed by the default loader. The
  // throttle removes the header on this redirect.
  delegate.WaitForRequestRedirected();
  EXPECT_EQ(final_url, delegate.redirect_info().new_url);
  loader->FollowRedirect({});

  // The response for `final_url` restarts the request from `start_url`.
  delegate.WaitForRequestRedirected();
  EXPECT_EQ(start_url, delegate.redirect_info().new_url);
  loader->FollowRedirect({});

  delegate.WaitForRequestRedirected();
  EXPECT_EQ(final_url, delegate.redirect_info().new_url);
  loader->FollowRedirect({});

  delegate.WaitForResponseStarted();
  EXPECT_EQ(net::OK, delegate.net_error());
  ASSERT_TRUE(http_test_server_.ShutdownAndWaitUntilComplete());

  base::AutoLock auto_lock(lock);
  ASSERT_EQ(4u, observed_requests.size());
  EXPECT_EQ("/server-redirect-307", observed_requests[0].path);
  EXPECT_TRUE(observed_requests[0].has_test_header);
  EXPECT_EQ("/echo", observed_requests[1].path);
  EXPECT_FALSE(observed_requests[1].has_test_header);
  // The restarted request to `start_url` has the header again.
  EXPECT_EQ("/server-redirect-307", observed_requests[2].path);
  EXPECT_TRUE(observed_requests[2].has_test_header);
  EXPECT_EQ("/echo", observed_requests[3].path);
  EXPECT_FALSE(observed_requests[3].has_test_header);
}

namespace {

// A throttle that adds both a regular header and a `cors_exempt_header` when
// starting `mutate_url`, and records the headers seen when starting
// `observe_url` (e.g., after a fallback redirect restarts the loader).
class TestHeaderMutatingThrottle final : public blink::URLLoaderThrottle {
 public:
  // `observed_headers` and `observed_cors_exempt_headers` must be non-null and
  // outlive this throttle.
  TestHeaderMutatingThrottle(
      const GURL& mutate_url,
      const GURL& observe_url,
      net::HttpRequestHeaders* observed_headers,
      net::HttpRequestHeaders* observed_cors_exempt_headers)
      : mutate_url_(mutate_url),
        observe_url_(observe_url),
        observed_headers_(observed_headers),
        observed_cors_exempt_headers_(observed_cors_exempt_headers) {
    CHECK(observed_headers_);
    CHECK(observed_cors_exempt_headers_);
  }

  void WillStartRequest(network::ResourceRequest* request,
                        bool* defer) override {
    if (request->url == mutate_url_) {
      request->headers.SetHeader("X-Throttle-Regular", "secret-regular");
      request->cors_exempt_headers.SetHeader("X-Client-Data",
                                             "secret-variations");
    } else if (request->url == observe_url_) {
      *observed_headers_ = request->headers;
      *observed_cors_exempt_headers_ = request->cors_exempt_headers;
    }
  }

 private:
  GURL mutate_url_;
  GURL observe_url_;
  const raw_ptr<net::HttpRequestHeaders> observed_headers_;
  const raw_ptr<net::HttpRequestHeaders> observed_cors_exempt_headers_;
};

class TestHeaderMutatingBrowserClient final : public ContentBrowserClient {
 public:
  TestHeaderMutatingBrowserClient(const GURL& mutate_url,
                                  const GURL& observe_url)
      : mutate_url_(mutate_url), observe_url_(observe_url) {}

  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      BrowserContext* browser_context,
      const base::RepeatingCallback<WebContents*()>& wc_getter,
      NavigationUIData* navigation_ui_data,
      FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override {
    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles;
    throttles.push_back(std::make_unique<TestHeaderMutatingThrottle>(
        mutate_url_, observe_url_, &observed_headers_,
        &observed_cors_exempt_headers_));
    return throttles;
  }

  const net::HttpRequestHeaders& observed_headers() const {
    return observed_headers_;
  }
  const net::HttpRequestHeaders& observed_cors_exempt_headers() const {
    return observed_cors_exempt_headers_;
  }

 private:
  GURL mutate_url_;
  GURL observe_url_;
  net::HttpRequestHeaders observed_headers_;
  net::HttpRequestHeaders observed_cors_exempt_headers_;
};

// Intercepts response handling for `trigger_url` via
// `MaybeCreateLoaderForResponse()` (which causes `NavigationURLLoaderImpl` to
// call `LoaderHolder::BindReceiver()` and destroy `url_loader_`), then sends a
// synthetic redirect to `fallback_url` (mirroring Signed Exchange and
// HTTPS-Upgrades fallback redirects).
class TestFallbackRedirectInterceptor final
    : public NavigationLoaderInterceptor {
 public:
  TestFallbackRedirectInterceptor(const GURL& trigger_url,
                                  const GURL& fallback_url)
      : trigger_url_(trigger_url), fallback_url_(fallback_url) {}

 private:
  void MaybeCreateLoader(
      const network::ResourceRequest& tentative_resource_request,
      BrowserContext* browser_context,
      LoaderCallback callback,
      FallbackCallback fallback_callback) override {
    std::move(callback).Run(std::nullopt);
  }

  bool MaybeCreateLoaderForResponse(
      const network::URLLoaderCompletionStatus& status,
      const network::ResourceRequest& request,
      network::mojom::URLResponseHeadPtr* response_head,
      mojo::ScopedDataPipeConsumerHandle* response_body,
      mojo::PendingReceiver<network::mojom::URLLoaderClient>* client_receiver,
      blink::ThrottlingURLLoader* url_loader,
      bool* skip_other_interceptors) override {
    if (request.url != trigger_url_) {
      return false;
    }
    *client_receiver = client_.BindNewPipeAndPassReceiver();
    net::RedirectInfo redirect_info;
    redirect_info.status_code = 307;
    redirect_info.new_method = "GET";
    redirect_info.new_url = fallback_url_;
    redirect_info.new_site_for_cookies =
        net::SiteForCookies::FromUrl(fallback_url_);
    client_->OnReceiveRedirect(redirect_info,
                               network::mojom::URLResponseHead::New());
    return true;
  }

  GURL trigger_url_;
  GURL fallback_url_;
  mojo::Remote<network::mojom::URLLoaderClient> client_;
};

}  // namespace

TEST_F(NavigationURLLoaderImplTest,
       FallbackRedirectRestoresPreThrottleHeaders) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL initial_url = http_test_server_.GetURL("/echo");
  const GURL fallback_url = http_test_server_.GetURL("/echoall");

  TestHeaderMutatingBrowserClient browser_client(initial_url, fallback_url);
  ScopedContentBrowserClientSetting setting(&browser_client);

  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::make_unique<TestFallbackRedirectInterceptor>(
      initial_url, fallback_url));

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(
      initial_url, "X-Initial: 1\r\nX-Remove-Me: old", "GET", &delegate,
      blink::NavigationDownloadPolicy(), /*is_main_frame=*/true,
      /*upgrade_if_insecure=*/false, /*is_ad_tagged=*/false,
      std::move(interceptors));
  loader->Start();
  delegate.WaitForRequestRedirected();

  network::HttpRequestHeadersUpdateParams params;
  params.removed_headers.push_back("X-Remove-Me");
  params.modified_headers.SetHeader("X-Redirect-Regular", "2");
  params.modified_cors_exempt_headers.SetHeader("Last-Event-ID", "3");
  loader->FollowRedirect(std::move(params));
  delegate.WaitForResponseStarted();

  EXPECT_FALSE(
      browser_client.observed_headers().HasHeader("X-Throttle-Regular"));
  EXPECT_FALSE(
      browser_client.observed_cors_exempt_headers().HasHeader("X-Client-Data"));
  EXPECT_FALSE(browser_client.observed_headers().HasHeader("X-Remove-Me"));
  EXPECT_EQ("1", browser_client.observed_headers().GetHeader("X-Initial"));
  EXPECT_EQ("2",
            browser_client.observed_headers().GetHeader("X-Redirect-Regular"));
  EXPECT_EQ("3", browser_client.observed_cors_exempt_headers().GetHeader(
                     "Last-Event-ID"));
}

TEST_F(NavigationURLLoaderImplTest,
       MultiHopRedirectThenFallbackRestoresPreThrottleHeaders) {
  ASSERT_TRUE(http_test_server_.Start());
  const GURL hop2_url = http_test_server_.GetURL("/echo");
  const GURL hop1_url =
      http_test_server_.GetURL("/server-redirect?" + hop2_url.spec());
  const GURL fallback_url = http_test_server_.GetURL("/echoall");

  TestHeaderMutatingBrowserClient browser_client(hop1_url, fallback_url);
  ScopedContentBrowserClientSetting setting(&browser_client);

  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::make_unique<TestFallbackRedirectInterceptor>(
      hop2_url, fallback_url));

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(
      hop1_url, "X-Initial: 1\r\nX-Remove-On-Hop1: old", "GET", &delegate,
      blink::NavigationDownloadPolicy(), /*is_main_frame=*/true,
      /*upgrade_if_insecure=*/false, /*is_ad_tagged=*/false,
      std::move(interceptors));
  loader->Start();

  // Hop 1: server redirect handled by the active `url_loader_`.
  delegate.WaitForRequestRedirected();
  network::HttpRequestHeadersUpdateParams hop1_params;
  hop1_params.removed_headers.push_back("X-Remove-On-Hop1");
  hop1_params.modified_headers.SetHeader("X-Added-On-Hop1-Regular", "h1-reg");
  hop1_params.modified_cors_exempt_headers.SetHeader("Last-Event-ID", "h1-ex");
  loader->FollowRedirect(std::move(hop1_params));

  // Hop 2: interceptor binds receiver and issues a fallback redirect.
  delegate.WaitForRequestRedirected();
  loader->FollowRedirect({});
  delegate.WaitForResponseStarted();

  EXPECT_FALSE(
      browser_client.observed_headers().HasHeader("X-Throttle-Regular"));
  EXPECT_FALSE(
      browser_client.observed_cors_exempt_headers().HasHeader("X-Client-Data"));
  EXPECT_FALSE(browser_client.observed_headers().HasHeader("X-Remove-On-Hop1"));
  EXPECT_EQ("1", browser_client.observed_headers().GetHeader("X-Initial"));
  EXPECT_EQ("h1-reg", browser_client.observed_headers().GetHeader(
                          "X-Added-On-Hop1-Regular"));
  EXPECT_EQ("h1-ex", browser_client.observed_cors_exempt_headers().GetHeader(
                         "Last-Event-ID"));
}

TEST_F(NavigationURLLoaderImplTest,
       AcceptCHFrameRestartRestoresPreThrottleHeaders) {
  SetupClientHintsControllerDelegate(/*client_hints=*/{});
  ASSERT_TRUE(http_test_server_.Start());
  const GURL hung_url = http_test_server_.GetURL("/hung");

  auto interceptor = std::make_unique<TestRecordingInterceptor>(GURL());
  auto* interceptor_ptr = interceptor.get();
  std::vector<std::unique_ptr<NavigationLoaderInterceptor>> interceptors;
  interceptors.push_back(std::move(interceptor));

  TestHeaderMutatingBrowserClient browser_client(hung_url, GURL());
  ScopedContentBrowserClientSetting setting(&browser_client);

  TestNavigationURLLoaderDelegate delegate;
  auto loader = CreateTestLoader(
      hung_url, "X-Initial: 1", "GET", &delegate,
      blink::NavigationDownloadPolicy(), /*is_main_frame=*/true,
      /*upgrade_if_insecure=*/false, /*is_ad_tagged=*/false,
      std::move(interceptors));
  loader->Start();

  const size_t tentative_request_count_before_restart =
      interceptor_ptr->tentative_requests().size();
  base::test::TestFuture<int32_t> status_future;
  static_cast<network::mojom::AcceptCHFrameObserver*>(loader.get())
      ->OnAcceptCHFrameReceived(url::Origin::Create(hung_url),
                                {network::mojom::WebClientHintsType::kUAArch},
                                status_future.GetCallback());
  EXPECT_EQ(net::ERR_ABORTED, status_future.Get());

  ASSERT_EQ(tentative_request_count_before_restart + 1,
            interceptor_ptr->tentative_requests().size());
  const network::ResourceRequest& restarted =
      interceptor_ptr->tentative_requests().back();
  EXPECT_FALSE(restarted.headers.HasHeader("X-Throttle-Regular"));
  EXPECT_FALSE(restarted.cors_exempt_headers.HasHeader("X-Client-Data"));
  EXPECT_EQ("1", restarted.headers.GetHeader("X-Initial"));
}

namespace {

class FakeVariationsClientForThrottleTest
    : public variations::VariationsClient {
 public:
  bool IsOffTheRecord() const override { return false; }

  variations::mojom::VariationsHeadersPtr GetVariationsHeaders()
      const override {
    auto headers = variations::mojom::VariationsHeaders::New();
    headers->headers_map[variations::mojom::GoogleWebVisibility::ANY] =
        "test-any";
    headers->headers_map[variations::mojom::GoogleWebVisibility::FIRST_PARTY] =
        "test-first-party";
    return headers;
  }
};

class VariationsTestBrowserContext : public TestBrowserContext {
 public:
  variations::VariationsClient* GetVariationsClient() override {
    return &variations_client_;
  }

 private:
  FakeVariationsClientForThrottleTest variations_client_;
};

}  // namespace

TEST_F(NavigationURLLoaderImplTest,
       CreateContentBrowserURLLoaderThrottlesOmitsVariationsThrottle) {
  VariationsTestBrowserContext browser_context;
  auto wc_getter =
      base::BindRepeating([]() -> WebContents* { return nullptr; });

  auto run_throttles = [&](bool include_variations_throttle) {
    network::ResourceRequest request;
    request.url = GURL("https://www.google.com/cert.cbor");
    request.method = "GET";
    request.credentials_mode = network::mojom::CredentialsMode::kOmit;

    auto throttles = CreateContentBrowserURLLoaderThrottles(
        request, &browser_context, wc_getter, /*navigation_ui_data=*/nullptr,
        FrameTreeNodeId(), /*navigation_id=*/std::nullopt,
        include_variations_throttle);
    for (const auto& throttle : throttles) {
      bool defer = false;
      throttle->WillStartRequest(&request, &defer);
    }
    return request;
  };

  {
    base::HistogramTester histograms;
    network::ResourceRequest request =
        run_throttles(/*include_variations_throttle=*/true);
    EXPECT_TRUE(
        request.cors_exempt_headers.HasHeader(variations::kClientDataHeader));
    histograms.ExpectTotalCount("Variations.Headers.RequestContextCategory", 1);
  }

  {
    base::HistogramTester histograms;
    network::ResourceRequest request =
        run_throttles(/*include_variations_throttle=*/false);
    EXPECT_FALSE(
        request.cors_exempt_headers.HasHeader(variations::kClientDataHeader));
    EXPECT_FALSE(request.headers.HasHeader(variations::kClientDataHeader));
    histograms.ExpectTotalCount("Variations.Headers.RequestContextCategory", 0);
  }
}

}  // namespace content
