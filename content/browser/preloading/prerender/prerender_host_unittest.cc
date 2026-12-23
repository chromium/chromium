// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/prerender/prerender_host.h"

#include <memory>
#include <optional>
#include <string_view>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/strong_alias.h"
#include "build/build_config.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/browser/preloading/preload_activation_report_manager.h"
#include "content/browser/preloading/preload_pipeline_info_impl.h"
#include "content/browser/preloading/preloading.h"
#include "content/browser/preloading/prerender/prerender_attributes.h"
#include "content/browser/preloading/prerender/prerender_features.h"
#include "content/browser/preloading/prerender/prerender_final_status.h"
#include "content/browser/preloading/prerender/prerender_host_registry.h"
#include "content/browser/preloading/prerender/prerender_metrics.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/preload_pipeline_info.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/preloading_data.h"
#include "content/public/browser/prerender_handle.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/common/content_features.h"
#include "content/public/test/mock_web_contents_observer.h"
#include "content/public/test/preloading_test_util.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_navigation_ui_data.h"
#include "content/test/mock_commit_deferring_condition.h"
#include "content/test/navigation_simulator_impl.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_access_result.h"
#include "net/cookies/cookie_options.h"
#include "net/cookies/cookie_util.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_version.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/cpp/headers_matcher.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/loader/loader_constants.h"
#include "third_party/blink/public/mojom/speculation_rules/speculation_rules.mojom-shared.h"

namespace content {
namespace {

using ::testing::_;

using ExpectedReadyForActivationState =
    base::StrongAlias<class ExpectedReadyForActivationStateType, bool>;

// Finish a prerendering navigation that was already started with
// CreateAndStartHost().
void CommitPrerenderNavigation(
    PrerenderHost& host,
    ExpectedReadyForActivationState ready_for_activation =
        ExpectedReadyForActivationState(true),
    scoped_refptr<net::HttpResponseHeaders> headers = nullptr,
    base::RepeatingCallback<void(network::mojom::URLResponseHead&)>
        response_postprocess_hook = {}) {
  // Normally we could use EmbeddedTestServer to provide a response, but these
  // tests use RenderViewHostImplTestHarness so the load goes through a
  // TestNavigationURLLoader which we don't have access to in order to
  // complete. Use NavigationSimulator to finish the navigation.
  FrameTreeNode* ftn = FrameTreeNode::From(host.GetPrerenderedMainFrameHost());
  std::unique_ptr<NavigationSimulatorImpl> sim =
      NavigationSimulatorImpl::CreateFromPendingInFrame(ftn);
  sim->SetResponseHeaders(headers);
  if (response_postprocess_hook) {
    sim->set_response_postprocess_hook(std::move(response_postprocess_hook));
  }
  sim->Commit();
  EXPECT_EQ(host.is_ready_for_activation(), ready_for_activation.value());
}

scoped_refptr<net::HttpResponseHeaders> MakeActivationBeaconHeaders(
    std::string_view beacon_url = "/beacon") {
  return net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
      .AddHeader("on-prefetch-activation", beacon_url)
      .Build();
}

std::unique_ptr<NavigationSimulatorImpl> CreateActivation(
    const GURL& prerendering_url,
    WebContentsImpl& web_contents) {
  std::unique_ptr<NavigationSimulatorImpl> navigation =
      NavigationSimulatorImpl::CreateRendererInitiated(
          prerendering_url, web_contents.GetPrimaryMainFrame());
  navigation->SetReferrer(blink::mojom::Referrer::New(
      web_contents.GetPrimaryMainFrame()->GetLastCommittedURL(),
      network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin));
  return navigation;
}

class PrerenderHostTest : public RenderViewHostImplTestHarness {
 public:
  ~PrerenderHostTest() override = default;

  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    web_contents_delegate_ =
        std::make_unique<test::ScopedPrerenderWebContentsDelegate>(*contents());
    contents()->NavigateAndCommit(GURL("https://example.com"));
  }

  PrerenderAttributes GeneratePrerenderAttributes(const GURL& url) {
    return GeneratePrerenderAttributesWithPredicate(url,
                                                    /*url_match_predicate=*/{});
  }

  PrerenderAttributes GeneratePrerenderAttributesWithPredicate(
      const GURL& url,
      base::RepeatingCallback<bool(const GURL&,
                                   const std::optional<content::UrlMatchType>&)>
          url_match_predicate) {
    RenderFrameHostImpl* rfh = contents()->GetPrimaryMainFrame();
    return PrerenderAttributes(
        url, PreloadingTriggerType::kSpeculationRule,
        /*histogram_suffix=*/"", SpeculationRulesParams(), Referrer(),
        /*no_vary_search_hint=*/std::nullopt, rfh, contents()->GetWeakPtr(),
        ui::PAGE_TRANSITION_LINK,
        /*should_warm_up_compositor=*/false,
        /*should_prepare_paint_tree=*/false,
        blink::mojom::SpeculationAction::kPrerender,
        std::move(url_match_predicate),
        /*prerender_navigation_handle_callback=*/{},
        PreloadPipelineInfoImpl::Create(
            /*planned_max_preloading_type=*/PreloadingType::kPrerender),
        /*allow_reuse=*/false,
        /*form_submission=*/false);
  }

  PrerenderAttributes GenerateEmbedderPrerenderAttributes(const GURL& url,
                                                          bool allow_reuse) {
    return PrerenderAttributes(
        url, PreloadingTriggerType::kEmbedder, "EmbedderSuffix",
        /*speculation_rules_params=*/std::nullopt, Referrer(),
        /*no_vary_search_hint=*/std::nullopt,
        /*initiator_render_frame_host=*/nullptr, contents()->GetWeakPtr(),
        ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
        /*should_warm_up_compositor=*/false,
        /*should_prepare_paint_tree=*/false,
        blink::mojom::SpeculationAction::kPrerender,
        /*url_match_predicate=*/{},
        /*prerender_navigation_handle_callback=*/{},
        PreloadPipelineInfoImpl::Create(
            /*planned_max_preloading_type=*/PreloadingType::kPrerender),
        allow_reuse,
        /*form_submission=*/false);
  }

  void ExpectFinalStatus(PrerenderFinalStatus status) {
    // Check FinalStatus in UMA.
    histogram_tester_.ExpectUniqueSample(
        "Prerender.Experimental.PrerenderHostFinalStatus.SpeculationRule",
        status, 1);

    // Check all entries in UKM to make sure that the recorded FinalStatus is
    // equal to `status`. At least one entry should exist.
    bool final_status_entry_found = false;
    const auto entries = ukm_recorder_.GetEntriesByName(
        ukm::builders::PrerenderPageLoad::kEntryName);
    for (const ukm::mojom::UkmEntry* entry : entries) {
      if (ukm_recorder_.EntryHasMetric(
              entry, ukm::builders::PrerenderPageLoad::kFinalStatusName)) {
        final_status_entry_found = true;
        ukm_recorder_.ExpectEntryMetric(
            entry, ukm::builders::PrerenderPageLoad::kFinalStatusName,
            static_cast<int>(status));
      }
    }

    EXPECT_TRUE(final_status_entry_found);
  }

  PrerenderHostRegistry& registry() {
    return *contents()->GetPrerenderHostRegistry();
  }

 private:
  test::ScopedPrerenderFeatureList prerender_feature_list_;
  std::unique_ptr<test::ScopedPrerenderWebContentsDelegate>
      web_contents_delegate_;
  base::HistogramTester histogram_tester_;
  ukm::TestAutoSetUkmRecorder ukm_recorder_;
};

TEST_F(PrerenderHostTest, IsNoVarySearchHeaderSet) {
  // Start prerendering a page.
  const GURL kPrerenderingUrl("https://example.com/next");
  PrerenderHostId prerender_host_id =
      contents()->AddPrerender(kPrerenderingUrl);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  CommitPrerenderNavigation(
      *prerender_host, ExpectedReadyForActivationState(true),
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader("No-Vary-Search", "params=(\"a\")")
          .Build());
  EXPECT_TRUE(prerender_host->no_vary_search().has_value());
}

TEST_F(PrerenderHostTest, StoreRequestCookiesOnReadyToCommitNavigation) {
  base::test::ScopedFeatureList feature_list(
      features::kPrerenderActivationBeacon);

  const GURL kPrerenderingUrl("https://example.com/next");
  PrerenderHostId prerender_host_id =
      contents()->AddPrerender(kPrerenderingUrl);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  ASSERT_NE(prerender_host, nullptr);
  EXPECT_THAT(prerender_host->request_cookies_for_testing(),
              testing::IsEmpty());

  const net::cookie_util::ParsedRequestCookies kExpectedCookies = {
      {"cookie1", "value1"}, {"cookie2", "value2"}};
  CommitPrerenderNavigation(
      *prerender_host, ExpectedReadyForActivationState(true),
      MakeActivationBeaconHeaders(),
      base::BindLambdaForTesting(
          [&kExpectedCookies](network::mojom::URLResponseHead& response) {
            response.request_cookies = kExpectedCookies;
          }));

  EXPECT_EQ(prerender_host->request_cookies_for_testing(), kExpectedCookies);
}

TEST_F(PrerenderHostTest,
       SubsequentPrerenderNavigationDoesNotOverwriteRequestCookies) {
  base::test::ScopedFeatureList feature_list(
      features::kPrerenderActivationBeacon);

  const GURL kPrerenderingUrl("https://example.com/next");
  PrerenderHostId prerender_host_id =
      contents()->AddPrerender(kPrerenderingUrl);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  ASSERT_NE(prerender_host, nullptr);

  const net::cookie_util::ParsedRequestCookies kExpectedCookies = {
      {"cookie1", "value1"}, {"cookie2", "value2"}};
  CommitPrerenderNavigation(
      *prerender_host, ExpectedReadyForActivationState(true),
      MakeActivationBeaconHeaders(),
      base::BindLambdaForTesting(
          [&kExpectedCookies](network::mojom::URLResponseHead& response) {
            response.request_cookies = kExpectedCookies;
          }));

  const GURL kNextUrl("https://example.com/next2");
  std::unique_ptr<NavigationSimulatorImpl> next_sim =
      NavigationSimulatorImpl::CreateRendererInitiated(
          kNextUrl, prerender_host->GetPrerenderedMainFrameHost());
  next_sim->SetResponseHeaders(MakeActivationBeaconHeaders("/beacon2"));
  next_sim->set_response_postprocess_hook(
      base::BindLambdaForTesting([](network::mojom::URLResponseHead& response) {
        response.request_cookies = {{"cookie3", "value3"}};
      }));
  next_sim->ReadyToCommit();

  EXPECT_EQ(prerender_host->request_cookies_for_testing(), kExpectedCookies);
}

TEST_F(PrerenderHostTest, DoesNotStoreRequestCookiesWithoutBeaconHeader) {
  base::test::ScopedFeatureList feature_list(
      features::kPrerenderActivationBeacon);

  const GURL kUrl("https://example.com/no-beacon");
  PrerenderHostId host_id = contents()->AddPrerender(kUrl);
  PrerenderHost* prerender_host = registry().FindNonReservedHostById(host_id);
  ASSERT_NE(prerender_host, nullptr);

  CommitPrerenderNavigation(
      *prerender_host, ExpectedReadyForActivationState(true),
      /*headers=*/nullptr,
      base::BindLambdaForTesting([](network::mojom::URLResponseHead& response) {
        response.request_cookies = {{"session", "secret"}};
      }));

  EXPECT_THAT(prerender_host->request_cookies_for_testing(),
              testing::IsEmpty());
}

TEST_F(PrerenderHostTest,
       DoesNotStoreRequestCookiesWhenBeaconFeaturesDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({}, {features::kPrerenderActivationBeacon,
                                     features::kPrefetchActivationBeacon});

  const GURL kUrl("https://example.com/kill-switched");
  PrerenderHostId host_id = contents()->AddPrerender(kUrl);
  PrerenderHost* prerender_host = registry().FindNonReservedHostById(host_id);
  ASSERT_NE(prerender_host, nullptr);

  CommitPrerenderNavigation(
      *prerender_host, ExpectedReadyForActivationState(true),
      MakeActivationBeaconHeaders(),
      base::BindLambdaForTesting([](network::mojom::URLResponseHead& response) {
        response.was_in_prefetch_cache = true;
        response.request_cookies = {{"session", "secret"}};
      }));

  EXPECT_THAT(prerender_host->request_cookies_for_testing(),
              testing::IsEmpty());
}

TEST_F(
    PrerenderHostTest,
    DoesNotStoreRequestCookiesForDirectPrerenderWhenOnlyPrefetchBeaconEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kPrefetchActivationBeacon},
                                {features::kPrerenderActivationBeacon});

  const GURL kUrl("https://example.com/direct-disabled");
  PrerenderHostId host_id = contents()->AddPrerender(kUrl);
  PrerenderHost* prerender_host = registry().FindNonReservedHostById(host_id);
  ASSERT_NE(prerender_host, nullptr);

  CommitPrerenderNavigation(
      *prerender_host, ExpectedReadyForActivationState(true),
      MakeActivationBeaconHeaders(),
      base::BindLambdaForTesting([](network::mojom::URLResponseHead& response) {
        response.request_cookies = {{"session", "secret"}};
      }));

  EXPECT_THAT(prerender_host->request_cookies_for_testing(),
              testing::IsEmpty());
}

TEST_F(PrerenderHostTest,
       DoesNotStoreRequestCookiesWithCrossOriginBeaconHeader) {
  base::test::ScopedFeatureList feature_list(
      features::kPrerenderActivationBeacon);

  const GURL kUrl("https://example.com/cross-origin-beacon");
  PrerenderHostId host_id = contents()->AddPrerender(kUrl);
  PrerenderHost* prerender_host = registry().FindNonReservedHostById(host_id);
  ASSERT_NE(prerender_host, nullptr);

  CommitPrerenderNavigation(
      *prerender_host, ExpectedReadyForActivationState(true),
      MakeActivationBeaconHeaders("https://cross-origin.example/beacon"),
      base::BindLambdaForTesting([](network::mojom::URLResponseHead& response) {
        response.request_cookies = {{"session", "secret"}};
      }));

  EXPECT_THAT(prerender_host->request_cookies_for_testing(),
              testing::IsEmpty());
}

TEST_F(PrerenderHostTest, StoreRequestCookiesForPrefetchBeaconFallback) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kPrefetchActivationBeacon},
                                {features::kPrerenderActivationBeacon});

  const net::cookie_util::ParsedRequestCookies kExpectedCookies = {
      {"session", "secret"}};
  const GURL kUrl("https://example.com/prefetch-fallback");
  PrerenderHostId host_id = contents()->AddPrerender(kUrl);
  PrerenderHost* prerender_host = registry().FindNonReservedHostById(host_id);
  ASSERT_NE(prerender_host, nullptr);

  CommitPrerenderNavigation(
      *prerender_host, ExpectedReadyForActivationState(true),
      MakeActivationBeaconHeaders(),
      base::BindLambdaForTesting(
          [&kExpectedCookies](network::mojom::URLResponseHead& response) {
            response.navigation_delivery_type =
                network::mojom::NavigationDeliveryType::kNavigationalPrefetch;
            response.request_cookies = kExpectedCookies;
          }));

  EXPECT_EQ(prerender_host->request_cookies_for_testing(), kExpectedCookies);
}

TEST_F(PrerenderHostTest,
       FallbackBeaconAttachesInitialCookiesAfterSameDocumentNavigation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kPrefetchActivationBeacon},
                                {features::kPrerenderActivationBeacon});

  network::TestURLLoaderFactory test_url_loader_factory;
  auto* manager = PreloadActivationReportManager::GetOrCreateForBrowserContext(
      contents()->GetBrowserContext());
  manager->SetURLLoaderFactoryForTesting(
      test_url_loader_factory.GetSafeWeakWrapper());

  const GURL kPrerenderingUrl("https://example.com/initial");
  const GURL kSameDocUrl("https://example.com/initial#fragment");
  const GURL kInitialBeaconUrl("https://example.com/beacon1");

  auto cookie = net::CanonicalCookie::CreateForTesting(
      kPrerenderingUrl, "initial_cookie=live; Path=/initial", base::Time::Now(),
      net::CookieSourceType::kOther);
  ASSERT_TRUE(cookie);
  base::test::TestFuture<net::CookieAccessResult> set_cookie_future;
  contents()
      ->GetBrowserContext()
      ->GetDefaultStoragePartition()
      ->GetCookieManagerForBrowserProcess()
      ->SetCanonicalCookie(*cookie, kPrerenderingUrl,
                           net::CookieOptions::MakeAllInclusive(),
                           set_cookie_future.GetCallback());
  ASSERT_TRUE(set_cookie_future.Get().status.IsInclude());

  PrerenderHostId prerender_host_id =
      contents()->AddPrerender(kPrerenderingUrl);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  ASSERT_NE(prerender_host, nullptr);

  FrameTreeNode* ftn =
      FrameTreeNode::From(prerender_host->GetPrerenderedMainFrameHost());
  std::unique_ptr<NavigationSimulatorImpl> initial_sim =
      NavigationSimulatorImpl::CreateFromPendingInFrame(ftn);
  initial_sim->SetResponseHeaders(
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader("on-prefetch-activation", "/beacon1")
          .Build());
  initial_sim->set_response_postprocess_hook(
      base::BindLambdaForTesting([](network::mojom::URLResponseHead& response) {
        response.was_in_prefetch_cache = true;
        response.request_cookies = {{"initial_cookie", "1"}};
      }));
  initial_sim->Commit();
  EXPECT_EQ(prerender_host->GetInitialNavigationId(),
            prerender_host->GetPrerenderedMainFrameHost()->GetNavigationId());

  FrameNavigationEntry* root_fne =
      ftn->frame_tree().controller().GetLastCommittedEntry()->GetFrameEntry(
          ftn);
  auto params = mojom::DidCommitProvisionalLoadParams::New();
  params->did_create_new_entry = false;
  params->url = kSameDocUrl;
  params->origin = url::Origin::Create(kSameDocUrl);
  params->referrer = blink::mojom::Referrer::New();
  params->transition = ui::PAGE_TRANSITION_LINK;
  params->should_update_history = true;
  params->method = "GET";
  params->post_id = -1;
  params->item_sequence_number = root_fne->item_sequence_number();
  params->document_sequence_number = root_fne->document_sequence_number();
  params->page_state = blink::PageState::CreateForTestingWithSequenceNumbers(
      kSameDocUrl, params->item_sequence_number,
      params->document_sequence_number);
  static_cast<TestRenderFrameHost*>(
      prerender_host->GetPrerenderedMainFrameHost())
      ->SendDidCommitSameDocumentNavigation(
          std::move(params),
          blink::mojom::SameDocumentNavigationType::kFragment,
          /*should_replace_current_entry=*/true);
  EXPECT_EQ(
      prerender_host->GetPrerenderedMainFrameHost()->GetLastCommittedURL(),
      kSameDocUrl);
  EXPECT_EQ(prerender_host->GetInitialNavigationId(),
            prerender_host->GetPrerenderedMainFrameHost()->GetNavigationId());

  test::PrerenderHostObserver prerender_host_observer(*contents(),
                                                      prerender_host_id);
  CreateActivation(kPrerenderingUrl, *contents())->Commit();
  prerender_host_observer.WaitForDestroyed();
  EXPECT_TRUE(prerender_host_observer.was_activated());
  ExpectFinalStatus(PrerenderFinalStatus::kActivated);

  test_url_loader_factory.WaitForRequest(kInitialBeaconUrl);
  ASSERT_EQ(test_url_loader_factory.NumPending(), 1);
  const network::ResourceRequest& beacon_request =
      test_url_loader_factory.GetPendingRequest(0)->request;
  EXPECT_EQ(beacon_request.url, kInitialBeaconUrl);
  EXPECT_EQ(beacon_request.headers.GetHeader(net::HttpRequestHeaders::kCookie),
            "initial_cookie=live");
}

TEST_F(PrerenderHostTest,
       FallbackBeaconDoesNotAttachInitialCookiesAfterInPrerenderNavigation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kPrefetchActivationBeacon},
                                {features::kPrerenderActivationBeacon});

  network::TestURLLoaderFactory test_url_loader_factory;
  auto* manager = PreloadActivationReportManager::GetOrCreateForBrowserContext(
      contents()->GetBrowserContext());
  manager->SetURLLoaderFactoryForTesting(
      test_url_loader_factory.GetSafeWeakWrapper());

  const GURL kPrerenderingUrl("https://example.com/initial");
  const GURL kNextUrl("https://example.com/next");
  const GURL kNextBeaconUrl("https://example.com/beacon2");

  // Seed `initial_cookie` in the cookie store so omitting the Cookie header
  // below proves the initial preload's cookies were not forwarded rather than
  // passing trivially on an empty jar.
  auto cookie = net::CanonicalCookie::CreateForTesting(
      kPrerenderingUrl, "initial_cookie=live; Path=/", base::Time::Now(),
      net::CookieSourceType::kOther);
  ASSERT_TRUE(cookie);
  base::test::TestFuture<net::CookieAccessResult> set_cookie_future;
  contents()
      ->GetBrowserContext()
      ->GetDefaultStoragePartition()
      ->GetCookieManagerForBrowserProcess()
      ->SetCanonicalCookie(*cookie, kPrerenderingUrl,
                           net::CookieOptions::MakeAllInclusive(),
                           set_cookie_future.GetCallback());
  ASSERT_TRUE(set_cookie_future.Get().status.IsInclude());

  PrerenderHostId prerender_host_id =
      contents()->AddPrerender(kPrerenderingUrl);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  ASSERT_NE(prerender_host, nullptr);

  FrameTreeNode* ftn =
      FrameTreeNode::From(prerender_host->GetPrerenderedMainFrameHost());
  std::unique_ptr<NavigationSimulatorImpl> initial_sim =
      NavigationSimulatorImpl::CreateFromPendingInFrame(ftn);
  initial_sim->SetResponseHeaders(
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader("on-prefetch-activation", "/beacon1")
          .Build());
  initial_sim->set_response_postprocess_hook(
      base::BindLambdaForTesting([](network::mojom::URLResponseHead& response) {
        response.was_in_prefetch_cache = true;
        response.request_cookies = {{"initial_cookie", "1"}};
      }));
  initial_sim->Commit();
  EXPECT_TRUE(prerender_host->is_ready_for_activation());
  EXPECT_EQ(prerender_host->GetInitialNavigationId(),
            prerender_host->GetPrerenderedMainFrameHost()->GetNavigationId());

  // Navigate the prerendered main frame to `kNextUrl` (also marked prefetched)
  // before activation. `initial_cookie=1` must not be attached to
  // `kNextBeaconUrl`.
  std::unique_ptr<NavigationSimulatorImpl> next_sim =
      NavigationSimulatorImpl::CreateRendererInitiated(
          kNextUrl, prerender_host->GetPrerenderedMainFrameHost());
  next_sim->SetHasUserGesture(false);
  next_sim->set_should_replace_current_entry(true);
  next_sim->SetResponseHeaders(
      net::HttpResponseHeaders::Builder(net::HttpVersion(1, 1), "200 OK")
          .AddHeader("on-prefetch-activation", "/beacon2")
          .Build());
  next_sim->set_response_postprocess_hook(
      base::BindLambdaForTesting([](network::mojom::URLResponseHead& response) {
        response.was_in_prefetch_cache = true;
      }));
  next_sim->Commit();
  EXPECT_TRUE(prerender_host->is_ready_for_activation());
  EXPECT_NE(prerender_host->GetInitialNavigationId(),
            prerender_host->GetPrerenderedMainFrameHost()->GetNavigationId());

  test::PrerenderHostObserver prerender_host_observer(*contents(),
                                                      prerender_host_id);
  CreateActivation(kPrerenderingUrl, *contents())->Commit();
  prerender_host_observer.WaitForDestroyed();
  EXPECT_TRUE(prerender_host_observer.was_activated());
  EXPECT_EQ(contents()->GetPrimaryMainFrame()->GetLastCommittedURL(), kNextUrl);
  ExpectFinalStatus(PrerenderFinalStatus::kActivated);

  ASSERT_EQ(test_url_loader_factory.NumPending(), 1);
  const network::ResourceRequest& beacon_request =
      test_url_loader_factory.GetPendingRequest(0)->request;
  EXPECT_EQ(beacon_request.url, kNextBeaconUrl);
  EXPECT_FALSE(
      beacon_request.headers.HasHeader(net::HttpRequestHeaders::kCookie));
}

TEST_F(PrerenderHostTest, Activate) {
  // Start prerendering a page.
  const GURL kPrerenderingUrl("https://example.com/next");
  PrerenderHostId prerender_host_id =
      contents()->AddPrerender(kPrerenderingUrl);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  CommitPrerenderNavigation(*prerender_host);

  // Perform a navigation in the primary frame tree which activates the
  // prerendered page.
  contents()->ActivatePrerenderedPage(kPrerenderingUrl);
  ExpectFinalStatus(PrerenderFinalStatus::kActivated);
}

TEST_F(PrerenderHostTest, DontActivate) {
  // Start the prerendering navigation, but don't activate it.
  const GURL kPrerenderingUrl("https://example.com/next");
  const PrerenderHostId prerender_host_id =
      contents()->AddPrerender(kPrerenderingUrl);
  registry().CancelHost(prerender_host_id, PrerenderFinalStatus::kDestroyed);
  ExpectFinalStatus(PrerenderFinalStatus::kDestroyed);
}

// Tests that cross-site main frame navigations in a prerendered page cannot
// occur even if they start after the prerendered page has been reserved for
// activation.
TEST_F(PrerenderHostTest, MainFrameNavigationForReservedHost) {
  // Start prerendering a page.
  const GURL kPrerenderingUrl("https://example.com/next");
  RenderFrameHostImpl* prerender_rfh =
      contents()->AddPrerenderAndCommitNavigation(kPrerenderingUrl);
  FrameTreeNode* ftn = prerender_rfh->frame_tree_node();
  EXPECT_FALSE(ftn->HasNavigation());

  test::PrerenderHostObserver prerender_host_observer(*contents(),
                                                      kPrerenderingUrl);

  // Now navigate the primary page to the prerendered URL so that we activate
  // the prerender. Use a CommitDeferringCondition to pause activation
  // before it completes.
  std::unique_ptr<NavigationSimulatorImpl> navigation;

  {
    MockCommitDeferringConditionInstaller installer(
        kPrerenderingUrl, CommitDeferringCondition::Result::kDefer);
    // Start trying to activate the prerendered page.
    navigation = CreateActivation(kPrerenderingUrl, *contents());
    navigation->Start();

    // Wait for the condition to pause the activation.
    installer.WaitUntilInstalled();
    installer.condition().WaitUntilInvoked();

    // The request should be deferred by the condition.
    NavigationRequest* navigation_request =
        static_cast<NavigationRequest*>(navigation->GetNavigationHandle());
    EXPECT_TRUE(
        navigation_request->IsCommitDeferringConditionDeferredForTesting());

    // The primary page should still be the original page.
    EXPECT_EQ(contents()->GetLastCommittedURL(), "https://example.com/");

    const GURL kBadUrl("https://example2.test/");
    TestNavigationManager tno(contents(), kBadUrl);

    // Start a cross-site navigation in the prerendered page. It should be
    // cancelled.
    auto navigation_2 = NavigationSimulatorImpl::CreateRendererInitiated(
        kBadUrl, prerender_rfh);
    navigation_2->Start();
    EXPECT_EQ(NavigationThrottle::CANCEL,
              navigation_2->GetLastThrottleCheckResult());
    ASSERT_TRUE(tno.WaitForNavigationFinished());
    EXPECT_FALSE(tno.was_committed());

    // The cross-site navigation cancels the activation.
    installer.condition().CallResumeClosure();
    prerender_host_observer.WaitForDestroyed();
    EXPECT_FALSE(prerender_host_observer.was_activated());
    EXPECT_EQ(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);
    ExpectFinalStatus(
        PrerenderFinalStatus::kCrossSiteNavigationInMainFrameNavigation);
  }

  // The activation falls back to regular navigation.
  navigation->Commit();
  EXPECT_EQ(contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
            kPrerenderingUrl);
}

// Tests that an activation can successfully commit after the prerendering page
// has updated its PageState.
TEST_F(PrerenderHostTest, ActivationAfterPageStateUpdate) {
  // Start prerendering a page.
  const GURL kPrerenderingUrl("https://example.com/next");
  const PrerenderHostId prerender_host_id = registry().CreateAndStartHost(
      GeneratePrerenderAttributes(kPrerenderingUrl));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  CommitPrerenderNavigation(*prerender_host);

  auto* prerender_root_ftn =
      FrameTreeNode::GloballyFindByID(prerender_host->frame_tree_node_id());
  RenderFrameHostImpl* prerender_rfh =
      prerender_host->GetPrerenderedMainFrameHost();
  NavigationEntryImpl* prerender_nav_entry =
      prerender_root_ftn->frame_tree().controller().GetLastCommittedEntry();
  FrameNavigationEntry* prerender_root_fne =
      prerender_nav_entry->GetFrameEntry(prerender_root_ftn);

  auto page_state = blink::PageState::CreateForTestingWithSequenceNumbers(
      GURL("about:blank"), prerender_root_fne->item_sequence_number(),
      prerender_root_fne->document_sequence_number());

  // Update PageState for prerender RFH, causing it to become different from
  // the one stored in RFH's last commit params.
  static_cast<mojom::FrameHost*>(prerender_rfh)->UpdateState(page_state);

  // Perform a navigation in the primary frame tree which activates the
  // prerendered page. The main expectation is that this navigation commits
  // successfully and doesn't hit any CHECKs.
  contents()->ActivatePrerenderedPage(kPrerenderingUrl);
  ExpectFinalStatus(PrerenderFinalStatus::kActivated);

  // Ensure that the the page_state was preserved.
  EXPECT_EQ(contents()->GetPrimaryMainFrame(), prerender_rfh);
  NavigationEntryImpl* activated_nav_entry =
      contents()->GetController().GetLastCommittedEntry();
  EXPECT_EQ(page_state,
            activated_nav_entry
                ->GetFrameEntry(contents()->GetPrimaryFrameTree().root())
                ->page_state());
}

// Test that WebContentsObserver::LoadProgressChanged is not invoked when the
// page gets loaded while prerendering but is invoked on prerender activation.
// Check that in case the load is incomplete with load progress
// `kPartialLoadProgress`, we would see
// LoadProgressChanged(kPartialLoadProgress) called on activation.
TEST_F(PrerenderHostTest, LoadProgressChangedInvokedOnActivation) {
  contents()->set_minimum_delay_between_loading_updates_for_testing(
      base::Milliseconds(0));

  // Initialize a MockWebContentsObserver and ensure that LoadProgressChanged is
  // not invoked while prerendering.
  testing::NiceMock<MockWebContentsObserver> observer(contents());
  testing::InSequence s;
  EXPECT_CALL(observer, LoadProgressChanged(testing::_)).Times(0);

  // Start prerendering a page and commit prerender navigation.
  const GURL kPrerenderingUrl("https://example.com/next");
  constexpr double kPartialLoadProgress = 0.7;
  RenderFrameHostImpl* prerender_rfh =
      contents()->AddPrerenderAndCommitNavigation(kPrerenderingUrl);
  FrameTreeNode* ftn = prerender_rfh->frame_tree_node();
  EXPECT_FALSE(ftn->HasNavigation());

  // Verify and clear all expectations on the mock observer before setting new
  // ones.
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Activate the prerendered page. This should result in invoking
  // LoadProgressChanged for the following cases:
  {
    // 1) During DidStartLoading LoadProgressChanged is invoked with
    // kInitialLoadProgress value.
    EXPECT_CALL(observer, LoadProgressChanged(blink::kInitialLoadProgress));

    // Verify that DidFinishNavigation is invoked before final load progress
    // notification.
    EXPECT_CALL(observer, DidFinishNavigation(testing::_));

    // 2) After DidCommitNavigationInternal on activation with
    // LoadProgressChanged is invoked with kPartialLoadProgress value.
    EXPECT_CALL(observer, LoadProgressChanged(kPartialLoadProgress));

    // 3) During DidStopLoading LoadProgressChanged is invoked with
    // kFinalLoadProgress.
    EXPECT_CALL(observer, LoadProgressChanged(blink::kFinalLoadProgress));
  }

  // Set load_progress value to kPartialLoadProgress in prerendering state,
  // this should result in invoking LoadProgressChanged(kPartialLoadProgress) on
  // activation.
  prerender_rfh->GetPage().set_load_progress(kPartialLoadProgress);

  // Perform a navigation in the primary frame tree which activates the
  // prerendered page.
  contents()->ActivatePrerenderedPage(kPrerenderingUrl);
  ExpectFinalStatus(PrerenderFinalStatus::kActivated);
}

TEST_F(PrerenderHostTest, DontCancelPrerenderWhenTriggerGetsHidden) {
  const GURL kPrerenderingUrl = GURL("https://example.com/empty.html");
  const PrerenderHostId prerender_host_id = registry().CreateAndStartHost(
      GeneratePrerenderAttributes(kPrerenderingUrl));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  ASSERT_NE(prerender_host, nullptr);
  CommitPrerenderNavigation(*prerender_host);

  // Changing the visibility state to HIDDEN will not stop prerendering.
  contents()->WasHidden();

  // Activation from the foreground page should succeed.
  contents()->WasShown();
  contents()->ActivatePrerenderedPage(kPrerenderingUrl);
  ExpectFinalStatus(PrerenderFinalStatus::kActivated);
}

TEST_F(PrerenderHostTest, CancelActivationFromHiddenPage) {
  const GURL kPrerenderingUrl = GURL("https://example.com/empty.html");
  const PrerenderHostId prerender_host_id = registry().CreateAndStartHost(
      GeneratePrerenderAttributes(kPrerenderingUrl));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  ASSERT_NE(prerender_host, nullptr);
  CommitPrerenderNavigation(*prerender_host);

  // Changing the visibility state to HIDDEN will not stop prerendering.
  contents()->WasHidden();

  // Activation from the background page should fail.
  test::PrerenderHostObserver prerender_host_observer(*contents(),
                                                      prerender_host_id);
  std::unique_ptr<NavigationSimulatorImpl> navigation =
      NavigationSimulatorImpl::CreateRendererInitiated(
          kPrerenderingUrl, contents()->GetPrimaryMainFrame());
  navigation->SetReferrer(blink::mojom::Referrer::New(
      contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
      network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin));
  navigation->Commit();
  prerender_host_observer.WaitForDestroyed();

  EXPECT_FALSE(prerender_host_observer.was_activated());
  ExpectFinalStatus(PrerenderFinalStatus::kActivatedInBackground);
}

TEST_F(PrerenderHostTest, DontCancelPrerenderWhenTriggerGetsVisible) {
  const GURL kPrerenderingUrl = GURL("https://example.com/empty.html");
  const PrerenderHostId prerender_host_id = registry().CreateAndStartHost(
      GeneratePrerenderAttributes(kPrerenderingUrl));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  ASSERT_NE(prerender_host, nullptr);
  CommitPrerenderNavigation(*prerender_host);

  // Changing the visibility state to VISIBLE will not stop prerendering.
  contents()->WasShown();
  contents()->ActivatePrerenderedPage(kPrerenderingUrl);
  ExpectFinalStatus(PrerenderFinalStatus::kActivated);
}

// Skip this test on Android as it doesn't support the OCCLUDED state.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(PrerenderHostTest, DontCancelPrerenderWhenTriggerGetsOcculded) {
  const GURL kPrerenderingUrl = GURL("https://example.com/empty.html");
  const PrerenderHostId prerender_host_id = registry().CreateAndStartHost(
      GeneratePrerenderAttributes(kPrerenderingUrl));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  ASSERT_NE(prerender_host, nullptr);
  CommitPrerenderNavigation(*prerender_host);

  // Changing the visibility state to OCCLUDED will not stop prerendering.
  contents()->WasOccluded();
  contents()->ActivatePrerenderedPage(kPrerenderingUrl);
  ExpectFinalStatus(PrerenderFinalStatus::kActivated);
}
#endif

TEST_F(PrerenderHostTest, UrlMatchPredicate) {
  const GURL kPrerenderingUrl = GURL("https://example.com/empty.html");
  base::RepeatingCallback callback = base::BindRepeating(
      [](const GURL&, const std::optional<content::UrlMatchType>&) {
        return true;
      });
  const PrerenderHostId prerender_host_id = registry().CreateAndStartHost(
      GeneratePrerenderAttributesWithPredicate(kPrerenderingUrl, callback));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  ASSERT_NE(prerender_host, nullptr);
  const GURL kActivatedUrl = GURL("https://example.com/empty.html?activate");
  ASSERT_NE(kActivatedUrl, kPrerenderingUrl);
  EXPECT_TRUE(prerender_host->IsUrlMatch(kActivatedUrl));
  // Even if the predicate always returns true, a cross-origin url shouldn't be
  // able to activate a prerendered page.
  EXPECT_FALSE(
      prerender_host->IsUrlMatch(GURL("https://example2.com/empty.html")));
}

// Regression test for https://crbug.com/1366046: This test will crash if
// PrerenderHost is set to "ready_for_activation" after getting canceled.
TEST_F(PrerenderHostTest, CanceledPrerenderCannotBeReadyForActivation) {
  const GURL kPrerenderingUrl = GURL("https://example.com/empty.html");

  auto* preloading_data = PreloadingData::GetOrCreateForWebContents(contents());

  // Create new PreloadingAttempt and pass all the values corresponding to
  // this prerendering attempt.
  PreloadingURLMatchCallback same_url_matcher =
      PreloadingData::GetSameURLMatcher(kPrerenderingUrl);
  PreloadingAttempt* preloading_attempt = preloading_data->AddPreloadingAttempt(
      content_preloading_predictor::kSpeculationRules,
      PreloadingType::kPrerender, std::move(same_url_matcher),
      contents()->GetPrimaryMainFrame()->GetPageUkmSourceId());

  const PrerenderHostId prerender_host_id = registry().CreateAndStartHost(
      GeneratePrerenderAttributes(kPrerenderingUrl), preloading_attempt);
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  ASSERT_NE(prerender_host, nullptr);

  // Registry keeps alive through this test, so it is safe to capture the
  // reference to `registry`.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(base::BindLambdaForTesting([&]() {
        registry().CancelHost(prerender_host_id,
                              PrerenderFinalStatus::kTriggerDestroyed);
      })));

  // For some reasons triggers want to set the failure reason by themselves,
  // this would happen together with cancelling prerender.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &PreloadingAttempt::SetFailureReason,
          base::Unretained(preloading_attempt),
          static_cast<PreloadingFailureReason>(
              static_cast<int>(PrerenderFinalStatus::kTriggerDestroyed) +
              static_cast<int>(PreloadingFailureReason::
                                   kPreloadingFailureReasonCommonEnd))));

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        CommitPrerenderNavigation(*prerender_host,
                                  ExpectedReadyForActivationState(false));
        run_loop.Quit();
      }));

  // Wait for the completion of CommitPrerenderNavigation() above.
  run_loop.Run();

  EXPECT_EQ(test::PreloadingAttemptAccessor(preloading_attempt)
                .GetTriggeringOutcome(),
            PreloadingTriggeringOutcome::kFailure);
}

// Verifies `StartPrerendering` populates upfront `NavigationUIData`.
//
// This is the prerender counterpart to
// `NavigationControllerTest.MainFrameNavigationUIDataPopulatedBeforeDidStartNavigation`
// (placed in `PrerenderHostTest` for its `ScopedPrerenderWebContentsDelegate`
// setup).
//
// Scenario:
//
// - Trigger embedder prerendering via `WebContents::StartPrerendering()` with a
//   `TestNavigationUIData` carrying `precursor_data`.
// - Inspect the initial prerender `NavigationHandle` via
//   `prerender_navigation_handle_callback` and verify `GetNavigationUIData()`
//   has `precursor_data` and has already run `PopulateFromNavigationHandle()`.
TEST_F(PrerenderHostTest, StartPrerenderingPopulatesUpfrontNavigationUIData) {
  const GURL kPrerenderingUrl("https://example.com/prerender_ui_data");
  const int kPrecursorData = 91;
  bool callback_invoked = false;
  std::optional<int> observed_precursor_data;
  std::optional<int64_t> observed_populated_navigation_id;
  std::optional<int64_t> expected_navigation_id;

  std::unique_ptr<PrerenderHandle> prerender_handle =
      contents()->StartPrerendering(
          kPrerenderingUrl, PreloadingTriggerType::kEmbedder,
          "EmbedderSuffixForTest",
          /*additional_headers=*/net::HttpRequestHeaders(),
          /*no_vary_search_hint=*/std::nullopt,
          ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                    ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
          /*should_warm_up_compositor=*/false,
          /*should_prepare_paint_tree=*/false,
          PreloadingHoldbackStatus::kUnspecified,
          PreloadPipelineInfo::Create(
              /*planned_max_preloading_type=*/PreloadingType::kPrerender),
          /*preloading_attempt=*/nullptr,
          /*url_match_predicate=*/{},
          /*prerender_navigation_handle_callback=*/
          base::BindLambdaForTesting([&](NavigationHandle& navigation_handle) {
            callback_invoked = true;
            expected_navigation_id = navigation_handle.GetNavigationId();
            auto* ui_data = static_cast<TestNavigationUIData*>(
                navigation_handle.GetNavigationUIData());
            if (ui_data) {
              observed_precursor_data = ui_data->precursor_data();
              observed_populated_navigation_id =
                  ui_data->populated_navigation_id();
            }
          }),
          /*allow_reuse=*/false,
          /*navigation_ui_data=*/
          std::make_unique<TestNavigationUIData>(kPrecursorData));

  ASSERT_TRUE(prerender_handle);
  EXPECT_TRUE(callback_invoked);
  EXPECT_EQ(kPrecursorData, observed_precursor_data);
  EXPECT_EQ(expected_navigation_id, observed_populated_navigation_id);
}

// Regression test for https://crbug.com/537548152: overlapping cross-document
// main-frame navigations in a prerendered page cancel the prerender with
// kUnexpectedMainFrameNavigation rather than crashing on
// CHECK(!is_ready_for_activation_).
TEST_F(PrerenderHostTest, OverlappingMainFrameNavigationCancelsPrerender) {
  const GURL kPrerenderingUrl("https://example.com/next");
  const GURL kNav1Url("https://example.com/nav1");
  const GURL kNav2Url("https://example.com/nav2");

  RenderFrameHostImpl* prerender_rfh =
      contents()->AddPrerenderAndCommitNavigation(kPrerenderingUrl);
  ASSERT_NE(prerender_rfh, nullptr);
  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  ASSERT_NE(prerender_host, nullptr);
  EXPECT_TRUE(prerender_host->is_ready_for_activation());

  test::PrerenderHostObserver prerender_host_observer(*contents(),
                                                      kPrerenderingUrl);

  // Start a first post-commit navigation N1 and advance it to ReadyToCommit
  // (moving N1 out of FrameTreeNode::navigation_request_ into the pending
  // commit RFH).
  auto nav1 =
      NavigationSimulatorImpl::CreateRendererInitiated(kNav1Url, prerender_rfh);
  nav1->ReadyToCommit();
  EXPECT_FALSE(prerender_host->is_ready_for_activation());

  // Start a second cross-document main-frame navigation N2 before N1 commits.
  // This should immediately cancel the prerender and abort N2 in
  // PrerenderNavigationThrottle.
  auto nav2 =
      NavigationSimulatorImpl::CreateRendererInitiated(kNav2Url, prerender_rfh);
  nav2->Start();
  EXPECT_EQ(NavigationThrottle::CANCEL, nav2->GetLastThrottleCheckResult());

  prerender_host_observer.WaitForDestroyed();
  EXPECT_FALSE(prerender_host_observer.was_activated());
  EXPECT_EQ(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);
  ExpectFinalStatus(PrerenderFinalStatus::kUnexpectedMainFrameNavigation);
}

// Verifies that if a reusable PrerenderHost's FrameTree is transferred into a
// new PrerenderHost that sits in `pending_prerenders_` before
// StartPrerendering() runs, a main-frame navigation from the prior document
// immediately cancels the queued host rather than hijacking
// `initial_navigation_id_` or `is_ready_for_activation_`.
TEST_F(PrerenderHostTest,
       NavigationBeforeStartPrerenderingOnQueuedReusedHostCancelsPrerender) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kPrerender2ReuseHost},
                                {features::kPrerender2ScopedHostReuse});

  const GURL kFirstSpecRuleUrl("https://example.com/first");
  const GURL kReusablePrewarmUrl("https://example.com/prewarm");
  const GURL kQueuedSpecRuleUrl("https://example.com/second");
  const GURL kRogueUrl("https://example.com/rogue");

  // Start a first speculation-rule prerender and leave it running so
  // subsequent speculation-rule prerenders are queued in `pending_prerenders_`.
  const PrerenderHostId first_host_id = registry().CreateAndStartHost(
      GeneratePrerenderAttributes(kFirstSpecRuleUrl));
  ASSERT_TRUE(first_host_id);

  // Create and commit a reusable embedder prewarm host on the same site.
  const PrerenderHostId prewarm_host_id = registry().CreateAndStartHost(
      GenerateEmbedderPrerenderAttributes(kReusablePrewarmUrl,
                                          /*allow_reuse=*/true));
  ASSERT_TRUE(prewarm_host_id);
  PrerenderHost* prewarm_host =
      registry().FindNonReservedHostById(prewarm_host_id);
  ASSERT_NE(prewarm_host, nullptr);
  CommitPrerenderNavigation(*prewarm_host);
  RenderFrameHostImpl* reused_rfh = prewarm_host->GetPrerenderedMainFrameHost();
  ASSERT_NE(reused_rfh, nullptr);

  // Queue a second speculation-rule prerender, which reuses `prewarm_host`'s
  // FrameTree while remaining in `pending_prerenders_` (StartPrerendering() not
  // yet called).
  const PrerenderHostId queued_host_id = registry().CreateAndStartHost(
      GeneratePrerenderAttributes(kQueuedSpecRuleUrl));
  ASSERT_TRUE(queued_host_id);
  PrerenderHost* queued_host =
      registry().FindHostByUrlForTesting(kQueuedSpecRuleUrl);
  ASSERT_NE(queued_host, nullptr);
  EXPECT_EQ(queued_host->GetInitialNavigationId(), std::nullopt);
  test::PrerenderHostObserver queued_host_observer(*contents(),
                                                   kQueuedSpecRuleUrl);

  // A main-frame navigation initiated by the prior document before
  // StartPrerendering() must cancel `queued_host` immediately.
  auto rogue_nav =
      NavigationSimulatorImpl::CreateRendererInitiated(kRogueUrl, reused_rfh);
  rogue_nav->Start();
  EXPECT_EQ(NavigationThrottle::CANCEL,
            rogue_nav->GetLastThrottleCheckResult());

  queued_host_observer.WaitForDestroyed();
  EXPECT_FALSE(queued_host_observer.was_activated());
  EXPECT_EQ(registry().FindHostByUrlForTesting(kQueuedSpecRuleUrl), nullptr);
  ExpectFinalStatus(PrerenderFinalStatus::kUnexpectedMainFrameNavigation);

  registry().CancelHost(first_host_id, PrerenderFinalStatus::kTriggerDestroyed);
}

// With kPrerender2ScopedHostReuse, a page-controlled speculation-rule prerender
// must not take over a reusable embedder host on the same site.
TEST_F(PrerenderHostTest, ScopedHostReuse_SpeculationRuleDoesNotReuseHost) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kPrerender2ReuseHost, features::kPrerender2ScopedHostReuse},
      {});

  const PrerenderHostId reusable_host_id =
      registry().CreateAndStartHost(GenerateEmbedderPrerenderAttributes(
          GURL("https://example.com/prewarm"), /*allow_reuse=*/true));
  ASSERT_TRUE(reusable_host_id);

  const GURL kSpecRuleUrl("https://example.com/next");
  ASSERT_TRUE(
      registry().CreateAndStartHost(GeneratePrerenderAttributes(kSpecRuleUrl)));
  PrerenderHost* spec_rule_host =
      registry().FindHostByUrlForTesting(kSpecRuleUrl);
  ASSERT_NE(spec_rule_host, nullptr);
  EXPECT_FALSE(spec_rule_host->host_reused());
  EXPECT_NE(registry().FindNonReservedHostById(reusable_host_id), nullptr);
}

// With kPrerender2ScopedHostReuse, an embedder prerender reuses a reusable host
// only when it is same-origin, not merely same-site, even if a same-site
// cross-origin reusable host was created earlier.
TEST_F(PrerenderHostTest, ScopedHostReuse_EmbedderReuseRequiresSameOrigin) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kPrerender2ReuseHost, features::kPrerender2ScopedHostReuse},
      {});

  const PrerenderHostId cross_origin_reusable_host_id =
      registry().CreateAndStartHost(GenerateEmbedderPrerenderAttributes(
          GURL("https://sub.example.com/prewarm"), /*allow_reuse=*/true));
  ASSERT_TRUE(cross_origin_reusable_host_id);

  // Same-site but cross-origin: not reused.
  const PrerenderHostId same_origin_reusable_host_id =
      registry().CreateAndStartHost(GenerateEmbedderPrerenderAttributes(
          GURL("https://example.com/prewarm"), /*allow_reuse=*/true));
  ASSERT_TRUE(same_origin_reusable_host_id);
  PrerenderHost* same_origin_reusable_host =
      registry().FindNonReservedHostById(same_origin_reusable_host_id);
  ASSERT_NE(same_origin_reusable_host, nullptr);
  EXPECT_FALSE(same_origin_reusable_host->host_reused());
  EXPECT_NE(registry().FindNonReservedHostById(cross_origin_reusable_host_id),
            nullptr);

  // Same-origin: reused, skipping the earlier cross-origin reusable host.
  const PrerenderHostId new_host_id =
      registry().CreateAndStartHost(GenerateEmbedderPrerenderAttributes(
          GURL("https://example.com/next"), /*allow_reuse=*/false));
  ASSERT_TRUE(new_host_id);
  PrerenderHost* new_host = registry().FindNonReservedHostById(new_host_id);
  ASSERT_NE(new_host, nullptr);
  EXPECT_TRUE(new_host->host_reused());
  EXPECT_EQ(registry().FindNonReservedHostById(same_origin_reusable_host_id),
            nullptr);
  EXPECT_NE(registry().FindNonReservedHostById(cross_origin_reusable_host_id),
            nullptr);
}

// Verifies the defense-in-depth check in PrerenderHost::DidFinishNavigation: if
// DidFinishNavigation receives a committed main-frame navigation that does not
// match `expected_main_frame_navigation_id_` (when `is_ready_for_activation_`
// is already true), it cancels the prerender with
// kUnexpectedMainFrameNavigation rather than hitting
// CHECK(!is_ready_for_activation_).
TEST_F(PrerenderHostTest, UnexpectedDidFinishNavigationCancelsPrerender) {
  const GURL kPrerenderingUrl("https://example.com/next");
  const GURL kNavUrl("https://example.com/nav1");

  RenderFrameHostImpl* prerender_rfh =
      contents()->AddPrerenderAndCommitNavigation(kPrerenderingUrl);
  ASSERT_NE(prerender_rfh, nullptr);
  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  ASSERT_NE(prerender_host, nullptr);
  EXPECT_TRUE(prerender_host->is_ready_for_activation());

  test::PrerenderHostObserver prerender_host_observer(*contents(),
                                                      kPrerenderingUrl);

  // `observer` is registered after `PrerenderHostRegistry`, so its
  // DidFinishNavigation runs right after the expected DidFinishNavigation has
  // already cleared `expected_main_frame_navigation_id_` and set
  // `is_ready_for_activation_ = true`. Delivering an unexpected extra
  // DidFinishNavigation at that point exercises the fallback guard.
  testing::NiceMock<MockWebContentsObserver> observer(contents());
  EXPECT_CALL(observer, DidFinishNavigation(_))
      .WillOnce([&](NavigationHandle* handle) {
        ASSERT_EQ(handle->GetURL(), kNavUrl);
        EXPECT_TRUE(prerender_host->is_ready_for_activation());
        prerender_host->DidFinishNavigation(handle);
      });

  auto nav =
      NavigationSimulatorImpl::CreateRendererInitiated(kNavUrl, prerender_rfh);
  nav->SetHasUserGesture(false);
  nav->set_should_replace_current_entry(true);
  nav->Commit();

  prerender_host_observer.WaitForDestroyed();
  EXPECT_FALSE(prerender_host_observer.was_activated());
  EXPECT_EQ(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);
  ExpectFinalStatus(PrerenderFinalStatus::kUnexpectedMainFrameNavigation);
}

TEST(AreHttpRequestHeadersCompatible, IgnoreRTT) {
  PrerenderCancellationReason reason = PrerenderCancellationReason(
      PrerenderFinalStatus::kActivationNavigationParameterMismatch);
  const std::string prerender_headers = "rtt: 1 \r\n downlink: 3";
  const std::string potential_activation_headers = "rtt: 2 \r\n downlink: 4";
  EXPECT_TRUE(PrerenderHost::AreHttpRequestHeadersCompatible(
      potential_activation_headers,
#if BUILDFLAG(IS_ANDROID)
      /*potential_activation_additional_headers=*/"",
#endif  // BUILDFLAG(IS_ANDROID)
      prerender_headers, PreloadingTriggerType::kSpeculationRule,
      /*histogram_suffix=*/"", /*allow_x_header_mismatch=*/false, reason));
}

TEST(AreHttpRequestHeadersCompatible, IgnoreECT) {
  PrerenderCancellationReason reason = PrerenderCancellationReason(
      PrerenderFinalStatus::kActivationNavigationParameterMismatch);
  const std::string prerender_headers = "ect: 4g";
  const std::string potential_activation_headers = "ect: 3g";
  EXPECT_TRUE(PrerenderHost::AreHttpRequestHeadersCompatible(
      potential_activation_headers,
#if BUILDFLAG(IS_ANDROID)
      /*potential_activation_additional_headers=*/"",
#endif  // BUILDFLAG(IS_ANDROID)
      prerender_headers, PreloadingTriggerType::kSpeculationRule,
      /*histogram_suffix=*/"", /*allow_x_header_mismatch=*/false, reason));
}

TEST(AreHttpRequestHeadersCompatible, XHeaders) {
  PrerenderCancellationReason reason = PrerenderCancellationReason(
      PrerenderFinalStatus::kActivationNavigationParameterMismatch);
  const std::string prerender_headers = "x-hello: 1";
  const std::string potential_activation_headers = "X-world: 2";

  EXPECT_FALSE(PrerenderHost::AreHttpRequestHeadersCompatible(
      potential_activation_headers,
#if BUILDFLAG(IS_ANDROID)
      /*potential_activation_additional_headers=*/"",
#endif  // BUILDFLAG(IS_ANDROID)
      prerender_headers, PreloadingTriggerType::kSpeculationRule,
      /*histogram_suffix=*/"", /*allow_x_header_mismatch=*/false, reason));

  EXPECT_TRUE(PrerenderHost::AreHttpRequestHeadersCompatible(
      potential_activation_headers,
#if BUILDFLAG(IS_ANDROID)
      /*potential_activation_additional_headers=*/"",
#endif  // BUILDFLAG(IS_ANDROID)
      prerender_headers, PreloadingTriggerType::kSpeculationRule,
      /*histogram_suffix=*/"", /*allow_x_header_mismatch=*/true, reason));
}

TEST(AreHttpRequestHeadersCompatible, IgnoreXGeo) {
  PrerenderCancellationReason reason = PrerenderCancellationReason(
      PrerenderFinalStatus::kActivationNavigationParameterMismatch);
  const std::string prerender_headers = "X-Geo: latitude=10";
  const std::string potential_activation_headers = "X-Geo: latitude=20";

  // Should ignore X-Geo mismatch when trigger type is kEmbedder.
  EXPECT_TRUE(PrerenderHost::AreHttpRequestHeadersCompatible(
      potential_activation_headers,
#if BUILDFLAG(IS_ANDROID)
      /*potential_activation_additional_headers=*/"",
#endif  // BUILDFLAG(IS_ANDROID)
      prerender_headers, PreloadingTriggerType::kEmbedder,
      /*embedder_histogram_suffix=*/"", /*allow_x_header_mismatch=*/false,
      reason));
}

}  // namespace
}  // namespace content
