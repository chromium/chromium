// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/prefetch/prefetch_url_loader_interceptor.h"

#include <map>
#include <optional>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/timer/elapsed_timer.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/browser/loader/response_head_update_params.h"
#include "content/browser/preloading/prefetch/prefetch_container.h"
#include "content/browser/preloading/prefetch/prefetch_features.h"
#include "content/browser/preloading/prefetch/prefetch_origin_prober.h"
#include "content/browser/preloading/prefetch/prefetch_params.h"
#include "content/browser/preloading/prefetch/prefetch_probe_result.h"
#include "content/browser/preloading/prefetch/prefetch_request.h"
#include "content/browser/preloading/prefetch/prefetch_servable_state.h"
#include "content/browser/preloading/prefetch/prefetch_service.h"
#include "content/browser/preloading/prefetch/prefetch_serving_handle.h"
#include "content/browser/preloading/prefetch/prefetch_single_redirect_hop.h"
#include "content/browser/preloading/prefetch/prefetch_test_util_internal.h"
#include "content/browser/preloading/prefetch/prefetch_type.h"
#include "content/browser/preloading/preloading.h"
#include "content/browser/preloading/preloading_attempt_impl.h"
#include "content/browser/preloading/preloading_data_impl.h"
#include "content/browser/preloading/speculation_rules/speculation_rules_tags.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/preloading_test_util.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"

namespace content {

using ::testing::_;

namespace {

// These tests leak mojo objects (like the PrefetchFromStringURLLoader) because
// they do not have valid mojo channels, which would normally delete the bound
// objects on destruction. This is expected and cannot be easily fixed without
// rewriting these as browsertests. The trade off for the speed and flexibility
// of unittests is an intentional decision.
#if defined(LEAK_SANITIZER)
#define DISABLE_ASAN(x) DISABLED_##x
#else
#define DISABLE_ASAN(x) x
#endif

const char kDNSCanaryCheckAddress[] = "http://testdnscanarycheck.com";
const char kTLSCanaryCheckAddress[] = "http://testtlscanarycheck.com";

network::mojom::URLLoaderFactory* UnreachableFallback(
    ResponseHeadUpdateParams) {
  NOTREACHED();
}

// "arg" type is `url::Origin`.
MATCHER(HasOpaqueFrameOrigin, "") {
  return arg.opaque();
}

// "arg" type is `net::IsolationInfo`.
MATCHER(IsEmptyIsolationInfo, "") {
  return arg.IsEmpty();
}

class TestPrefetchOriginProber : public PrefetchOriginProber {
 public:
  TestPrefetchOriginProber(BrowserContext* browser_context,
                           bool should_probe_origins_response,
                           const GURL& probe_url,
                           PrefetchProbeResult probe_result)
      : PrefetchOriginProber(browser_context,
                             GURL(kDNSCanaryCheckAddress),
                             GURL(kTLSCanaryCheckAddress)),
        should_probe_origins_response_(should_probe_origins_response),
        probe_url_(probe_url),
        probe_result_(probe_result) {}

  TestPrefetchOriginProber(BrowserContext* browser_context,
                           bool should_probe_origins_response,
                           const GURL& probe_url)
      : PrefetchOriginProber(browser_context,
                             GURL(kDNSCanaryCheckAddress),
                             GURL(kTLSCanaryCheckAddress)),
        should_probe_origins_response_(should_probe_origins_response),
        probe_url_(probe_url) {}

  bool ShouldProbeOrigins() const override {
    return should_probe_origins_response_;
  }

  void Probe(const GURL& url, OnProbeResultCallback callback) override {
    EXPECT_TRUE(should_probe_origins_response_);
    EXPECT_EQ(url, probe_url_);

    num_probes_++;

    if (probe_result_) {
      std::move(callback).Run(probe_result_.value());
    } else {
      callback_ = std::move(callback);
    }
  }

  void FinishProbe(PrefetchProbeResult result) {
    EXPECT_TRUE(callback_);
    std::move(callback_).Run(result);
  }

  int num_probes() const { return num_probes_; }

 private:
  bool should_probe_origins_response_;

  GURL probe_url_;
  std::optional<PrefetchProbeResult> probe_result_;
  OnProbeResultCallback callback_;

  int num_probes_{0};
};

class TestPrefetchServiceForInterceptor final : public PrefetchService {
 public:
  explicit TestPrefetchServiceForInterceptor(BrowserContext* browser_context)
      : PrefetchService(browser_context) {}

  void TakePrefetchOriginProber(
      std::unique_ptr<TestPrefetchOriginProber> test_origin_prober) {
    test_origin_prober_ = std::move(test_origin_prober);
  }

  int num_probes() const { return test_origin_prober_->num_probes(); }

  TestPrefetchOriginProber* test_origin_prober() {
    return test_origin_prober_.get();
  }

 private:
  PrefetchOriginProber* GetPrefetchOriginProber() const override {
    return test_origin_prober_.get();
  }

  void OnPrefetchCompletedOrFailed(
      const PrefetchContainer& prefetch_container) override {
    // Skip `active_prefetch_` check and related prefetch queue processing in
    // `PrefetchService`, because it's not set/used in
    // `TestPrefetchServiceForInterceptor`.
  }

  std::unique_ptr<TestPrefetchOriginProber> test_origin_prober_;
};

}  //  namespace

class PrefetchURLLoaderInterceptorTestBase : public PrefetchingMetricsTestBase {
 public:
  PrefetchURLLoaderInterceptorTestBase() = default;

  void SetUp() override {
    PrefetchingMetricsTestBase::SetUp();

    test_content_browser_client_ = std::make_unique<
        ::testing::StrictMock<ScopedMockContentBrowserClient>>();

    auto prefetch_service =
        std::make_unique<TestPrefetchServiceForInterceptor>(browser_context());

    PrefetchService::SetFromFrameTreeNodeIdForTesting(
        web_contents()->GetPrimaryMainFrame()->GetFrameTreeNodeId(),
        std::move(prefetch_service));

    NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://example.com/referrer"));

    auto navigation_simulator = NavigationSimulator::CreateBrowserInitiated(
        GURL("https://test.com"), web_contents());
    navigation_simulator->Start();

    PrefetchSingleRedirectHop::SetOnIsolatedCookieCopyStartCallbackForTesting(
        base::BindRepeating(&PrefetchURLLoaderInterceptorTestBase::
                                OnIsolatedCookieCopyStartForTesting,
                            base::Unretained(this)));
  }

  void TearDown() override {
    interceptor_.release();

    PrefetchSingleRedirectHop::SetOnIsolatedCookieCopyStartCallbackForTesting(
        {});

    PrefetchingMetricsTestBase::TearDown();
  }

  TestPrefetchServiceForInterceptor* GetPrefetchService() {
    return static_cast<TestPrefetchServiceForInterceptor*>(
        PrefetchService::GetFromFrameTreeNodeId(
            web_contents()->GetPrimaryMainFrame()->GetFrameTreeNodeId()));
  }

  void CreateInterceptor(
      std::optional<blink::DocumentToken> initiator_document_token) {
    interceptor_ = std::make_unique<PrefetchURLLoaderInterceptor>(
        PrefetchServiceWorkerState::kDisallowed,
        /*service_worker_handle=*/nullptr,
        web_contents()->GetPrimaryMainFrame()->GetFrameTreeNodeId(),
        std::move(initiator_document_token));
  }

  void MaybeCreateLoaderAndWait(const GURL& test_url) {
    MaybeCreateLoader(test_url);
    WaitForCallback(test_url);
  }

  void MaybeCreateLoader(const GURL& test_url) {
    network::ResourceRequest request;
    request.url = test_url;
    request.resource_type =
        static_cast<int>(blink::mojom::ResourceType::kMainFrame);
    request.method = "GET";
    MaybeCreateLoader(request);
  }

  void MaybeCreateLoader(const network::ResourceRequest& request) {
    interceptor_->MaybeCreateLoader(
        request, browser_context(),
        base::BindOnce(&PrefetchURLLoaderInterceptorTestBase::LoaderCallback,
                       base::Unretained(this), request.url),
        base::BindOnce(UnreachableFallback));
  }

  void WaitForCallback(const GURL& url) {
    auto itr = was_intercepted_.find(url);
    if (itr != was_intercepted_.end()) {
      return;
    }

    base::RunLoop run_loop;
    on_loader_callback_closure_[url] = run_loop.QuitClosure();
    run_loop.Run();
  }

  void LoaderCallback(
      const GURL& url,
      std::optional<NavigationLoaderInterceptor::Result> interceptor_result) {
    was_intercepted_[url] =
        interceptor_result &&
        interceptor_result->single_request_factory != nullptr;

    auto itr = on_loader_callback_closure_.find(url);
    if (itr != on_loader_callback_closure_.end() && itr->second) {
      std::move(itr->second).Run();
    }
  }

  std::optional<bool> was_intercepted(const GURL& url) {
    if (was_intercepted_.find(url) == was_intercepted_.end()) {
      return std::nullopt;
    }
    return was_intercepted_[url];
  }

  NavigationRequest* navigation_request() {
    return FrameTreeNode::GloballyFindByID(
               web_contents()->GetPrimaryMainFrame()->GetFrameTreeNodeId())
        ->navigation_request();
  }

  void SetOnIsolatedCookieCopyStartForTesting(const GURL& prefetch_url,
                                              const GURL& redirect_url,
                                              base::OnceClosure closure) {
    auto key = std::make_pair(prefetch_url, redirect_url);
    EXPECT_TRUE(on_isolated_cookie_copy_start_closure_.find(key) ==
                on_isolated_cookie_copy_start_closure_.end());

    on_isolated_cookie_copy_start_closure_[key] = std::move(closure);
  }

  void OnIsolatedCookieCopyStartForTesting(const GURL& prefetch_url,
                                           const GURL& redirect_url) {
    auto itr = on_isolated_cookie_copy_start_closure_.find(
        std::make_pair(prefetch_url, redirect_url));
    if (itr == on_isolated_cookie_copy_start_closure_.end()) {
      return;
    }
    ASSERT_TRUE(itr->second);
    std::move(itr->second).Run();
  }

  ScopedMockContentBrowserClient* test_content_browser_client() {
    return test_content_browser_client_.get();
  }

  base::WeakPtr<PrefetchContainer> CreateSpeculationRulesPrefetchContainer(
      const GURL& prefetch_url,
      PrefetchType prefetch_type,
      const blink::DocumentToken& referring_document_token) {
    auto* preloading_data =
        PreloadingData::GetOrCreateForWebContents(web_contents());
    PreloadingURLMatchCallback matcher =
        PreloadingDataImpl::GetPrefetchServiceMatcher(
            *GetPrefetchService(),
            PrefetchKey(referring_document_token, prefetch_url));

    auto* attempt = static_cast<PreloadingAttemptImpl*>(
        preloading_data->AddPreloadingAttempt(
            GetPredictorForPreloadingTriggerType(prefetch_type.trigger_type()),
            PreloadingType::kPrefetch, std::move(matcher),
            web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId()));

    attempt->SetSpeculationEagerness(prefetch_type.GetEagerness());

    auto prefetch_request = PrefetchRequest::CreateRendererInitiated(
        *main_rfhi(), referring_document_token, prefetch_url,
        std::move(prefetch_type), blink::mojom::Referrer(),
        std::make_optional(SpeculationRulesTags()),
        /*no_vary_search_hint=*/std::nullopt,
        /*priority=*/std::nullopt,
        /*prefetch_document_manager=*/nullptr,
        PreloadPipelineInfo::Create(
            /*planned_max_preloading_type=*/PreloadingType::kPrefetch),
        attempt->GetWeakPtr());
    return GetPrefetchService()
        ->AddPrefetchRequestWithoutStartingPrefetchForTesting(
            std::move(prefetch_request));
  }

  base::WeakPtr<PrefetchContainer> CreateSpeculationRulesPrefetchContainer(
      const GURL& prefetch_url,
      PrefetchType prefetch_type) {
    return CreateSpeculationRulesPrefetchContainer(prefetch_url, prefetch_type,
                                                   MainDocumentToken());
  }

  base::WeakPtr<PrefetchContainer> CreateEmbedderPrefetchContainer(
      const GURL& prefetch_url,
      PrefetchType prefetch_type,
      const std::optional<url::Origin> referring_origin = std::nullopt) {
    auto prefetch_request = PrefetchRequest::CreateBrowserInitiated(
        *web_contents(), prefetch_url, std::move(prefetch_type),
        test::kPreloadingEmbedderHistogramSuffixForTesting,
        blink::mojom::Referrer(), std::move(referring_origin),
        /*no_vary_search_hint=*/std::nullopt,
        /*priority=*/std::nullopt,
        PreloadPipelineInfo::Create(
            /*planned_max_preloading_type=*/PreloadingType::kPrefetch),
        /*attempt=*/nullptr);
    return GetPrefetchService()
        ->AddPrefetchRequestWithoutStartingPrefetchForTesting(
            std::move(prefetch_request));
  }

  void SimulateCookieCopyProcess(PrefetchContainer& prefetch_container) {
    PrefetchServingHandle serving_handle =
        prefetch_container.CreateServingHandle();
    ASSERT_TRUE(serving_handle.IsIsolatedNetworkContextRequiredToServe());
    serving_handle.OnIsolatedCookieCopyStartForTesting();
    task_environment()->FastForwardBy(base::Milliseconds(10));
    serving_handle.OnIsolatedCookieCopyCompleteForTesting();
  }

  // When prefetch is served for navigation (depending on the `GetParam()`
  // value), `WillCreateURLLoaderFactory()` can be called with `kNavigation`.
  void IgnoreWillCreateURLLoaderFactoryForNavigation() {
    EXPECT_CALL(
        *test_content_browser_client(),
        WillCreateURLLoaderFactory(
            _, _, _, ContentBrowserClient::URLLoaderFactoryType::kNavigation, _,
            _, _, _, _, _, _, _, _, _, _))
        .Times(::testing::AtMost(1));
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_for_reusable_;
  base::test::ScopedFeatureList scoped_feature_list_for_new_wait_loop_;

 private:
  base::ScopedMockElapsedTimersForTest scoped_test_timer_;

  std::unique_ptr<PrefetchURLLoaderInterceptor> interceptor_;

  std::map<GURL, bool> was_intercepted_;
  std::map<GURL, base::OnceClosure> on_loader_callback_closure_;

  std::map<std::pair<GURL, GURL>, base::OnceClosure>
      on_isolated_cookie_copy_start_closure_;

  std::unique_ptr<ScopedMockContentBrowserClient> test_content_browser_client_;

  // Disable sampling of UKM preloading logs.
  content::test::PreloadingConfigOverride preloading_config_override_;
};

namespace {

class PrefetchURLLoaderInterceptorTest
    : public PrefetchURLLoaderInterceptorTestBase {};

TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(InterceptNavigationCookieCopyCompleted)) {
  const GURL kTestUrl("https://foo.com");

  EXPECT_CALL(*test_content_browser_client(),
              WillCreateURLLoaderFactory(
                  testing::NotNull(), main_rfh(),
                  main_rfh()->GetProcess()->GetDeprecatedID(),
                  ContentBrowserClient::URLLoaderFactoryType::kNavigation,
                  HasOpaqueFrameOrigin(), IsEmptyIsolationInfo(),
                  testing::Optional(navigation_request()->GetNavigationId()),
                  ukm::SourceIdObj::FromInt64(
                      navigation_request()->GetNextPageUkmSourceId()),
                  testing::_, testing::IsNull(), testing::NotNull(),
                  testing::IsNull(), testing::IsNull(), testing::IsNull(),
                  /*is_for_network_service=*/false));

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  MakeServableStreamingURLLoaderForTest(
      prefetch_container.get(), SuccessfulPrefetchResponseHeadForTesting(),
      "test body");

  // Simulate the cookie copy process starting and finishing before
  // |MaybeCreateLoader| is called.
  SimulateCookieCopyProcess(*prefetch_container);

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoaderAndWait(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_TRUE(was_intercepted(kTestUrl).value());

  histogram_tester().ExpectUniqueTimeSample(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime", base::TimeDelta(),
      1);

  EXPECT_EQ(GetPrefetchService()->num_probes(), 0);
  EXPECT_EQ(prefetch_container->GetPrefetchStatus(),
            PrefetchStatus::kPrefetchResponseUsed);
  ExpectCorrectUkmLogs(
      {.outcome = PreloadingTriggeringOutcome::kSuccess, .is_accurate = true},
      kTestUrl);
}

TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(InterceptNavigationCookieCopyInProgress)) {
  const GURL kTestUrl("https://example.com");

  EXPECT_CALL(*test_content_browser_client(),
              WillCreateURLLoaderFactory(
                  testing::NotNull(), main_rfh(),
                  main_rfh()->GetProcess()->GetDeprecatedID(),
                  ContentBrowserClient::URLLoaderFactoryType::kNavigation,
                  HasOpaqueFrameOrigin(), IsEmptyIsolationInfo(),
                  testing::Optional(navigation_request()->GetNavigationId()),
                  ukm::SourceIdObj::FromInt64(
                      navigation_request()->GetNextPageUkmSourceId()),
                  testing::_, testing::IsNull(), testing::NotNull(),
                  testing::IsNull(), testing::IsNull(), testing::IsNull(),
                  /*is_for_network_service=*/false));

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  MakeServableStreamingURLLoaderForTest(
      prefetch_container.get(), SuccessfulPrefetchResponseHeadForTesting(),
      "test body");

  // Simulate the cookie copy process starting, but not finishing until after
  // |MaybeCreateLoader| is called.
  auto serving_handle = prefetch_container->CreateServingHandle();
  serving_handle.OnIsolatedCookieCopyStartForTesting();
  task_environment()->FastForwardBy(base::Milliseconds(10));

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoader(kTestUrl);

  // A decision on whether the navigation should be intercepted shouldn't be
  // made until after the cookie copy process is completed.
  EXPECT_FALSE(was_intercepted(kTestUrl).has_value());

  task_environment()->FastForwardBy(base::Milliseconds(20));

  serving_handle.OnIsolatedCookieCopyCompleteForTesting();
  WaitForCallback(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_TRUE(was_intercepted(kTestUrl).value());

  histogram_tester().ExpectUniqueTimeSample(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime",
      base::Milliseconds(20), 1);

  EXPECT_EQ(GetPrefetchService()->num_probes(), 0);
  ExpectCorrectUkmLogs(
      {.outcome = PreloadingTriggeringOutcome::kSuccess, .is_accurate = true},
      kTestUrl);
}

TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(InterceptNavigationNoCookieCopyNeeded)) {
  const GURL kTestUrl("https://example.com");

  EXPECT_CALL(*test_content_browser_client(),
              WillCreateURLLoaderFactory(
                  testing::NotNull(), main_rfh(),
                  main_rfh()->GetProcess()->GetDeprecatedID(),
                  ContentBrowserClient::URLLoaderFactoryType::kNavigation,
                  HasOpaqueFrameOrigin(), IsEmptyIsolationInfo(),
                  testing::Optional(navigation_request()->GetNavigationId()),
                  ukm::SourceIdObj::FromInt64(
                      navigation_request()->GetNextPageUkmSourceId()),
                  testing::_, testing::IsNull(), testing::NotNull(),
                  testing::IsNull(), testing::IsNull(), testing::IsNull(),
                  /*is_for_network_service=*/false));

  // No cookies are copied for prefetches where |use_isolated_network_context|
  // is false (i.e. same origin prefetches).
  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/false,
                             blink::mojom::SpeculationEagerness::kImmediate));

  MakeServableStreamingURLLoaderForTest(
      prefetch_container.get(), SuccessfulPrefetchResponseHeadForTesting(),
      "test body");

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoaderAndWait(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_TRUE(was_intercepted(kTestUrl).value());

  histogram_tester().ExpectUniqueTimeSample(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime", base::TimeDelta(),
      1);

  EXPECT_EQ(GetPrefetchService()->num_probes(), 0);
  ExpectCorrectUkmLogs(
      {.outcome = PreloadingTriggeringOutcome::kSuccess, .is_accurate = true},
      kTestUrl);
}

TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(InterceptNavigation_Embedder)) {
  const GURL kTestUrl("https://example.com");

  EXPECT_CALL(*test_content_browser_client(),
              WillCreateURLLoaderFactory(
                  testing::NotNull(), main_rfh(),
                  main_rfh()->GetProcess()->GetDeprecatedID(),
                  ContentBrowserClient::URLLoaderFactoryType::kNavigation,
                  HasOpaqueFrameOrigin(), IsEmptyIsolationInfo(),
                  testing::Optional(navigation_request()->GetNavigationId()),
                  ukm::SourceIdObj::FromInt64(
                      navigation_request()->GetNextPageUkmSourceId()),
                  testing::_, testing::IsNull(), testing::NotNull(),
                  testing::IsNull(), testing::IsNull(), testing::IsNull(),
                  /*is_for_network_service=*/false));

  // Creates a same-origin embedder prefetch, which means cookie copy is not
  // needed.
  auto prefetch_container = CreateEmbedderPrefetchContainer(
      kTestUrl,
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      url::Origin::Create(kTestUrl));

  MakeServableStreamingURLLoaderForTest(
      prefetch_container.get(), SuccessfulPrefetchResponseHeadForTesting(),
      "test body");

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  // Creates PrefetchURLLoaderInterceptor where initiator_document_token is
  // empty (i.e., this will be the case of normal browser-initiated
  // navigations)
  CreateInterceptor(/*initiator_document_token=*/std::nullopt);
  MaybeCreateLoaderAndWait(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_TRUE(was_intercepted(kTestUrl).value());

  histogram_tester().ExpectUniqueTimeSample(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime", base::TimeDelta(),
      1);

  EXPECT_EQ(GetPrefetchService()->num_probes(), 0);
  EXPECT_EQ(prefetch_container->GetPrefetchStatus(),
            PrefetchStatus::kPrefetchResponseUsed);
}

TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(DoNotInterceptNavigationNoPrefetch)) {
  const GURL kTestUrl("https://example.com");

  EXPECT_CALL(*test_content_browser_client(), WillCreateURLLoaderFactory)
      .Times(0);

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  // With no prefetch set, the navigation shouldn't be intercepted.

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoaderAndWait(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_FALSE(was_intercepted(kTestUrl).value());

  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime", 0);

  EXPECT_EQ(GetPrefetchService()->num_probes(), 0);

  auto actual = test_ukm_recorder()->GetEntries(
      ukm::builders::Preloading_Attempt::kEntryName,
      test::GetPreloadingAttemptUkmMetrics());
  EXPECT_EQ(actual.size(), 0u);
}

// Tests that the navigation shouldn't be intercepted if there is no matching
// prefetch. Currently, a referring DocumentToken (note that thiswill be nullopt
// when browser-initiated prefetch) and a prefetch url (which compose
// PrefetchKey) will be taken into account when matching.
TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(DoNotInterceptNavigationNoMatching)) {
  const GURL kTestUrl("https://example.com");

  EXPECT_CALL(*test_content_browser_client(), WillCreateURLLoaderFactory)
      .Times(0);

  // Creates speculation rules prefetch that has different prefetch url from
  // kTestUrl.
  auto prefetch_container_speculation_rules_diff_url =
      CreateSpeculationRulesPrefetchContainer(
          GURL("https://example.com/different"),
          PrefetchType(PreloadingTriggerType::kSpeculationRule,
                       /*use_prefetch_proxy=*/false,
                       blink::mojom::SpeculationEagerness::kImmediate));

  MakeServableStreamingURLLoaderForTest(
      prefetch_container_speculation_rules_diff_url.get(),
      SuccessfulPrefetchResponseHeadForTesting(), "test body");

  // Creates a speculation rules prefetch that has a different DocumentToken
  // from the current main document's.
  auto prefetch_container_speculation_rules_diff_token =
      CreateSpeculationRulesPrefetchContainer(
          kTestUrl,
          PrefetchType(PreloadingTriggerType::kSpeculationRule,
                       /*use_prefetch_proxy=*/false,
                       blink::mojom::SpeculationEagerness::kImmediate),
          blink::DocumentToken());
  MakeServableStreamingURLLoaderForTest(
      prefetch_container_speculation_rules_diff_token.get(),
      SuccessfulPrefetchResponseHeadForTesting(), "test body");

  // Creates an embedder prefetch, whose DocumentToken will be nullopt.
  auto prefetch_container_embedder = CreateEmbedderPrefetchContainer(
      kTestUrl,
      PrefetchType(PreloadingTriggerType::kEmbedder,
                   /*use_prefetch_proxy=*/false),
      url::Origin::Create(kTestUrl));
  MakeServableStreamingURLLoaderForTest(
      prefetch_container_embedder.get(),
      SuccessfulPrefetchResponseHeadForTesting(), "test body");

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  // Neither of above three prefetches will not be served and the navigation
  // will not be intercepted, because their referring DocumentToken or/and
  // prefetch url aren't align with navigation's params.
  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoaderAndWait(kTestUrl);
  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_FALSE(was_intercepted(kTestUrl).value());
}

TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(DoNotInterceptNavigationPrefetchNotStarted)) {
  const GURL kTestUrl("https://example.com");

  EXPECT_CALL(*test_content_browser_client(), WillCreateURLLoaderFactory)
      .Times(0);

  // Without a prefetch started, the navigation shouldn't be intercepted.
  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  prefetch_container->SimulatePrefetchEligibleForTest();

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoaderAndWait(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_FALSE(was_intercepted(kTestUrl).value());

  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime", 0);

  EXPECT_EQ(GetPrefetchService()->num_probes(), 0);
  ExpectCorrectUkmLogs({.holdback = PreloadingHoldbackStatus::kUnspecified,
                        .outcome = PreloadingTriggeringOutcome::kUnspecified});
}

TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(DoNotInterceptNavigationStalePrefetchedResponse)) {
  const GURL kTestUrl("https://example.com");

  EXPECT_CALL(*test_content_browser_client(), WillCreateURLLoaderFactory)
      .Times(0);

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  MakeServableStreamingURLLoaderForTest(
      prefetch_container.get(), SuccessfulPrefetchResponseHeadForTesting(),
      "test body");

  // Advance time enough so that the response is considered stale.
  task_environment()->FastForwardBy(2 * PrefetchCacheableDuration());

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoaderAndWait(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_FALSE(was_intercepted(kTestUrl).value());

  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime", 0);

  EXPECT_EQ(GetPrefetchService()->num_probes(), 0);
  ExpectCorrectUkmLogs({});
}

TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(DoNotInterceptNavigationCookiesChanged)) {
  // The prefetch URL should be cross-site to go through cookie-related checks.
  const GURL kTestUrl("https://cross-site.example.org");

  EXPECT_CALL(*test_content_browser_client(), WillCreateURLLoaderFactory)
      .Times(0);

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  MakeServableStreamingURLLoaderForTest(
      prefetch_container.get(), SuccessfulPrefetchResponseHeadForTesting(),
      "test body");

  // Since the cookies associated with |kTestUrl| have changed, the prefetch can
  // no longer be served.
  ASSERT_TRUE(SetCookie(kTestUrl, "test-cookie"));

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoaderAndWait(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_FALSE(was_intercepted(kTestUrl).value());

  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime", 0);

  EXPECT_EQ(GetPrefetchService()->num_probes(), 0);
  // kenoss@ is not sure what this test is checking.
  //
  // - `PrefetchProxy.AccurateTriggering` should be true if a navigation started
  //   that is potentially matching to the prefetchand `PrefetchContainer` is
  //   alive at the timing.
  // - It is done in the above `MaybeCreateLoaderAndWait()`, which emulates part
  //   of navigation, `PrefetchURLLoaderInterceptor::MaybeCreateLoader()`.
  //
  // So, the prefetch is recorded as accurate by the navigation to `kTestUrl`.
  // But,
  //
  // - `ExpectCorrectUkmLogs()` emulates another part of navigation,
  //   `PreloadingDataImpl::DidStart/FinishNavigation()`.
  // - But there are discordance:
  //   - `PrefetchURLLoaderInterceptor` uses `NavigationRequest` that is taken
  //     from `FrameTreeNode`. `ExpectCorrectUkmLogs()` creates
  //     `MockNavigationHandle`. They are different.
  //   - In this test, URLs are different.
  //
  // TODO(crbug.com/359802755): Investigate more and use correct URLs.
  ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kFailure,
                        .failure = ToPreloadingFailureReason(
                            PrefetchStatus::kPrefetchNotUsedCookiesChanged),
                        .is_accurate = true,
                        .expect_ready_time = true});
}

TEST_F(PrefetchURLLoaderInterceptorTest, DISABLE_ASAN(ProbeSuccess)) {
  const GURL kTestUrl("https://cross-site.example");

  EXPECT_CALL(*test_content_browser_client(),
              WillCreateURLLoaderFactory(
                  testing::NotNull(), main_rfh(),
                  main_rfh()->GetProcess()->GetDeprecatedID(),
                  ContentBrowserClient::URLLoaderFactoryType::kNavigation,
                  HasOpaqueFrameOrigin(), IsEmptyIsolationInfo(),
                  testing::Optional(navigation_request()->GetNavigationId()),
                  ukm::SourceIdObj::FromInt64(
                      navigation_request()->GetNextPageUkmSourceId()),
                  testing::_, testing::IsNull(), testing::NotNull(),
                  testing::IsNull(), testing::IsNull(), testing::IsNull(),
                  /*is_for_network_service=*/false));

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  MakeServableStreamingURLLoaderForTest(
      prefetch_container.get(), SuccessfulPrefetchResponseHeadForTesting(),
      "test body");

  SimulateCookieCopyProcess(*prefetch_container);

  // Set up |TestPrefetchOriginProber| to require a probe and simulate a
  // successful probe.
  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/true, kTestUrl,
          PrefetchProbeResult::kDNSProbeSuccess));

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoaderAndWait(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_TRUE(was_intercepted(kTestUrl).value());

  EXPECT_EQ(GetPrefetchService()->num_probes(), 1);
  ExpectCorrectUkmLogs(
      {.outcome = PreloadingTriggeringOutcome::kSuccess, .is_accurate = true},
      kTestUrl);
}

TEST_F(PrefetchURLLoaderInterceptorTest, DISABLE_ASAN(ProbeFailure)) {
  const GURL kTestUrl("https://cross-site.example");

  EXPECT_CALL(*test_content_browser_client(), WillCreateURLLoaderFactory)
      .Times(0);

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  MakeServableStreamingURLLoaderForTest(
      prefetch_container.get(), SuccessfulPrefetchResponseHeadForTesting(),
      "test body");

  SimulateCookieCopyProcess(*prefetch_container);

  // Set up |TestPrefetchOriginProber| to require a probe and simulate a
  // unsuccessful probe.
  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/true, kTestUrl,
          PrefetchProbeResult::kDNSProbeFailure));

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoaderAndWait(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_FALSE(was_intercepted(kTestUrl).value());

  EXPECT_EQ(GetPrefetchService()->num_probes(), 1);
  // Ditto to `ExpectCorrectUkmLogs()` in
  // `DoNotInterceptNavigationCookiesChanged`.
  //
  // TODO(crbug.com/359802755): Investigate more and use correct URLs.
  ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kFailure,
                        .failure = ToPreloadingFailureReason(
                            PrefetchStatus::kPrefetchNotUsedProbeFailed),
                        .is_accurate = true,
                        .expect_ready_time = true});
}

enum class NotServableReason {
  kOnCompleteFailure,
  kAnotherRequest,
  kAnotherRequestCompleted,
};

class PrefetchURLLoaderInterceptorBecomeNotServableTest
    : public PrefetchURLLoaderInterceptorTestBase,
      public ::testing::WithParamInterface<NotServableReason> {};

TEST_P(PrefetchURLLoaderInterceptorBecomeNotServableTest, DISABLE_ASAN(Basic)) {
  // It is possible for a prefetch to initially be marked as servable, but
  // becomes not servable at some point between PrefetchURLLoaderInterceptor
  // gets the prefetch and when it tries to serve it. This can happen when
  // waiting for a probe to complete or the cookie copy to complete.

  IgnoreWillCreateURLLoaderFactoryForNavigation();

  const GURL kTestUrl("https://example.com");

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  auto pending_request =
      MakeManuallyServableStreamingURLLoaderForTest(prefetch_container.get());

  mojo::ScopedDataPipeProducerHandle producer_handle;
  {
    mojo::ScopedDataPipeConsumerHandle consumer_handle;
    std::string content = "test body";
    CHECK_EQ(
        mojo::CreateDataPipe(content.size(), producer_handle, consumer_handle),
        MOJO_RESULT_OK);
    CHECK_EQ(MOJO_RESULT_OK,
             producer_handle->WriteAllData(base::as_byte_span(content)));
    pending_request.client->OnReceiveResponse(
        SuccessfulPrefetchResponseHeadForTesting(), std::move(consumer_handle),
        std::nullopt);
  }

  // Simulate the cookie copy process starting, but not finishing until after
  // |MaybeCreateLoader| is called.
  auto serving_handle = prefetch_container->CreateServingHandle();
  serving_handle.OnIsolatedCookieCopyStartForTesting();
  task_environment()->FastForwardBy(base::Milliseconds(10));

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  CreateInterceptor(MainDocumentToken());

  network::ResourceRequest request;
  request.url = kTestUrl;
  request.resource_type =
      static_cast<int>(blink::mojom::ResourceType::kMainFrame);
  request.method = "GET";

  MaybeCreateLoader(request);

  // A decision on whether the navigation should be intercepted shouldn't be
  // made until after the cookie copy process is completed.
  EXPECT_FALSE(was_intercepted(kTestUrl).has_value());

  task_environment()->FastForwardBy(base::Milliseconds(20));

  // Simulate the prefetch becoming not servable anymore.
  PrefetchRequestHandler another_request;
  switch (GetParam()) {
    case NotServableReason::kOnCompleteFailure:
      producer_handle.reset();
      pending_request.client->OnComplete(
          network::URLLoaderCompletionStatus(net::ERR_FAILED));
      break;

    case NotServableReason::kAnotherRequest:
      // Another request is created for the same PrefetchContainer while
      // prefetching is still ongoing.
      another_request = prefetch_container->CreateServingHandle()
                            .CreateRequestHandler()
                            .first;
      break;

    case NotServableReason::kAnotherRequestCompleted:
      // Another request is created for the same PrefetchContainer while
      // prefetching is still ongoing,
      another_request = prefetch_container->CreateServingHandle()
                            .CreateRequestHandler()
                            .first;

      // and, prefetch and the other request completed.
      {
        producer_handle.reset();
        pending_request.client->OnComplete(
            network::URLLoaderCompletionStatus(net::OK));

        std::unique_ptr<PrefetchTestURLLoaderClient> client =
            std::make_unique<PrefetchTestURLLoaderClient>();

        std::move(another_request)
            .Run(request, client->BindURLloaderAndGetReceiver(),
                 client->BindURLLoaderClientAndGetRemote());
        // Wait until the URLLoaderClient completion.
        task_environment()->RunUntilIdle();
        EXPECT_EQ(client->body_content(), "test body");
        client->DisconnectMojoPipes();
      }
      break;
  }

  task_environment()->RunUntilIdle();

  serving_handle.OnIsolatedCookieCopyCompleteForTesting();
  WaitForCallback(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());

  switch (GetParam()) {
    case NotServableReason::kOnCompleteFailure:
      EXPECT_FALSE(was_intercepted(kTestUrl).value());
      ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kFailure,
                            .failure = ToPreloadingFailureReason(
                                PrefetchStatus::kPrefetchFailedNetError),
                            .is_accurate = true},
                           kTestUrl);
      break;

    case NotServableReason::kAnotherRequest:
      EXPECT_FALSE(was_intercepted(kTestUrl).value());
      ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kSuccess,
                            .is_accurate = true},
                           kTestUrl);
      producer_handle.reset();
      pending_request.client->OnComplete(
          network::URLLoaderCompletionStatus(net::OK));
      task_environment()->RunUntilIdle();
      break;

    case NotServableReason::kAnotherRequestCompleted:
      // The first request doesn't become non-servable, because after the other
      // request is done, the body tee is clonable again.
      EXPECT_TRUE(was_intercepted(kTestUrl).value());
      ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kSuccess,
                            .is_accurate = true},
                           kTestUrl);
      break;
  }

  histogram_tester().ExpectUniqueTimeSample(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime",
      base::Milliseconds(20), 1);

  EXPECT_EQ(GetPrefetchService()->num_probes(), 0);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    PrefetchURLLoaderInterceptorBecomeNotServableTest,
    testing::Values(NotServableReason::kOnCompleteFailure,
                    NotServableReason::kAnotherRequest,
                    NotServableReason::kAnotherRequestCompleted));

TEST_F(PrefetchURLLoaderInterceptorTest, DISABLE_ASAN(HandleRedirects)) {
  const GURL kTestUrl("https://example.com");
  const GURL kRedirectUrl("https://redirect.com");

  EXPECT_CALL(*test_content_browser_client(),
              WillCreateURLLoaderFactory(
                  testing::NotNull(), main_rfh(),
                  main_rfh()->GetProcess()->GetDeprecatedID(),
                  ContentBrowserClient::URLLoaderFactoryType::kNavigation,
                  HasOpaqueFrameOrigin(), IsEmptyIsolationInfo(),
                  testing::Optional(navigation_request()->GetNavigationId()),
                  ukm::SourceIdObj::FromInt64(
                      navigation_request()->GetNextPageUkmSourceId()),
                  testing::_, testing::IsNull(), testing::NotNull(),
                  testing::IsNull(), testing::IsNull(), testing::IsNull(),
                  /*is_for_network_service=*/false))
      .Times(2);

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  MakeServableStreamingURLLoaderWithRedirectForTest(prefetch_container.get(),
                                                    kTestUrl, kRedirectUrl);

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoaderAndWait(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_TRUE(was_intercepted(kTestUrl).value());
  EXPECT_FALSE(was_intercepted(kRedirectUrl).has_value());

  base::RunLoop on_start_cookie_copy_run_loop;
  SetOnIsolatedCookieCopyStartForTesting(
      kTestUrl, kRedirectUrl, on_start_cookie_copy_run_loop.QuitClosure());

  MaybeCreateLoader(kRedirectUrl);
  on_start_cookie_copy_run_loop.Run();
  task_environment()->FastForwardBy(base::Milliseconds(20));
  auto serving_handle = prefetch_container->CreateServingHandle();
  serving_handle.AdvanceCurrentURLToServe();
  serving_handle.OnIsolatedCookieCopyCompleteForTesting();
  WaitForCallback(kRedirectUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_TRUE(was_intercepted(kTestUrl).value());
  EXPECT_TRUE(was_intercepted(kRedirectUrl).has_value());
  EXPECT_TRUE(was_intercepted(kRedirectUrl).value());

  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime", 2);
  histogram_tester().ExpectTimeBucketCount(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime", base::TimeDelta(),
      1);
  histogram_tester().ExpectTimeBucketCount(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime",
      base::Milliseconds(20), 1);

  EXPECT_EQ(GetPrefetchService()->num_probes(), 0);
  EXPECT_EQ(prefetch_container->GetPrefetchStatus(),
            PrefetchStatus::kPrefetchResponseUsed);
  ExpectCorrectUkmLogs(
      {.outcome = PreloadingTriggeringOutcome::kSuccess, .is_accurate = true},
      kTestUrl);
}

TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(HandleRedirectsWithSwitchInNetworkContext)) {
  const GURL kTestUrl("https://example.com");
  const GURL kRedirectUrl("https://redirect.com");

  EXPECT_CALL(*test_content_browser_client(),
              WillCreateURLLoaderFactory(
                  testing::NotNull(), main_rfh(),
                  main_rfh()->GetProcess()->GetDeprecatedID(),
                  ContentBrowserClient::URLLoaderFactoryType::kNavigation,
                  HasOpaqueFrameOrigin(), IsEmptyIsolationInfo(),
                  testing::Optional(navigation_request()->GetNavigationId()),
                  ukm::SourceIdObj::FromInt64(
                      navigation_request()->GetNextPageUkmSourceId()),
                  testing::_, testing::IsNull(), testing::NotNull(),
                  testing::IsNull(), testing::IsNull(), testing::IsNull(),
                  /*is_for_network_service=*/false))
      .Times(2);

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  MakeServableStreamingURLLoadersWithNetworkTransitionRedirectForTest(
      prefetch_container.get(), kTestUrl, kRedirectUrl);

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoaderAndWait(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_TRUE(was_intercepted(kTestUrl).value());
  EXPECT_FALSE(was_intercepted(kRedirectUrl).has_value());

  base::RunLoop on_start_cookie_copy_run_loop;
  SetOnIsolatedCookieCopyStartForTesting(
      kTestUrl, kRedirectUrl, on_start_cookie_copy_run_loop.QuitClosure());

  MaybeCreateLoader(kRedirectUrl);

  auto serving_handle = prefetch_container->CreateServingHandle();
  on_start_cookie_copy_run_loop.Run();
  task_environment()->FastForwardBy(base::Milliseconds(20));
  serving_handle.AdvanceCurrentURLToServe();
  serving_handle.OnIsolatedCookieCopyCompleteForTesting();
  WaitForCallback(kRedirectUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_TRUE(was_intercepted(kTestUrl).value());
  EXPECT_TRUE(was_intercepted(kRedirectUrl).has_value());
  EXPECT_TRUE(was_intercepted(kRedirectUrl).value());

  histogram_tester().ExpectTotalCount(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime", 2);
  histogram_tester().ExpectTimeBucketCount(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime", base::TimeDelta(),
      1);
  histogram_tester().ExpectTimeBucketCount(
      "PrefetchProxy.AfterClick.Mainframe.CookieWaitTime",
      base::Milliseconds(20), 1);

  EXPECT_EQ(GetPrefetchService()->num_probes(), 0);
  EXPECT_EQ(prefetch_container->GetPrefetchStatus(),
            PrefetchStatus::kPrefetchResponseUsed);
  ExpectCorrectUkmLogs(
      {.outcome = PreloadingTriggeringOutcome::kSuccess, .is_accurate = true},
      kTestUrl);
}

TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(HandleRedirectsWithCookieChange)) {
  IgnoreWillCreateURLLoaderFactoryForNavigation();

  const GURL kTestUrl("https://example.com");
  // The redirect URL should be cross-site to go through cookie-related checks.
  const GURL kRedirectUrl("https://redirect.com");

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  MakeServableStreamingURLLoaderWithRedirectForTest(prefetch_container.get(),
                                                    kTestUrl, kRedirectUrl);

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoaderAndWait(kTestUrl);

  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_TRUE(was_intercepted(kTestUrl).value());
  EXPECT_FALSE(was_intercepted(kRedirectUrl).has_value());

  // Update cookies for redirect URL. This should make the prefech unusable.
  ASSERT_TRUE(SetCookie(kRedirectUrl, "test-cookie"));

  MaybeCreateLoaderAndWait(kRedirectUrl);

  EXPECT_TRUE(was_intercepted(kRedirectUrl).has_value());
  EXPECT_FALSE(was_intercepted(kRedirectUrl).value());

  EXPECT_EQ(prefetch_container->GetPrefetchStatus(),
            PrefetchStatus::kPrefetchNotUsedCookiesChanged);
  ExpectCorrectUkmLogs({.outcome = PreloadingTriggeringOutcome::kFailure,
                        .failure = ToPreloadingFailureReason(
                            PrefetchStatus::kPrefetchNotUsedCookiesChanged),
                        .is_accurate = true,
                        .expect_ready_time = true},
                       kTestUrl);
}

// Regression test for crbug.com/327289525.
TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(ProbeFailsAfterPrefetchBecomesNotServable)) {
  const GURL kTestUrl("https://cross-site.example");

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/true, kTestUrl));

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  auto pending_request =
      MakeManuallyServableStreamingURLLoaderForTest(prefetch_container.get());

  // Start serving the response.
  mojo::ScopedDataPipeProducerHandle producer_handle;
  {
    mojo::ScopedDataPipeConsumerHandle consumer_handle;
    std::string content = "test body";
    CHECK_EQ(
        mojo::CreateDataPipe(content.size(), producer_handle, consumer_handle),
        MOJO_RESULT_OK);
    CHECK_EQ(MOJO_RESULT_OK,
             producer_handle->WriteAllData(base::as_byte_span(content)));
    pending_request.client->OnReceiveResponse(
        SuccessfulPrefetchResponseHeadForTesting(), std::move(consumer_handle),
        std::nullopt);
  }

  SimulateCookieCopyProcess(*prefetch_container);

  ASSERT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoader(kTestUrl);

  // A decision on whether the navigation should be intercepted shouldn't be
  // made until the origin probe is complete.
  EXPECT_FALSE(was_intercepted(kTestUrl).has_value());

  task_environment()->FastForwardBy(base::Milliseconds(20));

  // Simulate the prefetch completing with an error.
  producer_handle.reset();
  pending_request.client->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_FAILED));

  task_environment()->RunUntilIdle();
  // The prefetch is no longer servable, but the origin probe is still
  // running.
  ASSERT_EQ(prefetch_container->GetPrefetchStatus(),
            PrefetchStatus::kPrefetchFailedNetError);
  EXPECT_EQ(GetPrefetchService()->num_probes(), 1);

  // Finish the origin probe now.
  GetPrefetchService()->test_origin_prober()->FinishProbe(
      PrefetchProbeResult::kDNSProbeFailure);
  // Prefetch status should be unchanged.
  EXPECT_EQ(prefetch_container->GetPrefetchStatus(),
            PrefetchStatus::kPrefetchFailedNetError);

  WaitForCallback(kTestUrl);
  EXPECT_FALSE(was_intercepted(kTestUrl).value());
}

TEST_F(PrefetchURLLoaderInterceptorTest,
       DISABLE_ASAN(PrefetchFailsAfterProbeFails)) {
  const GURL kTestUrl("https://cross-site.example");

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/true, kTestUrl));

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/true,
                             blink::mojom::SpeculationEagerness::kImmediate));

  auto pending_request =
      MakeManuallyServableStreamingURLLoaderForTest(prefetch_container.get());

  // Start serving the response.
  mojo::ScopedDataPipeProducerHandle producer_handle;
  {
    mojo::ScopedDataPipeConsumerHandle consumer_handle;
    std::string content = "test body";
    CHECK_EQ(
        mojo::CreateDataPipe(content.size(), producer_handle, consumer_handle),
        MOJO_RESULT_OK);
    CHECK_EQ(MOJO_RESULT_OK,
             producer_handle->WriteAllData(base::as_byte_span(content)));
    pending_request.client->OnReceiveResponse(
        SuccessfulPrefetchResponseHeadForTesting(), std::move(consumer_handle),
        std::nullopt);
  }

  SimulateCookieCopyProcess(*prefetch_container);

  ASSERT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoader(kTestUrl);
  // Wait asynchronous `PrefetchMatchResolver::UnblockInternal()` call.
  task_environment()->RunUntilIdle();

  // A decision on whether the navigation should be intercepted shouldn't be
  // made until the origin probe is complete.
  EXPECT_FALSE(was_intercepted(kTestUrl).has_value());

  // Finish the origin probe now.
  GetPrefetchService()->test_origin_prober()->FinishProbe(
      PrefetchProbeResult::kDNSProbeFailure);
  EXPECT_EQ(prefetch_container->GetPrefetchStatus(),
            PrefetchStatus::kPrefetchNotUsedProbeFailed);

  // The decision to use the prefetch is now made and it won't be used because
  // the origin probe failed.
  WaitForCallback(kTestUrl);
  EXPECT_FALSE(was_intercepted(kTestUrl).value());

  task_environment()->FastForwardBy(base::Milliseconds(20));

  // Simulate the prefetch completing with an error.
  producer_handle.reset();
  pending_request.client->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_FAILED));
  task_environment()->RunUntilIdle();

  // The prefetch status should be unchanged.
  EXPECT_EQ(prefetch_container->GetPrefetchStatus(),
            PrefetchStatus::kPrefetchNotUsedProbeFailed);
}

struct ScopedQueuePriorityFeatures {
  explicit ScopedQueuePriorityFeatures(bool enable_navigation_response_queue) {
    if (enable_navigation_response_queue) {
      feature_list.InitWithFeaturesAndParameters(
          {{features::kNavigationNetworkResponseQueue, {}},
           {features::kPrefetchMatchResolverUnblockAsync,
            {{"unblock_async_policy", "AsyncBlocked"}}},
           {features::kPrefetchResponseOnNavigationResponseQueue, {}}},
          {});
    } else {
      feature_list.InitWithFeaturesAndParameters(
          {{features::kPrefetchMatchResolverUnblockAsync,
            {{"unblock_async_policy", "AsyncBlocked"}}}},
          {features::kPrefetchResponseOnNavigationResponseQueue});
    }
  }

  base::test::ScopedFeatureList feature_list;
};

class PrefetchURLLoaderInterceptorQueuePriorityTest
    : public ::testing::WithParamInterface<bool>,
      private ScopedQueuePriorityFeatures,
      public PrefetchURLLoaderInterceptorTestBase {
 public:
  PrefetchURLLoaderInterceptorQueuePriorityTest()
      : ScopedQueuePriorityFeatures(GetParam()) {}
};

// Verifies that for a navigation blocked on an in-flight prefetch, the
// prefetch response and `PrefetchMatchResolver`'s async unblock run ahead of
// an earlier default-priority UI task only when
// `kPrefetchResponseOnNavigationResponseQueue` is enabled.
TEST_P(PrefetchURLLoaderInterceptorQueuePriorityTest,
       DISABLE_ASAN(UnblockPreemptsDefaultQueueTask)) {
  const GURL kTestUrl("https://example.com");

  IgnoreWillCreateURLLoaderFactoryForNavigation();

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl, PrefetchType(PreloadingTriggerType::kSpeculationRule,
                             /*use_prefetch_proxy=*/false,
                             blink::mojom::SpeculationEagerness::kImmediate));

  auto pending_request =
      MakeManuallyServableStreamingURLLoaderForTest(prefetch_container.get());

  GetPrefetchService()->TakePrefetchOriginProber(
      std::make_unique<TestPrefetchOriginProber>(
          browser_context(), /*should_probe_origins_response=*/false, kTestUrl,
          PrefetchProbeResult::kNoProbing));

  CreateInterceptor(MainDocumentToken());
  MaybeCreateLoader(kTestUrl);
  EXPECT_FALSE(was_intercepted(kTestUrl).has_value());

  bool default_ui_task_ran = false;
  base::RunLoop default_ui_task_loop;
  GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(
                     [](bool* ran, base::OnceClosure quit) {
                       *ran = true;
                       std::move(quit).Run();
                     },
                     &default_ui_task_ran, default_ui_task_loop.QuitClosure()));

  mojo::ScopedDataPipeProducerHandle producer_handle;
  {
    mojo::ScopedDataPipeConsumerHandle consumer_handle;
    std::string content = "test body";
    CHECK_EQ(
        mojo::CreateDataPipe(content.size(), producer_handle, consumer_handle),
        MOJO_RESULT_OK);
    CHECK_EQ(MOJO_RESULT_OK,
             producer_handle->WriteAllData(base::as_byte_span(content)));
    pending_request.client->OnReceiveResponse(
        SuccessfulPrefetchResponseHeadForTesting(), std::move(consumer_handle),
        std::nullopt);
  }

  WaitForCallback(kTestUrl);
  EXPECT_TRUE(was_intercepted(kTestUrl).has_value());
  EXPECT_TRUE(was_intercepted(kTestUrl).value());
  EXPECT_EQ(!default_ui_task_ran, GetParam());

  default_ui_task_loop.Run();
  EXPECT_TRUE(default_ui_task_ran);

  producer_handle.reset();
  pending_request.client->OnComplete(
      network::URLLoaderCompletionStatus(net::OK));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return prefetch_container->GetLoadState() ==
           PrefetchContainer::LoadState::kCompleted;
  }));
}

INSTANTIATE_TEST_SUITE_P(,
                         PrefetchURLLoaderInterceptorQueuePriorityTest,
                         testing::Bool());

}  // namespace
}  // namespace content
