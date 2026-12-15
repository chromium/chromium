// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/prefetch/prefetch_container.h"

#include <algorithm>
#include <optional>
#include <string>

#include "base/byte_size.h"
#include "base/metrics/field_trial.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/variations/net/variations_http_headers.h"
#include "components/variations/variations_associated_data.h"
#include "components/variations/variations_client.h"
#include "components/variations/variations_ids_provider.h"
#include "content/browser/preloading/prefetch/pre_prefetch_container.h"
#include "content/browser/preloading/prefetch/prefetch_document_manager.h"
#include "content/browser/preloading/prefetch/prefetch_features.h"
#include "content/browser/preloading/prefetch/prefetch_match_resolver.h"
#include "content/browser/preloading/prefetch/prefetch_probe_result.h"
#include "content/browser/preloading/prefetch/prefetch_request.h"
#include "content/browser/preloading/prefetch/prefetch_resource_request_utils.h"
#include "content/browser/preloading/prefetch/prefetch_servable_state.h"
#include "content/browser/preloading/prefetch/prefetch_serving_handle.h"
#include "content/browser/preloading/prefetch/prefetch_status.h"
#include "content/browser/preloading/prefetch/prefetch_test_util_internal.h"
#include "content/browser/preloading/prefetch/prefetch_type.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/preload_pipeline_info.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/string_data_source.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/cpp/loading_params.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/global_privacy_control/global_privacy_control_util.h"
#include "third_party/blink/public/common/loader/loader_constants.h"
#include "third_party/blink/public/common/navigation/preloading_headers.h"
#include "third_party/blink/public/common/renderer_preferences/renderer_preferences.h"

namespace content {

class PrefetchContainerTestBase : public PrefetchingMetricsTestBase,
                                  public WithPrefetchRearchParam {
 public:
  explicit PrefetchContainerTestBase(PrefetchRearchParam param)
      : WithPrefetchRearchParam(param) {}

  void SetUp() override {
    PrefetchingMetricsTestBase::SetUp();
    InitRearchFeatures();
  }

  void TearDown() override {
    scoped_feature_list_.Reset();
    PrefetchingMetricsTestBase::TearDown();
  }

  struct SpeculationRulesPrefetchContainerOptions {
    blink::mojom::SpeculationEagerness eagerness;
    SpeculationRulesTags speculation_rules_tags;
    base::WeakPtr<PrefetchDocumentManager> prefetch_document_manager;
    blink::DocumentToken document_token;
  };

  std::unique_ptr<PrefetchContainer> CreateSpeculationRulesPrefetchContainer(
      const GURL& prefetch_url,
      SpeculationRulesPrefetchContainerOptions options = {}) {
    return PrefetchContainer::CreateForTesting(
        CreateSpeculationRulesPrefetchRequest(prefetch_url, options));
  }
  std::unique_ptr<const PrefetchRequest> CreateSpeculationRulesPrefetchRequest(
      const GURL& prefetch_url,
      SpeculationRulesPrefetchContainerOptions options = {}) {
    return PrefetchRequest::CreateRendererInitiated(
        *main_rfhi(), options.document_token, prefetch_url,
        PrefetchType(PreloadingTriggerType::kSpeculationRule,
                     /*use_prefetch_proxy=*/true, options.eagerness),
        blink::mojom::Referrer(),
        std::make_optional(std::move(options.speculation_rules_tags)),
        /*no_vary_search_hint=*/std::nullopt, /*priority=*/std::nullopt,
        options.prefetch_document_manager,
        PreloadPipelineInfo::Create(
            /*planned_max_preloading_type=*/PreloadingType::kPrefetch));
  }

  std::unique_ptr<PrefetchContainer> CreateEmbedderPrefetchContainer(
      const GURL& prefetch_url,
      const std::optional<url::Origin> referring_origin = std::nullopt,
      bool use_prefetch_proxy = true) {
    return PrefetchContainer::CreateForTesting(CreateEmbedderPrefetchRequest(
        prefetch_url, referring_origin, use_prefetch_proxy));
  }
  std::unique_ptr<const PrefetchRequest> CreateEmbedderPrefetchRequest(
      const GURL& prefetch_url,
      const std::optional<url::Origin> referring_origin = std::nullopt,
      bool use_prefetch_proxy = true) {
    return PrefetchRequest::CreateBrowserInitiated(
        *web_contents(), prefetch_url,
        PrefetchType(PreloadingTriggerType::kEmbedder, use_prefetch_proxy),
        test::kPreloadingEmbedderHistogramSuffixForTesting,
        blink::mojom::Referrer(), std::move(referring_origin),
        /*no_vary_search_hint=*/std::nullopt, /*priority=*/std::nullopt,
        PreloadPipelineInfo::Create(
            /*planned_max_preloading_type=*/PreloadingType::kPrefetch),
        /*attempt=*/nullptr);
  }

  std::unique_ptr<PrefetchContainer>
  CreateEmbedderPrefetchContainerFromPrePrefetch(const GURL& prefetch_url) {
    mojo::PendingRemote<network::mojom::URLLoaderFactory> pending_remote;
    std::ignore = pending_remote.InitWithNewPipeAndPassReceiver();

    base::test::TestFuture<std::unique_ptr<PrePrefetchContainer>> future;
    base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()})
        ->PostTaskAndReplyWithResult(
            FROM_HERE,
            base::BindOnce(
                [](PrefetchContainerTestBase* test_fixture, const GURL& url,
                   mojo::PendingRemote<network::mojom::URLLoaderFactory>
                       factory) {
                  auto prefetch_request = PrefetchRequest::
                      CreateBrowserInitiatedWithoutWebContentsOffTheMainThread(
                          test_fixture->browser_context()->GetWeakPtr(), url,
                          PrefetchType(PreloadingTriggerType::kEmbedder,
                                       /*use_prefetch_proxy=*/false),
                          test::kPreloadingEmbedderHistogramSuffixForTesting,
                          blink::mojom::Referrer(),
                          /*javascript_enabled=*/true,
                          /*referring_origin=*/std::nullopt,
                          /*no_vary_search_hint=*/std::nullopt,
                          /*priority=*/std::nullopt);
                  network::HttpRequestHeadersUpdateParams
                      pre_prefetch_headers_cache_entry;
                  return PrePrefetchContainer::CreateAndStartForTesting(
                      std::move(prefetch_request), std::move(factory),
                      pre_prefetch_headers_cache_entry,
                      /*non_ui_thread_update_headers_callbacks=*/{});
                },
                base::Unretained(this), prefetch_url,
                std::move(pending_remote)),
            future.GetCallback());

    auto pre_prefetch_container = future.Take();

    std::unique_ptr<const PrefetchRequest> prefetch_request =
        pre_prefetch_container->TakePrefetchRequestOnUIThread();

    return PrefetchContainer::CreateForTesting(
        std::move(prefetch_request), std::move(pre_prefetch_container));
  }

  std::unique_ptr<const PrefetchRequest> CreateBrowserContextPrefetchRequest(
      const GURL& prefetch_url,
      const net::HttpRequestHeaders& additional_headers = {},
      bool should_append_variations_header = true,
      const std::optional<url::Origin>& referring_origin = std::nullopt) {
    return PrefetchRequest::CreateBrowserInitiatedWithoutWebContents(
        browser_context(), prefetch_url,
        PrefetchType(PreloadingTriggerType::kEmbedder,
                     /*use_prefetch_proxy=*/false),
        test::kPreloadingEmbedderHistogramSuffixForTesting,
        blink::mojom::Referrer(),
        /*javascript_enabled=*/true, referring_origin,
        /*no_vary_search_hint=*/std::nullopt,
        /*priority=*/PrefetchPriority::kHighest,
        PreloadPipelineInfo::Create(
            /*planned_max_preloading_type=*/content::PreloadingType::kPrefetch),
        /*attempt=*/nullptr, additional_headers,
        /*request_status_listener=*/nullptr, base::Minutes(10),
        should_append_variations_header,
        /*should_disable_block_until_head_timeout=*/false,
        /*should_bypass_http_cache=*/false);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class PrefetchContainerTest
    : public PrefetchContainerTestBase,
      public ::testing::WithParamInterface<PrefetchRearchParam> {
 public:
  PrefetchContainerTest() : PrefetchContainerTestBase(GetParam()) {}
};

namespace {

class FakeVariationsClient : public variations::VariationsClient {
 public:
  explicit FakeVariationsClient(bool is_off_the_record)
      : is_off_the_record_(is_off_the_record) {}

  bool IsOffTheRecord() const override { return is_off_the_record_; }

  variations::mojom::VariationsHeadersPtr GetVariationsHeaders()
      const override {
    return nullptr;
  }

 private:
  const bool is_off_the_record_;
};

class TestBrowserContextWithVariationsClient : public TestBrowserContext {
 public:
  explicit TestBrowserContextWithVariationsClient(bool is_off_the_record)
      : variations_client_(is_off_the_record) {
    set_is_off_the_record(is_off_the_record);
  }

  variations::VariationsClient* GetVariationsClient() override {
    return &variations_client_;
  }

 private:
  FakeVariationsClient variations_client_;
};

}  // namespace

class PrefetchContainerXClientDataHeaderTest
    : public PrefetchContainerTestBase,
      // bool: In incognito or not.
      public ::testing::WithParamInterface<
          std::tuple<PrefetchRearchParam, bool>> {
 public:
  PrefetchContainerXClientDataHeaderTest()
      : PrefetchContainerTestBase(std::get<0>(GetParam())) {}

  void TearDown() override {
    variations::test::ClearAllVariationIDs();
    PrefetchContainerTestBase::TearDown();
  }

 protected:
  bool IsIncognito() const { return std::get<1>(GetParam()); }
  std::unique_ptr<BrowserContext> CreateBrowserContext() override {
    return std::make_unique<TestBrowserContextWithVariationsClient>(
        IsIncognito());
  }
};

TEST_P(PrefetchContainerXClientDataHeaderTest,
       AddHeaderForEligibleUrlOnlyWhenNotInIncognito) {
  const GURL kTestEligibleUrl = GURL("https://google.com");

  variations::VariationsIdsProvider::GetInstance()->ForceVariationIdsForTesting(
      {"1"}, {"2"});

  auto request = MakeInitialResourceRequestForPrefetch(
      *CreateSpeculationRulesPrefetchRequest(kTestEligibleUrl),
      /*is_decoy=*/false);

  // Don't add the header when in incognito mode.
  EXPECT_EQ(
      request->cors_exempt_headers.HasHeader(variations::kClientDataHeader),
      !IsIncognito());
}

TEST_P(PrefetchContainerXClientDataHeaderTest,
       NeverAddHeaderForNonEligibleUrl) {
  const GURL kTestNonEligibleUrl = GURL("https://non-eligible.com");

  variations::VariationsIdsProvider::GetInstance()->ForceVariationIdsForTesting(
      {"1"}, {"2"});

  auto request = MakeInitialResourceRequestForPrefetch(
      *CreateSpeculationRulesPrefetchRequest(kTestNonEligibleUrl),
      /*is_decoy=*/false);
  // Don't ever add the header.
  EXPECT_FALSE(
      request->cors_exempt_headers.HasHeader(variations::kClientDataHeader));
}

TEST_P(PrefetchContainerXClientDataHeaderTest,
       NeverAddHeaderOnRedirectFromNonEligibleToEligibleUrl) {
  const GURL kTestNonEligibleUrl = GURL("https://non-eligible.com");
  const GURL kTestEligibleUrl = GURL("https://google.com");

  auto prefetch_container =
      CreateSpeculationRulesPrefetchContainer(kTestNonEligibleUrl);
  variations::VariationsIdsProvider::GetInstance()->ForceVariationIdsForTesting(
      {"1"}, {"2"});

  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();
  auto* request = prefetch_container->GetResourceRequest();
  // Don't ever add the header.
  EXPECT_FALSE(
      request->cors_exempt_headers.HasHeader(variations::kClientDataHeader));

  prefetch_container->SimulatePrefetchRedirectedForTest(kTestEligibleUrl);
  EXPECT_FALSE(
      request->cors_exempt_headers.HasHeader(variations::kClientDataHeader));
}

TEST_P(PrefetchContainerXClientDataHeaderTest,
       NeverAddHeaderForNonEligibleRedirectUrl) {
  const GURL kTestNonEligibleUrl1 = GURL("https://non-eligible1.com");
  const GURL kTestNonEligibleUrl2 = GURL("https://non-eligible2.com");

  auto prefetch_container =
      CreateSpeculationRulesPrefetchContainer(kTestNonEligibleUrl1);
  variations::VariationsIdsProvider::GetInstance()->ForceVariationIdsForTesting(
      {"1"}, {"2"});

  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();
  auto* request = prefetch_container->GetResourceRequest();
  // Don't ever add the header.
  EXPECT_FALSE(
      request->cors_exempt_headers.HasHeader(variations::kClientDataHeader));

  prefetch_container->SimulatePrefetchRedirectedForTest(kTestNonEligibleUrl2);
  EXPECT_FALSE(
      request->cors_exempt_headers.HasHeader(variations::kClientDataHeader));
}

TEST_P(PrefetchContainerXClientDataHeaderTest,
       NeverAddHeaderIfBrowserContextSettingIsOff) {
  const GURL kTestEligibleUrl = GURL("https://google.com");
  net::HttpRequestHeaders additional_headers;
  additional_headers.SetHeader(variations::kClientDataHeader,
                               "test_client_data");

  variations::VariationsIdsProvider::GetInstance()->ForceVariationIdsForTesting(
      {"1"}, {"2"});

  auto request = MakeInitialResourceRequestForPrefetch(
      *CreateBrowserContextPrefetchRequest(
          kTestEligibleUrl, additional_headers,
          /*should_append_variations_header=*/false),
      /*is_decoy=*/false);

  EXPECT_TRUE(request->headers.HasHeader(variations::kClientDataHeader));
  // It should be treated as non-trusted.
  EXPECT_FALSE(
      request->cors_exempt_headers.HasHeader(variations::kClientDataHeader));
  // Make sure it doesn't get overridden.
  EXPECT_EQ(request->headers.GetHeader(variations::kClientDataHeader).value(),
            "test_client_data");
}

TEST_P(PrefetchContainerXClientDataHeaderTest,
       StripHeaderOnRedirectFromEligibleToNonEligibleUrl) {
  const GURL kTestEligibleUrl = GURL("https://google.com");
  const GURL kTestNonEligibleUrl = GURL("https://non-eligible.com");

  auto prefetch_container =
      CreateSpeculationRulesPrefetchContainer(kTestEligibleUrl);
  variations::VariationsIdsProvider::GetInstance()->ForceVariationIdsForTesting(
      {"1"}, {"2"});

  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();
  auto* request = prefetch_container->GetResourceRequest();
  EXPECT_EQ(
      request->cors_exempt_headers.HasHeader(variations::kClientDataHeader),
      !IsIncognito());

  prefetch_container->SimulatePrefetchRedirectedForTest(kTestNonEligibleUrl);
  EXPECT_FALSE(
      request->cors_exempt_headers.HasHeader(variations::kClientDataHeader));
  EXPECT_FALSE(request->headers.HasHeader(variations::kClientDataHeader));
}

TEST_P(PrefetchContainerXClientDataHeaderTest,
       RendererInitiatedFromNonGoogleUsesNonFirstPartyContext) {
  const GURL kTestEligibleUrl = GURL("https://google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://other.com/referrer"));

  variations::AssociateGoogleVariationIDForTesting(
      variations::GOOGLE_WEB_PROPERTIES_FIRST_PARTY, "FirstPartyPrefetchTrial",
      "Group", 3300001);
  if (auto* trial = base::FieldTrialList::CreateFieldTrial(
          "FirstPartyPrefetchTrial", "Group")) {
    trial->Activate();
  }
  variations::VariationsIdsProvider::GetInstance()->ForceVariationIdsForTesting(
      {"1"}, {"2"});

  const std::optional<std::string> first_party_header =
      variations::GetVariationsHeaderValueToAppend(
          kTestEligibleUrl, variations::InIncognito::kNo,
          variations::SignedIn::kNo, /*is_first_party_context=*/true);
  const std::optional<std::string> non_first_party_header =
      variations::GetVariationsHeaderValueToAppend(
          kTestEligibleUrl, variations::InIncognito::kNo,
          variations::SignedIn::kNo, /*is_first_party_context=*/false);
  ASSERT_NE(first_party_header, non_first_party_header);

  auto request = MakeInitialResourceRequestForPrefetch(
      *CreateSpeculationRulesPrefetchRequest(kTestEligibleUrl),
      /*is_decoy=*/false);

  if (IsIncognito()) {
    EXPECT_FALSE(
        request->cors_exempt_headers.HasHeader(variations::kClientDataHeader));
  } else {
    EXPECT_EQ(
        request->cors_exempt_headers.GetHeader(variations::kClientDataHeader),
        non_first_party_header);
  }
}

TEST_P(PrefetchContainerTest, NeverAddHeaderWhenVariationsClientIsNull) {
  const GURL kTestEligibleUrl = GURL("https://google.com");
  variations::VariationsIdsProvider::GetInstance()->ForceVariationIdsForTesting(
      {"1"}, {"2"});

  auto prefetch_request = CreateBrowserContextPrefetchRequest(kTestEligibleUrl);
  auto request = MakeInitialResourceRequestForPrefetch(*prefetch_request,
                                                       /*is_decoy=*/false);
  EXPECT_FALSE(
      request->cors_exempt_headers.HasHeader(variations::kClientDataHeader));
}

INSTANTIATE_TEST_SUITE_P(
    PrefetchContainerXClientDataTests,
    PrefetchContainerXClientDataHeaderTest,
    testing::Combine(testing::ValuesIn(PrefetchRearchParam::Params()),
                     ::testing::Bool()));

TEST_P(PrefetchContainerTest, CreatePrefetchContainer) {
  blink::DocumentToken document_token;
  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      GURL("https://test.com"),
      {.eagerness = blink::mojom::SpeculationEagerness::kImmediate,
       .speculation_rules_tags = SpeculationRulesTags({"example"}),
       .document_token = document_token});

  ASSERT_TRUE(prefetch_container->request().GetRendererInitiatorInfo());
  EXPECT_EQ(prefetch_container->request()
                .GetRendererInitiatorInfo()
                ->GetRenderFrameHostId(),
            main_rfh()->GetGlobalId());
  EXPECT_EQ(prefetch_container->GetURL(), GURL("https://test.com"));
  EXPECT_EQ(prefetch_container->request().prefetch_type(),
            PrefetchType(PreloadingTriggerType::kSpeculationRule,
                         /*use_prefetch_proxy=*/true,
                         blink::mojom::SpeculationEagerness::kImmediate));
  EXPECT_EQ(prefetch_container->key(),
            PrefetchKey(document_token, GURL("https://test.com")));
  EXPECT_FALSE(prefetch_container->GetNonRedirectHead());

  prefetch_container->SimulatePrefetchEligibleForTest();
  // `IsIsolatedNetworkContextRequiredForCurrentPrefetch()` should be called
  // after passing eligibility check, which adds a redirect hop.
  EXPECT_TRUE(
      prefetch_container->IsIsolatedNetworkContextRequiredForCurrentPrefetch());
}

TEST_P(PrefetchContainerTest, CreatePrefetchContainer_Embedder) {
  auto prefetch_container = CreateEmbedderPrefetchContainer(
      GURL("https://test.com"), /*referring_origin=*/std::nullopt,
      /*use_prefetch_proxy=*/false);

  ASSERT_FALSE(prefetch_container->request().GetRendererInitiatorInfo());
  EXPECT_EQ(prefetch_container->GetURL(), GURL("https://test.com"));
  EXPECT_EQ(prefetch_container->request().prefetch_type(),
            PrefetchType(PreloadingTriggerType::kEmbedder,
                         /*use_prefetch_proxy=*/false));
  EXPECT_EQ(prefetch_container->key(),
            PrefetchKey(std::nullopt, GURL("https://test.com")));
  EXPECT_FALSE(prefetch_container->GetNonRedirectHead());
  // Embedder-initiated prefetch shouldn't include any tag.
  EXPECT_FALSE(prefetch_container->request().speculation_rules_tags());

  prefetch_container->SimulatePrefetchEligibleForTest();
  EXPECT_FALSE(
      prefetch_container->IsIsolatedNetworkContextRequiredForCurrentPrefetch());
}

// Test that Prefetch from PrePrefetch can be created successfully.
TEST_P(PrefetchContainerTest, CreatePrefetchContainer_Embedder_PrePrefetch) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kPrefetchOffTheMainThread);

  auto prefetch_container =
      CreateEmbedderPrefetchContainerFromPrePrefetch(GURL("https://test.com"));

  ASSERT_FALSE(prefetch_container->request().GetRendererInitiatorInfo());
  EXPECT_EQ(prefetch_container->GetURL(), GURL("https://test.com"));
  EXPECT_EQ(prefetch_container->request().prefetch_type(),
            PrefetchType(PreloadingTriggerType::kEmbedder,
                         /*use_prefetch_proxy=*/false));
  EXPECT_EQ(prefetch_container->key(),
            PrefetchKey(std::nullopt, GURL("https://test.com")));
  EXPECT_FALSE(prefetch_container->GetNonRedirectHead());
  // Embedder-initiated prefetch shouldn't include any tag.
  EXPECT_FALSE(prefetch_container->request().speculation_rules_tags());

  prefetch_container->SimulatePrefetchEligibleForTest();
  EXPECT_FALSE(
      prefetch_container->IsIsolatedNetworkContextRequiredForCurrentPrefetch());
}

TEST_P(PrefetchContainerTest, PrefetchStatus) {
  auto prefetch_container =
      CreateSpeculationRulesPrefetchContainer(GURL("https://test.com"));

  EXPECT_FALSE(prefetch_container->HasPrefetchStatus());

  prefetch_container->SetPrefetchStatus(PrefetchStatus::kPrefetchNotStarted);

  EXPECT_TRUE(prefetch_container->HasPrefetchStatus());
  EXPECT_EQ(prefetch_container->GetPrefetchStatus(),
            PrefetchStatus::kPrefetchNotStarted);
}

TEST_P(PrefetchContainerTest, IsDecoy) {
  auto prefetch_container =
      CreateSpeculationRulesPrefetchContainer(GURL("https://test.com"));

  EXPECT_FALSE(prefetch_container->IsDecoy());

  prefetch_container->SetIsDecoy(true);
  EXPECT_TRUE(prefetch_container->IsDecoy());
}

TEST_P(PrefetchContainerTest, Servable) {
  auto prefetch_container =
      CreateSpeculationRulesPrefetchContainer(GURL("https://test.com"));

  MakeServableStreamingURLLoaderForTest(
      prefetch_container.get(), SuccessfulPrefetchResponseHeadForTesting(),
      "test body");

  task_environment()->FastForwardBy(PrefetchCacheableDuration() -
                                    base::Seconds(10));
  EXPECT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);
  // PrefetchCacheableDuration() + base::Seconds(10)
  task_environment()->FastForwardBy(base::Seconds(20));
  EXPECT_NE(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);

  EXPECT_TRUE(prefetch_container->GetNonRedirectHead());
}

TEST_P(PrefetchContainerTest, CookieListener) {
  const GURL kTestUrl1 = GURL("https://test1.com");
  const GURL kTestUrl2 = GURL("https://test2.com");
  const GURL kTestUrl3 = GURL("https://test3.com");

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(kTestUrl1);

  // Cookie listeners for each redirect hop are registered inside
  // `SimulatePrefetchEligibleForTest()`/`SimulatePrefetchRedirectedForTest()`.
  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();
  prefetch_container->SimulatePrefetchRedirectedForTest(kTestUrl2);
  prefetch_container->SimulatePrefetchRedirectedForTest(kTestUrl3);

  // Check the cookies for `kTestUrl1`, `kTestUrl2` and `kTestUrl3`,
  // respectively. AdvanceCurrentURLToServe() is used to set the current hop to
  // check the cookies.
  {
    auto serving_handle = prefetch_container->CreateServingHandle();
    EXPECT_FALSE(serving_handle.HaveDefaultContextCookiesChanged());
    serving_handle.AdvanceCurrentURLToServe();
    EXPECT_FALSE(serving_handle.HaveDefaultContextCookiesChanged());
    serving_handle.AdvanceCurrentURLToServe();
    EXPECT_FALSE(serving_handle.HaveDefaultContextCookiesChanged());
  }

  prefetch_container->PauseAllCookieListeners();
  ASSERT_TRUE(SetCookie(kTestUrl1, "test-cookie0"));
  {
    auto serving_handle = prefetch_container->CreateServingHandle();
    EXPECT_FALSE(serving_handle.HaveDefaultContextCookiesChanged());
    serving_handle.AdvanceCurrentURLToServe();
    EXPECT_FALSE(serving_handle.HaveDefaultContextCookiesChanged());
    serving_handle.AdvanceCurrentURLToServe();
    EXPECT_FALSE(serving_handle.HaveDefaultContextCookiesChanged());
  }

  prefetch_container->ResumeAllCookieListeners();
  ASSERT_TRUE(SetCookie(kTestUrl1, "test-cookie1"));

  {
    auto serving_handle = prefetch_container->CreateServingHandle();
    EXPECT_TRUE(serving_handle.HaveDefaultContextCookiesChanged());
    serving_handle.AdvanceCurrentURLToServe();
    EXPECT_FALSE(serving_handle.HaveDefaultContextCookiesChanged());
    serving_handle.AdvanceCurrentURLToServe();
    EXPECT_FALSE(serving_handle.HaveDefaultContextCookiesChanged());
  }

  ASSERT_TRUE(SetCookie(kTestUrl2, "test-cookie2"));

  {
    auto serving_handle = prefetch_container->CreateServingHandle();
    EXPECT_TRUE(serving_handle.HaveDefaultContextCookiesChanged());
    serving_handle.AdvanceCurrentURLToServe();
    EXPECT_TRUE(serving_handle.HaveDefaultContextCookiesChanged());
    serving_handle.AdvanceCurrentURLToServe();
    EXPECT_FALSE(serving_handle.HaveDefaultContextCookiesChanged());
  }
}

TEST_P(PrefetchContainerTest, CookieCopy) {
  const GURL kTestUrl = GURL("https://test.com");
  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(kTestUrl);

  // This registers a cookie listener.
  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();

  auto serving_handle = prefetch_container->CreateServingHandle();

  EXPECT_FALSE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());

  serving_handle.OnIsolatedCookieCopyStartForTesting();

  EXPECT_TRUE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());

  // Once the cookie copy process has started, we should stop the cookie
  // listener.
  ASSERT_TRUE(SetCookie(kTestUrl, "test-cookie"));
  EXPECT_FALSE(serving_handle.HaveDefaultContextCookiesChanged());

  task_environment()->FastForwardBy(base::Milliseconds(10));
  serving_handle.OnIsolatedCookiesReadCompleteAndWriteStartForTesting();
  task_environment()->FastForwardBy(base::Milliseconds(20));

  // The URL interceptor checks on the cookie copy status when trying to serve a
  // prefetch. If its still in progress, it registers a callback to be called
  // once the copy is complete.
  EXPECT_TRUE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());
  task_environment()->FastForwardBy(base::Milliseconds(40));
  bool callback_called = false;
  serving_handle.SetOnCookieCopyCompleteCallbackForTesting(
      base::BindOnce([](bool* callback_called) { *callback_called = true; },
                     &callback_called));

  serving_handle.OnIsolatedCookieCopyCompleteForTesting();

  EXPECT_FALSE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());
  EXPECT_TRUE(callback_called);

  histogram_tester().ExpectUniqueTimeSample(
      "PrefetchProxy.AfterClick.Mainframe.CookieReadTime",
      base::Milliseconds(10), 1);
  histogram_tester().ExpectUniqueTimeSample(
      "PrefetchProxy.AfterClick.Mainframe.CookieWriteTime",
      base::Milliseconds(60), 1);
  histogram_tester().ExpectUniqueTimeSample(
      "PrefetchProxy.AfterClick.Mainframe.CookieCopyTime",
      base::Milliseconds(70), 1);
}

TEST_P(PrefetchContainerTest, CookieCopyWithRedirects) {
  const GURL kTestUrl = GURL("https://test.com");
  const GURL kRedirectUrl1 = GURL("https://redirect1.com");
  const GURL kRedirectUrl2 = GURL("https://redirect2.com");
  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(kTestUrl);

  // Cookie listeners for each redirect hop are registered inside
  // `SimulatePrefetchEligibleForTest()`/`SimulatePrefetchRedirectedForTest()`.
  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();
  prefetch_container->SimulatePrefetchRedirectedForTest(kRedirectUrl1);
  prefetch_container->SimulatePrefetchRedirectedForTest(kRedirectUrl2);

  auto serving_handle = prefetch_container->CreateServingHandle();

  EXPECT_EQ(serving_handle.GetCurrentURLToServe(), kTestUrl);

  EXPECT_FALSE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());
  serving_handle.OnIsolatedCookieCopyStartForTesting();
  EXPECT_TRUE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());

  // Once the cookie copy process has started, all cookie listeners are stopped.
  ASSERT_TRUE(SetCookie(kTestUrl, "test-cookie"));
  ASSERT_TRUE(SetCookie(kRedirectUrl1, "test-cookie"));
  ASSERT_TRUE(SetCookie(kRedirectUrl2, "test-cookie"));

  // Check the cookies for `kTestUrl`, `kRedirectUrl1` and `kRedirectUrl2`,
  // respectively. AdvanceCurrentURLToServe() is used to set the current
  // hop to check the cookies.
  {
    auto serving_handle1 = prefetch_container->CreateServingHandle();
    EXPECT_FALSE(serving_handle1.HaveDefaultContextCookiesChanged());
    serving_handle1.AdvanceCurrentURLToServe();
    EXPECT_FALSE(serving_handle1.HaveDefaultContextCookiesChanged());
    serving_handle1.AdvanceCurrentURLToServe();
    EXPECT_FALSE(serving_handle1.HaveDefaultContextCookiesChanged());
  }

  task_environment()->FastForwardBy(base::Milliseconds(10));
  serving_handle.OnIsolatedCookiesReadCompleteAndWriteStartForTesting();
  task_environment()->FastForwardBy(base::Milliseconds(20));

  // The URL interceptor checks on the cookie copy status when trying to serve a
  // prefetch. If its still in progress, it registers a callback to be called
  // once the copy is complete.
  EXPECT_TRUE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());
  task_environment()->FastForwardBy(base::Milliseconds(40));
  bool callback_called = false;
  serving_handle.SetOnCookieCopyCompleteCallbackForTesting(
      base::BindOnce([](bool* callback_called) { *callback_called = true; },
                     &callback_called));

  serving_handle.OnIsolatedCookieCopyCompleteForTesting();

  EXPECT_FALSE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());
  EXPECT_TRUE(callback_called);

  // Simulate copying cookies for the next redirect hop.
  serving_handle.AdvanceCurrentURLToServe();
  EXPECT_EQ(serving_handle.GetCurrentURLToServe(), kRedirectUrl1);
  EXPECT_FALSE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());

  serving_handle.OnIsolatedCookieCopyStartForTesting();
  EXPECT_TRUE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());
  task_environment()->FastForwardBy(base::Milliseconds(10));

  serving_handle.OnIsolatedCookiesReadCompleteAndWriteStartForTesting();
  task_environment()->FastForwardBy(base::Milliseconds(20));
  EXPECT_TRUE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());

  task_environment()->FastForwardBy(base::Milliseconds(40));

  callback_called = false;
  serving_handle.SetOnCookieCopyCompleteCallbackForTesting(
      base::BindOnce([](bool* callback_called) { *callback_called = true; },
                     &callback_called));

  serving_handle.OnIsolatedCookieCopyCompleteForTesting();
  EXPECT_FALSE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());
  EXPECT_TRUE(callback_called);

  // Simulate copying cookies for the last redirect hop.
  serving_handle.AdvanceCurrentURLToServe();
  EXPECT_EQ(serving_handle.GetCurrentURLToServe(), kRedirectUrl2);
  EXPECT_FALSE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());

  serving_handle.OnIsolatedCookieCopyStartForTesting();
  EXPECT_TRUE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());
  task_environment()->FastForwardBy(base::Milliseconds(10));

  serving_handle.OnIsolatedCookiesReadCompleteAndWriteStartForTesting();
  task_environment()->FastForwardBy(base::Milliseconds(20));
  EXPECT_TRUE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());

  task_environment()->FastForwardBy(base::Milliseconds(40));

  callback_called = false;
  serving_handle.SetOnCookieCopyCompleteCallbackForTesting(
      base::BindOnce([](bool* callback_called) { *callback_called = true; },
                     &callback_called));

  serving_handle.OnIsolatedCookieCopyCompleteForTesting();
  EXPECT_FALSE(serving_handle.IsIsolatedCookieCopyInProgressForTesting());
  EXPECT_TRUE(callback_called);

  histogram_tester().ExpectUniqueTimeSample(
      "PrefetchProxy.AfterClick.Mainframe.CookieReadTime",
      base::Milliseconds(10), 3);
  histogram_tester().ExpectUniqueTimeSample(
      "PrefetchProxy.AfterClick.Mainframe.CookieWriteTime",
      base::Milliseconds(60), 3);
  histogram_tester().ExpectUniqueTimeSample(
      "PrefetchProxy.AfterClick.Mainframe.CookieCopyTime",
      base::Milliseconds(70), 3);
}

TEST_P(PrefetchContainerTest, PrefetchProxyPrefetchedResourceUkm) {
  auto prefetch_container =
      CreateSpeculationRulesPrefetchContainer(GURL("https://test.com"));

  network::URLLoaderCompletionStatus completion_status;
  completion_status.encoded_data_length = base::ByteSize(100u);
  completion_status.completion_time =
      base::TimeTicks() + base::Milliseconds(200);

  network::mojom::URLResponseHeadPtr head =
      SuccessfulPrefetchResponseHeadForTesting();
  head->load_timing.request_start = base::TimeTicks();

  MakeServableStreamingURLLoaderForTest(prefetch_container.get(),
                                        std::move(head), "test body",
                                        std::move(completion_status));

  // Simulates the URL of the prefetch being navigated to and the prefetch being
  // considered for serving.
  prefetch_container->OnUnregisterCandidate(
      GURL("https://test.com"),
      /*is_served=*/true, PrefetchPotentialCandidateServingResult::kServed,
      /*is_nav_prerender=*/false,
      /*blocked_duration=*/std::nullopt);

  // Simulate a successful DNS probe for this prefetch. Not this will also
  // update the status of the prefetch to
  // |PrefetchStatus::kPrefetchUsedProbeSuccess|.
  prefetch_container->CreateServingHandle().OnPrefetchProbeResult(
      PrefetchProbeResult::kDNSProbeSuccess);

  // Deleting the prefetch container will trigger the recording of the
  // PrefetchProxy_PrefetchedResource UKM event.
  prefetch_container.reset();

  auto ukm_entries = test_ukm_recorder()->GetEntries(
      ukm::builders::PrefetchProxy_PrefetchedResource::kEntryName,
      {
          ukm::builders::PrefetchProxy_PrefetchedResource::kResourceTypeName,
          ukm::builders::PrefetchProxy_PrefetchedResource::kStatusName,
          ukm::builders::PrefetchProxy_PrefetchedResource::kLinkClickedName,
          ukm::builders::PrefetchProxy_PrefetchedResource::kDataLengthName,
          ukm::builders::PrefetchProxy_PrefetchedResource::kFetchDurationMSName,
          ukm::builders::PrefetchProxy_PrefetchedResource::
              kISPFilteringStatusName,
          ukm::builders::PrefetchProxy_PrefetchedResource::
              kNavigationStartToFetchStartMSName,
          ukm::builders::PrefetchProxy_PrefetchedResource::kLinkPositionName,
      });

  ASSERT_EQ(ukm_entries.size(), 1U);
  EXPECT_EQ(ukm_entries[0].source_id, ukm::kInvalidSourceId);

  const auto& ukm_metrics = ukm_entries[0].metrics;

  ASSERT_TRUE(
      ukm_metrics.find(
          ukm::builders::PrefetchProxy_PrefetchedResource::kResourceTypeName) !=
      ukm_metrics.end());
  EXPECT_EQ(
      ukm_metrics.at(
          ukm::builders::PrefetchProxy_PrefetchedResource::kResourceTypeName),
      /*mainfrmae*/ 1);

  ASSERT_TRUE(
      ukm_metrics.find(
          ukm::builders::PrefetchProxy_PrefetchedResource::kStatusName) !=
      ukm_metrics.end());
  EXPECT_EQ(ukm_metrics.at(
                ukm::builders::PrefetchProxy_PrefetchedResource::kStatusName),
            static_cast<int>(PrefetchStatus::kPrefetchResponseUsed));

  ASSERT_TRUE(
      ukm_metrics.find(
          ukm::builders::PrefetchProxy_PrefetchedResource::kLinkClickedName) !=
      ukm_metrics.end());
  EXPECT_EQ(
      ukm_metrics.at(
          ukm::builders::PrefetchProxy_PrefetchedResource::kLinkClickedName),
      1);

  ASSERT_TRUE(
      ukm_metrics.find(
          ukm::builders::PrefetchProxy_PrefetchedResource::kDataLengthName) !=
      ukm_metrics.end());
  EXPECT_EQ(
      ukm_metrics.at(
          ukm::builders::PrefetchProxy_PrefetchedResource::kDataLengthName),
      ukm::GetExponentialBucketMinForBytes(100));

  ASSERT_TRUE(ukm_metrics.find(ukm::builders::PrefetchProxy_PrefetchedResource::
                                   kFetchDurationMSName) != ukm_metrics.end());
  EXPECT_EQ(ukm_metrics.at(ukm::builders::PrefetchProxy_PrefetchedResource::
                               kFetchDurationMSName),
            200);

  ASSERT_TRUE(ukm_metrics.find(ukm::builders::PrefetchProxy_PrefetchedResource::
                                   kISPFilteringStatusName) !=
              ukm_metrics.end());
  EXPECT_EQ(ukm_metrics.at(ukm::builders::PrefetchProxy_PrefetchedResource::
                               kISPFilteringStatusName),
            static_cast<int>(PrefetchProbeResult::kDNSProbeSuccess));

  // These fields are not set and should not be in the UKM event.
  EXPECT_TRUE(ukm_metrics.find(ukm::builders::PrefetchProxy_PrefetchedResource::
                                   kNavigationStartToFetchStartMSName) ==
              ukm_metrics.end());
  EXPECT_TRUE(
      ukm_metrics.find(
          ukm::builders::PrefetchProxy_PrefetchedResource::kLinkPositionName) ==
      ukm_metrics.end());
}

TEST_P(PrefetchContainerTest, PrefetchProxyPrefetchedResourceUkm_NothingSet) {
  auto prefetch_container =
      CreateSpeculationRulesPrefetchContainer(GURL("https://test.com"));
  prefetch_container.reset();

  auto ukm_entries = test_ukm_recorder()->GetEntries(
      ukm::builders::PrefetchProxy_PrefetchedResource::kEntryName,
      {
          ukm::builders::PrefetchProxy_PrefetchedResource::kResourceTypeName,
          ukm::builders::PrefetchProxy_PrefetchedResource::kStatusName,
          ukm::builders::PrefetchProxy_PrefetchedResource::kLinkClickedName,
          ukm::builders::PrefetchProxy_PrefetchedResource::kDataLengthName,
          ukm::builders::PrefetchProxy_PrefetchedResource::kFetchDurationMSName,
          ukm::builders::PrefetchProxy_PrefetchedResource::
              kISPFilteringStatusName,
      });

  ASSERT_EQ(ukm_entries.size(), 1U);
  EXPECT_EQ(ukm_entries[0].source_id, ukm::kInvalidSourceId);

  const auto& ukm_metrics = ukm_entries[0].metrics;
  ASSERT_TRUE(
      ukm_metrics.find(
          ukm::builders::PrefetchProxy_PrefetchedResource::kResourceTypeName) !=
      ukm_metrics.end());
  EXPECT_EQ(
      ukm_metrics.at(
          ukm::builders::PrefetchProxy_PrefetchedResource::kResourceTypeName),
      /*mainfrmae*/ 1);

  ASSERT_TRUE(
      ukm_metrics.find(
          ukm::builders::PrefetchProxy_PrefetchedResource::kStatusName) !=
      ukm_metrics.end());
  EXPECT_EQ(ukm_metrics.at(
                ukm::builders::PrefetchProxy_PrefetchedResource::kStatusName),
            static_cast<int>(PrefetchStatus::kPrefetchNotStarted));

  ASSERT_TRUE(
      ukm_metrics.find(
          ukm::builders::PrefetchProxy_PrefetchedResource::kLinkClickedName) !=
      ukm_metrics.end());
  EXPECT_EQ(
      ukm_metrics.at(
          ukm::builders::PrefetchProxy_PrefetchedResource::kLinkClickedName),
      0);

  EXPECT_TRUE(
      ukm_metrics.find(
          ukm::builders::PrefetchProxy_PrefetchedResource::kDataLengthName) ==
      ukm_metrics.end());
  EXPECT_TRUE(ukm_metrics.find(ukm::builders::PrefetchProxy_PrefetchedResource::
                                   kFetchDurationMSName) == ukm_metrics.end());
  EXPECT_TRUE(ukm_metrics.find(ukm::builders::PrefetchProxy_PrefetchedResource::
                                   kISPFilteringStatusName) ==
              ukm_metrics.end());
}

TEST_P(PrefetchContainerTest, EligibilityCheck) {
  const GURL kTestUrl1 = GURL("https://test1.com");
  const GURL kTestUrl2 = GURL("https://test2.com");

  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(
          &web_contents()->GetPrimaryPage().GetMainDocument());

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl1,
      {.prefetch_document_manager = prefetch_document_manager->GetWeakPtr()});
  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();


  // Add a redirect, register a callback for it, and then mark it as eligible.
  prefetch_container->SimulatePrefetchRedirectedForTest(kTestUrl2);

  // Referring page metrics is only incremented for the original prefetch URL
  // and not any redirects.
}

TEST_P(PrefetchContainerTest, IneligibleRedirect) {
  const GURL kTestUrl1 = GURL("https://test1.com");
  const GURL kTestUrl2 = GURL("https://test2.com");

  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(
          &web_contents()->GetPrimaryPage().GetMainDocument());

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      kTestUrl1,
      {.prefetch_document_manager = prefetch_document_manager->GetWeakPtr()});
  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();


  // Receives an ineligible redirect.
  prefetch_container->SimulatePrefetchRedirectedForTest(
      kTestUrl2, PreloadingEligibility::kUserHasCookies);

  // Ineligible redirects are treated as failed prefetches, and not ineligible
  // prefetches.
  EXPECT_EQ(prefetch_container->GetPrefetchStatus(),
            PrefetchStatus::kPrefetchFailedIneligibleRedirect);
}

TEST_P(PrefetchContainerTest, BlockUntilHeadHistograms) {
  struct TestCase {
    PrefetchType prefetch_type;
    bool is_served;
    bool is_nav_prerender;
    std::optional<base::TimeDelta> blocked_duration;
  };

  std::vector<TestCase> test_cases{
      {
          .prefetch_type =
              PrefetchType(PreloadingTriggerType::kSpeculationRule,
                           /*use_prefetch_proxy=*/true,
                           blink::mojom::SpeculationEagerness::kImmediate),
          .is_served = true,
          .is_nav_prerender = false,
          .blocked_duration = std::nullopt,
      },
      {
          .prefetch_type =
              PrefetchType(PreloadingTriggerType::kSpeculationRule,
                           /*use_prefetch_proxy=*/true,
                           blink::mojom::SpeculationEagerness::kEager),
          .is_served = true,
          .is_nav_prerender = false,
          .blocked_duration = base::Milliseconds(10),
      },
      {
          .prefetch_type =
              PrefetchType(PreloadingTriggerType::kSpeculationRule,
                           /*use_prefetch_proxy=*/true,
                           blink::mojom::SpeculationEagerness::kModerate),
          .is_served = true,
          .is_nav_prerender = false,
          .blocked_duration = base::Milliseconds(10),
      },
      {
          .prefetch_type =
              PrefetchType(PreloadingTriggerType::kSpeculationRule,
                           /*use_prefetch_proxy=*/true,
                           blink::mojom::SpeculationEagerness::kConservative),
          .is_served = false,
          .is_nav_prerender = false,
          .blocked_duration = std::nullopt,
      },
      {.prefetch_type = PrefetchType(PreloadingTriggerType::kEmbedder,
                                     /*use_prefetch_proxy=*/false),
       .is_served = false,
       .is_nav_prerender = false,
       .blocked_duration = base::Milliseconds(20)},
  };

  const GURL prefetch_url = GURL("https://test.example/?nvsparam=1");
  const GURL navigated_url = GURL("https://test.example/");
  for (const auto& test_case : test_cases) {
    auto prefetch_container = [&] {
      if (test_case.prefetch_type.IsRendererInitiated()) {
        return CreateSpeculationRulesPrefetchContainer(
            prefetch_url,
            {.eagerness = test_case.prefetch_type.GetEagerness()});
      } else {
        return CreateEmbedderPrefetchContainer(prefetch_url);
      }
    }();

    // For `PrefetchPotentialCandidateServingResult`, provides placeholder value
    // which is consistent with `is_served`.
    prefetch_container->OnUnregisterCandidate(
        navigated_url, test_case.is_served,
        test_case.is_served ? PrefetchPotentialCandidateServingResult::kServed
                            : PrefetchPotentialCandidateServingResult::
                                  kNotServedBlockUntilHeadTimeout,
        test_case.is_nav_prerender, test_case.blocked_duration);
  }

  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "SpeculationRule_Immediate2",
      false, 1);
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "NonPrerender.SpeculationRule_Immediate2",
      false, 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "Prerender.SpeculationRule_Immediate2",
      0);
  histogram_tester().ExpectUniqueTimeSample(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served."
      "SpeculationRule_Immediate2",
      base::Milliseconds(0), 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed."
      "SpeculationRule_Immediate2",
      0);
  histogram_tester().ExpectUniqueTimeSample(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "Served.SpeculationRule_Immediate2",
      base::Milliseconds(0), 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "NotServed.SpeculationRule_Immediate2",
      0);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Prerender.Served."
      "SpeculationRule_Immediate2",
      0);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Prerender."
      "NotServed.SpeculationRule_Immediate2",
      0);

  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "SpeculationRule_Eager2",
      true, 1);
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "SpeculationRule_Moderate",
      true, 1);
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "NonPrerender.SpeculationRule_Immediate2",
      false, 1);

  histogram_tester().ExpectTotalCount(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "Prerender.SpeculationRule_Eager2",
      0);
  histogram_tester().ExpectUniqueTimeSample(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served."
      "SpeculationRule_Eager2",
      base::Milliseconds(10), 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed."
      "SpeculationRule_Eager2",
      0);
  histogram_tester().ExpectUniqueTimeSample(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "Served.SpeculationRule_Eager2",
      base::Milliseconds(10), 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "NotServed.SpeculationRule_Eager2",
      0);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Prerender.Served."
      "SpeculationRule_Eager2",
      0);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Prerender."
      "NotServed.SpeculationRule_Eager2",
      0);

  histogram_tester().ExpectTotalCount(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "Prerender.SpeculationRule_Moderate",
      0);
  histogram_tester().ExpectUniqueTimeSample(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served."
      "SpeculationRule_Moderate",
      base::Milliseconds(10), 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed."
      "SpeculationRule_Moderate",
      0);
  histogram_tester().ExpectUniqueTimeSample(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "Served.SpeculationRule_Moderate",
      base::Milliseconds(10), 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "NotServed.SpeculationRule_Moderate",
      0);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Prerender.Served."
      "SpeculationRule_Moderate",
      0);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Prerender."
      "NotServed.SpeculationRule_Moderate",
      0);

  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "SpeculationRule_Conservative",
      false, 1);
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "NonPrerender.SpeculationRule_Conservative",
      false, 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "Prerender.SpeculationRule_Conservative",
      0);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served."
      "SpeculationRule_Conservative",
      0);
  histogram_tester().ExpectUniqueTimeSample(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed."
      "SpeculationRule_Conservative",
      base::Milliseconds(0), 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "Served.SpeculationRule_Conservative",
      0);
  histogram_tester().ExpectUniqueTimeSample(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "NotServed.SpeculationRule_Conservative",
      base::Milliseconds(0), 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Prerender.Served."
      "SpeculationRule_Conservative",
      0);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Prerender."
      "NotServed.SpeculationRule_Conservative",
      0);

  histogram_tester().ExpectUniqueSample(
      base::StrCat({"Prefetch.PrefetchMatchingBlockedNavigation."
                    "PerMatchingCandidate.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      true, 1);
  histogram_tester().ExpectTotalCount(
      base::StrCat({"Prefetch.PrefetchMatchingBlockedNavigation."
                    "PerMatchingCandidate.Prerender.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0);
  histogram_tester().ExpectTotalCount(
      base::StrCat({"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate."
                    "Served.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat({"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate."
                    "NotServed.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      base::Milliseconds(20), 1);
  histogram_tester().ExpectTotalCount(
      base::StrCat({"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate."
                    "NonPrerender.Served.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0);
  histogram_tester().ExpectUniqueTimeSample(
      base::StrCat({"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate."
                    "NonPrerender.NotServed.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      base::Milliseconds(20), 1);
  histogram_tester().ExpectTotalCount(
      base::StrCat({"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate."
                    "Prerender.Served.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0);
  histogram_tester().ExpectTotalCount(
      base::StrCat({"Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate."
                    "Prerender.NotServed.Embedder_",
                    test::kPreloadingEmbedderHistogramSuffixForTesting}),
      0);
}

TEST_P(PrefetchContainerTest, BlockUntilHeadHistograms_Prerender) {
  struct TestCase {
    PrefetchType prefetch_type;
    bool is_served;
    bool is_nav_prerender;
    std::optional<base::TimeDelta> blocked_duration;
  };

  TestCase test_case = {
      .prefetch_type =
          PrefetchType(PreloadingTriggerType::kSpeculationRule,
                       /*use_prefetch_proxy=*/true,
                       blink::mojom::SpeculationEagerness::kImmediate),
      .is_served = true,
      .is_nav_prerender = true,
      .blocked_duration = base::Milliseconds(100),
  };
  const GURL prefetch_url = GURL("https://test.com/?nvsparam=1");
  const GURL navigated_url = GURL("https://test.com/");

  auto prefetch_container = [&] {
    if (test_case.prefetch_type.IsRendererInitiated()) {
      return CreateSpeculationRulesPrefetchContainer(
          prefetch_url, {.eagerness = test_case.prefetch_type.GetEagerness()});
    } else {
      return CreateEmbedderPrefetchContainer(prefetch_url);
    }
  }();

  // For `PrefetchPotentialCandidateServingResult`, provides placeholder value
  // which is consistent with `is_served`.
  prefetch_container->OnUnregisterCandidate(
      navigated_url, test_case.is_served,
      test_case.is_served ? PrefetchPotentialCandidateServingResult::kServed
                          : PrefetchPotentialCandidateServingResult::
                                kNotServedBlockUntilHeadTimeout,
      test_case.is_nav_prerender, test_case.blocked_duration);

  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "SpeculationRule_Immediate2",
      true, 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "NonPrerender.SpeculationRule_Immediate2",
      0);
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "Prerender.SpeculationRule_Immediate2",
      true, 1);
  histogram_tester().ExpectUniqueTimeSample(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Served."
      "SpeculationRule_Immediate2",
      test_case.blocked_duration.value_or(base::Seconds(0)), 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NotServed."
      "SpeculationRule_Immediate2",
      0);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "Served.SpeculationRule_Immediate2",
      0);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "NotServed.SpeculationRule_Immediate2",
      0);
  histogram_tester().ExpectUniqueTimeSample(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Prerender.Served."
      "SpeculationRule_Immediate2",
      test_case.blocked_duration.value_or(base::Seconds(0)), 1);
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.Prerender."
      "NotServed.SpeculationRule_Immediate2",
      0);
}

// Verifies `BlockUntilHeadDuration2` separates durations above 10 seconds into
// distinct buckets rather than collapsing them into a 10-second overflow
// bucket, while temporarily dual-logging to `BlockUntilHeadDuration`.
TEST_P(PrefetchContainerTest, BlockUntilHeadHistograms_ExceedsTenSeconds) {
  const GURL prefetch_url = GURL("https://test.example/?nvsparam=1");
  const GURL navigated_url = GURL("https://test.example/");

  for (base::TimeDelta duration : {base::Seconds(15), base::Seconds(60)}) {
    auto prefetch_container = CreateEmbedderPrefetchContainer(prefetch_url);
    prefetch_container->OnUnregisterCandidate(
        navigated_url, /*is_served=*/true,
        PrefetchPotentialCandidateServingResult::kServed,
        /*is_nav_prerender=*/false, duration);
  }

  for (const std::string& histogram_name : {
           base::StrCat({"Prefetch.BlockUntilHeadDuration2."
                         "PerMatchingCandidate.Served.Embedder_",
                         test::kPreloadingEmbedderHistogramSuffixForTesting}),
           base::StrCat({"Prefetch.BlockUntilHeadDuration2."
                         "PerMatchingCandidate.NonPrerender.Served.Embedder_",
                         test::kPreloadingEmbedderHistogramSuffixForTesting}),
       }) {
    SCOPED_TRACE(histogram_name);
    histogram_tester().ExpectTotalCount(histogram_name, 2);
    histogram_tester().ExpectTimeBucketCount(histogram_name, base::Seconds(15),
                                             1);
    histogram_tester().ExpectTimeBucketCount(histogram_name, base::Seconds(60),
                                             1);
    EXPECT_EQ(histogram_tester().GetAllSamples(histogram_name).size(), 2u);
  }

  for (const std::string& legacy_histogram_name : {
           base::StrCat({"Prefetch.BlockUntilHeadDuration."
                         "PerMatchingCandidate.Served.Embedder_",
                         test::kPreloadingEmbedderHistogramSuffixForTesting}),
           base::StrCat({"Prefetch.BlockUntilHeadDuration."
                         "PerMatchingCandidate.NonPrerender.Served.Embedder_",
                         test::kPreloadingEmbedderHistogramSuffixForTesting}),
       }) {
    SCOPED_TRACE(legacy_histogram_name);
    histogram_tester().ExpectTotalCount(legacy_histogram_name, 2);
    EXPECT_EQ(histogram_tester().GetAllSamples(legacy_histogram_name).size(),
              1u);
  }
}

TEST_P(PrefetchContainerTest, RecordRedirectChainSize) {
  auto prefetch_container =
      CreateSpeculationRulesPrefetchContainer(GURL("https://test.com"));
  MakeServableStreamingURLLoaderWithRedirectForTest(
      prefetch_container.get(), GURL("https://test.com"),
      GURL("https://redirect1.com"));
  histogram_tester().ExpectUniqueSample(
      "PrefetchProxy.Prefetch.RedirectChainSize", 2, 1);
}

TEST_P(PrefetchContainerTest, IsIsolatedNetworkRequired) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/referrer"));
  auto prefetch_container_same_origin = CreateSpeculationRulesPrefetchContainer(
      GURL("https://test.com/prefetch"));
  prefetch_container_same_origin->SimulatePrefetchEligibleForTest();
  prefetch_container_same_origin->SimulatePrefetchStartedForTest();
  EXPECT_FALSE(prefetch_container_same_origin
                   ->IsIsolatedNetworkContextRequiredForCurrentPrefetch());

  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://other.com/referrer"));
  auto prefetch_container_cross_origin =
      CreateSpeculationRulesPrefetchContainer(
          GURL("https://test.com/prefetch"));
  prefetch_container_cross_origin->SimulatePrefetchEligibleForTest();
  prefetch_container_cross_origin->SimulatePrefetchStartedForTest();
  EXPECT_TRUE(prefetch_container_cross_origin
                  ->IsIsolatedNetworkContextRequiredForCurrentPrefetch());
}

TEST_P(PrefetchContainerTest, IsIsolatedNetworkRequired_Embedder) {
  auto prefetch_container_default = CreateEmbedderPrefetchContainer(
      GURL("https://test.com/prefetch"), std::nullopt);
  prefetch_container_default->SimulatePrefetchEligibleForTest();
  prefetch_container_default->SimulatePrefetchStartedForTest();
  EXPECT_FALSE(prefetch_container_default
                   ->IsIsolatedNetworkContextRequiredForCurrentPrefetch());

  auto prefetch_container_same_origin = CreateEmbedderPrefetchContainer(
      GURL("https://test.com/prefetch"),
      url::Origin::Create(GURL("https://test.com/referrer")));
  prefetch_container_same_origin->SimulatePrefetchEligibleForTest();
  prefetch_container_same_origin->SimulatePrefetchStartedForTest();
  EXPECT_FALSE(prefetch_container_same_origin
                   ->IsIsolatedNetworkContextRequiredForCurrentPrefetch());

  auto prefetch_container_cross_origin = CreateEmbedderPrefetchContainer(
      GURL("https://test.com/prefetch"),
      url::Origin::Create(GURL("https://other.com/referrer")));
  prefetch_container_cross_origin->SimulatePrefetchEligibleForTest();
  prefetch_container_cross_origin->SimulatePrefetchStartedForTest();
  EXPECT_TRUE(prefetch_container_cross_origin
                  ->IsIsolatedNetworkContextRequiredForCurrentPrefetch());
}

TEST_P(PrefetchContainerTest, IsIsolatedNetworkRequiredWithRedirect) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/referrer"));

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      GURL("https://test.com/prefetch"));
  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();

  EXPECT_FALSE(
      prefetch_container->IsIsolatedNetworkContextRequiredForCurrentPrefetch());

  prefetch_container->SimulatePrefetchRedirectedForTest(
      GURL("https://test.com/redirect"));

  EXPECT_FALSE(
      prefetch_container->IsIsolatedNetworkContextRequiredForCurrentPrefetch());
  EXPECT_FALSE(prefetch_container
                   ->IsIsolatedNetworkContextRequiredForPreviousRedirectHop());

  prefetch_container->SimulatePrefetchRedirectedForTest(
      GURL("https://m.test.com/redirect"));

  EXPECT_FALSE(
      prefetch_container->IsIsolatedNetworkContextRequiredForCurrentPrefetch());
  EXPECT_FALSE(prefetch_container
                   ->IsIsolatedNetworkContextRequiredForPreviousRedirectHop());

  prefetch_container->SimulatePrefetchRedirectedForTest(
      GURL("https://other.com/redirect1"));

  EXPECT_TRUE(
      prefetch_container->IsIsolatedNetworkContextRequiredForCurrentPrefetch());
  EXPECT_FALSE(prefetch_container
                   ->IsIsolatedNetworkContextRequiredForPreviousRedirectHop());

  prefetch_container->SimulatePrefetchRedirectedForTest(
      GURL("https://other.com/redirect2"));

  EXPECT_TRUE(
      prefetch_container->IsIsolatedNetworkContextRequiredForCurrentPrefetch());
  EXPECT_TRUE(prefetch_container
                  ->IsIsolatedNetworkContextRequiredForPreviousRedirectHop());
}

TEST_P(PrefetchContainerTest, MultipleStreamingURLLoaders) {
  const GURL kTestUrl1 = GURL("https://test1.com");
  const GURL kTestUrl2 = GURL("https://test2.com");

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(kTestUrl1);

  EXPECT_FALSE(prefetch_container->GetStreamingURLLoader());

  EXPECT_NE(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);
  EXPECT_FALSE(prefetch_container->GetNonRedirectHead());

  MakeServableStreamingURLLoadersWithNetworkTransitionRedirectForTest(
      prefetch_container.get(), kTestUrl1, kTestUrl2);
  EXPECT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);
  EXPECT_TRUE(prefetch_container->GetNonRedirectHead());

  // As the prefetch is already completed, the streaming loader is deleted
  // asynchronously.
  EXPECT_TRUE(
      prefetch_container->IsStreamingURLLoaderDeletionScheduledForTesting());
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(prefetch_container->GetStreamingURLLoader());

  PrefetchServingHandle serving_handle =
      prefetch_container->CreateServingHandle();

  base::WeakPtr<PrefetchResponseReader> weak_first_response_reader =
      serving_handle.GetCurrentResponseReaderToServeForTesting();
  PrefetchRequestHandler first_request_handler =
      serving_handle.CreateRequestHandler().first;

  base::WeakPtr<PrefetchResponseReader> weak_second_response_reader =
      serving_handle.GetCurrentResponseReaderToServeForTesting();
  PrefetchRequestHandler second_request_handler =
      serving_handle.CreateRequestHandler().first;

  // `CreateRequestHandler()` itself doesn't make the PrefetchContainer
  // non-servable.
  EXPECT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);
  EXPECT_TRUE(prefetch_container->GetNonRedirectHead());

  std::unique_ptr<PrefetchTestURLLoaderClient> first_serving_url_loader_client =
      std::make_unique<PrefetchTestURLLoaderClient>();
  network::ResourceRequest first_serving_request;
  first_serving_request.url = kTestUrl1;
  first_serving_request.method = "GET";

  std::move(first_request_handler)
      .Run(first_serving_request,
           first_serving_url_loader_client->BindURLloaderAndGetReceiver(),
           first_serving_url_loader_client->BindURLLoaderClientAndGetRemote());

  std::unique_ptr<PrefetchTestURLLoaderClient>
      second_serving_url_loader_client =
          std::make_unique<PrefetchTestURLLoaderClient>();
  network::ResourceRequest second_serving_request;
  second_serving_request.url = kTestUrl2;
  second_serving_request.method = "GET";

  std::move(second_request_handler)
      .Run(second_serving_request,
           second_serving_url_loader_client->BindURLloaderAndGetReceiver(),
           second_serving_url_loader_client->BindURLLoaderClientAndGetRemote());

  prefetch_container.reset();

  task_environment()->RunUntilIdle();

  EXPECT_EQ(first_serving_url_loader_client->received_redirects().size(), 1u);

  EXPECT_EQ(second_serving_url_loader_client->body_content(), "test body");
  EXPECT_TRUE(
      second_serving_url_loader_client->completion_status().has_value());

  EXPECT_TRUE(weak_first_response_reader);
  EXPECT_TRUE(weak_second_response_reader);

  first_serving_url_loader_client->DisconnectMojoPipes();
  second_serving_url_loader_client->DisconnectMojoPipes();
  task_environment()->RunUntilIdle();

  EXPECT_FALSE(weak_first_response_reader);
  EXPECT_FALSE(weak_second_response_reader);
}

TEST_P(PrefetchContainerTest, CancelAndClearStreamingLoader) {
  const GURL kTestUrl1 = GURL("https://test1.com");
  const GURL kTestUrl2 = GURL("https://test2.com");

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(kTestUrl1);
  auto pending_request =
      MakeManuallyServableStreamingURLLoaderForTest(prefetch_container.get());

  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  mojo::ScopedDataPipeProducerHandle producer_handle;
  CHECK_EQ(mojo::CreateDataPipe(1024, producer_handle, consumer_handle),
           MOJO_RESULT_OK);
  pending_request.client->OnReceiveResponse(
      SuccessfulPrefetchResponseHeadForTesting(), std::move(consumer_handle),
      std::nullopt);
  task_environment()->RunUntilIdle();

  // Prefetching is ongoing.
  ASSERT_TRUE(prefetch_container->GetStreamingURLLoader());
  base::WeakPtr<PrefetchStreamingURLLoader> streaming_loader =
      prefetch_container->GetStreamingURLLoader();
  EXPECT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);

  prefetch_container->CancelStreamingURLLoaderIfNotServing();

  // `streaming_loader` and its prefetch loader is cancelled and
  // `PrefetchContainer` is notified of a failure (prefetch cancellation).
  EXPECT_FALSE(prefetch_container->GetStreamingURLLoader());
  EXPECT_TRUE(streaming_loader);
  EXPECT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kNotServable);

  task_environment()->RunUntilIdle();

  // `streaming_loader` itself is destroyed asynchronously.
  EXPECT_FALSE(streaming_loader);
  EXPECT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kNotServable);
}

// To test lifetime and ownership issues, all possible event orderings for
// successful prefetching and serving are tested.
enum class Event {
  // Call OnComplete().
  kPrefetchOnComplete,

  // Call CreateRequestHandler().
  kCreateRequestHandler,

  // Call the PrefetchRequestHandler returned by CreateRequestHandler().
  kRequestHandler,

  // Disconnect `serving_url_loader_client`.
  kDisconnectServingClient,

  // Completely read the body mojo pipe.
  kCompleteBody,

  // Destruct PrefetchContainer.
  kDestructPrefetchContainer,

  // Serve for the second serving client.
  // All steps (corresponding to `kCreateRequestHandler`, `kRequestHandler`,
  // `kDisconnectServingClient` and `kCompleteBody`) are merged in order to
  // reduce the number of tests.
  kSecondClient,
};

std::ostream& operator<<(std::ostream& ostream, Event event) {
  switch (event) {
    case Event::kPrefetchOnComplete:
      return ostream << "kPrefetchOnComplete";
    case Event::kCreateRequestHandler:
      return ostream << "kCreateRequestHandler";
    case Event::kRequestHandler:
      return ostream << "kRequestHandler";
    case Event::kDisconnectServingClient:
      return ostream << "kDisconnectServingClient";
    case Event::kCompleteBody:
      return ostream << "kCompleteBody";
    case Event::kDestructPrefetchContainer:
      return ostream << "kDestructPrefetchContainer";
    case Event::kSecondClient:
      return ostream << "kSecondClient";
  }
}

enum class BodySize { kSmall, kLarge };
std::ostream& operator<<(std::ostream& ostream, BodySize body_size) {
  switch (body_size) {
    case BodySize::kSmall:
      return ostream << "Small";
    case BodySize::kLarge:
      return ostream << "Large";
  }
}

// To detect corner cases around lifetime and ownership, test all possible
// permutations of the order of events.
class PrefetchContainerLifetimeTest
    : public PrefetchContainerTestBase,
      public ::testing::WithParamInterface<
          std::tuple<PrefetchRearchParam, std::vector<Event>, BodySize>> {
 public:
  PrefetchContainerLifetimeTest()
      : PrefetchContainerTestBase(std::get<0>(GetParam())) {}
};

TEST_P(PrefetchContainerLifetimeTest, Lifetime) {
  auto prefetch_container =
      CreateSpeculationRulesPrefetchContainer(GURL("https://test.com"));

  auto pending_request =
      MakeManuallyServableStreamingURLLoaderForTest(prefetch_container.get());

  const auto producer_pipe_capacity = network::GetDataPipeDefaultAllocationSize(
      network::DataPipeAllocationSize::kLargerSizeIfPossible);

  const BodySize body_size = std::get<2>(GetParam());
  std::string content;
  switch (body_size) {
    case BodySize::kSmall:
      content = "Body";
      break;
    case BodySize::kLarge:
      // Set the minimum data size that makes write to data pipe fail
      // incomplete.
      //
      // - `features::kPrefetchReusableBodySizeLimit` (multiple of
      //   `producer_pipe_capacity`) is used to fill buffer of
      //   `PrefetchDataPipeTee`. `PrefetchDataPipeTee` doesn't close the
      //   producer pipe at this stage and tries to read one more time (but it
      //   will discard the next one as the limit exceeded).
      // - `producer_pipe_capacity` is used to fill data pipe after the above
      //   buffer becomes full. The data is sent to `PrefetchDataPipeTee` (*)
      //   and `PrefetchDataPipeTee` tries to read it, but discards it. At this
      //   timing, `PrefetchDataPipeTee` closes the producer pipe (**).
      // - 1 is used to make the write incomplete as the producer tries to send
      //   one more byte after (**).
      size_t limit =
          static_cast<size_t>(features::kPrefetchReusableBodySizeLimit.Get()) +
          producer_pipe_capacity;
      content = std::string(limit + 1, '-');
      break;
  }

  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  bool producer_completed = false;

  {
    mojo::ScopedDataPipeProducerHandle producer_handle;
    ASSERT_EQ(mojo::CreateDataPipe(producer_pipe_capacity, producer_handle,
                                   consumer_handle),
              MOJO_RESULT_OK);
    auto producer =
        std::make_unique<mojo::DataPipeProducer>(std::move(producer_handle));
    mojo::DataPipeProducer* raw_producer = producer.get();
    raw_producer->Write(std::make_unique<mojo::StringDataSource>(
                            content, mojo::StringDataSource::AsyncWritingMode::
                                         STRING_STAYS_VALID_UNTIL_COMPLETION),
                        base::BindOnce(
                            [](std::unique_ptr<mojo::DataPipeProducer> producer,
                               bool* producer_completed, MojoResult result) {
                              *producer_completed = true;
                              CHECK_EQ(result, MOJO_RESULT_OK);
                              // `producer` is deleted here.
                            },
                            std::move(producer), &producer_completed));
  }

  EXPECT_NE(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);
  EXPECT_FALSE(prefetch_container->GetNonRedirectHead());

  pending_request.client->OnReceiveResponse(
      SuccessfulPrefetchResponseHeadForTesting(), std::move(consumer_handle),
      std::nullopt);
  task_environment()->RunUntilIdle();

  EXPECT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);
  EXPECT_TRUE(prefetch_container->GetNonRedirectHead());

  PrefetchServingHandle serving_handle =
      prefetch_container->CreateServingHandle();

  base::WeakPtr<PrefetchResponseReader> weak_response_reader =
      serving_handle.GetCurrentResponseReaderToServeForTesting();
  ASSERT_TRUE(prefetch_container->GetStreamingURLLoader());
  base::WeakPtr<PrefetchStreamingURLLoader> weak_streaming_loader =
      prefetch_container->GetStreamingURLLoader();

  PrefetchRequestHandler request_handler;
  std::unique_ptr<PrefetchTestURLLoaderClient> serving_url_loader_client;

  PrefetchServingHandle serving_handle2 =
      prefetch_container->CreateServingHandle();
  ASSERT_EQ(weak_response_reader.get(),
            serving_handle2.GetCurrentResponseReaderToServeForTesting().get());

  network::ResourceRequest serving_request;
  serving_request.url = GURL("https://test.com");
  serving_request.method = "GET";

  // `PrefetchStreamingURLLoader` and `PrefetchResponseReader` are initially
  // both expected alive, because they are needed for serving `request_handler`.

  std::set<Event> done;

  for (const Event event : std::get<1>(GetParam())) {
    switch (event) {
      case Event::kPrefetchOnComplete:
        pending_request.client->OnComplete(
            network::URLLoaderCompletionStatus(net::OK));
        break;

      case Event::kCreateRequestHandler:
        ASSERT_FALSE(request_handler);
        ASSERT_TRUE(prefetch_container);
        EXPECT_EQ(
            prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);
        request_handler = serving_handle.CreateRequestHandler().first;
        ASSERT_TRUE(request_handler);
        break;

      // Call the PrefetchRequestHandler returned by CreateRequestHandler().
      case Event::kRequestHandler: {
        ASSERT_TRUE(request_handler);  // NOLINT(bugprone-use-after-move)
        ASSERT_FALSE(serving_url_loader_client);

        serving_url_loader_client =
            std::make_unique<PrefetchTestURLLoaderClient>();
        serving_url_loader_client->SetAutoDraining(false);

        // NOLINT(bugprone-use-after-move)
        std::move(request_handler)
            .Run(serving_request,
                 serving_url_loader_client->BindURLloaderAndGetReceiver(),
                 serving_url_loader_client->BindURLLoaderClientAndGetRemote());
        break;
      }

      // Disconnect `serving_url_loader_client`.
      case Event::kDisconnectServingClient:
        ASSERT_TRUE(serving_url_loader_client);
        serving_url_loader_client->DisconnectMojoPipes();
        break;

      // Completely read the body mojo pipe.
      case Event::kCompleteBody: {
        if (body_size == BodySize::kLarge) {
          // The body is sufficiently large to fill the data pipes and thus the
          // producer should still have pending data to write before
          // `StartDraining()`.
          EXPECT_FALSE(producer_completed);
        }
        // Wait until the URLLoaderClient completion.
        // `base::RunLoop().RunUntilIdle()` is not sufficient here, because
        // `mojo::DataPipeProducer` uses thread pool.
        serving_url_loader_client->StartDraining();
        task_environment()->RunUntilIdle();
        EXPECT_TRUE(producer_completed);
        break;
      }

      case Event::kSecondClient:
        ASSERT_TRUE(prefetch_container);
        EXPECT_EQ(
            prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);

        // The second request is servable if the body data pipe is finished and
        // the whole body fits within the data pipe tee size limit.
        if (!done.count(Event::kPrefetchOnComplete) ||
            body_size == BodySize::kLarge) {
          // Not servable.
          ASSERT_FALSE(serving_handle2.CreateRequestHandler().first);
        } else {
          // As the first client is already served, the body pipe producer
          // should be also completed.
          EXPECT_TRUE(producer_completed);

          auto request_handler2 = serving_handle2.CreateRequestHandler().first;
          ASSERT_TRUE(request_handler2);

          auto serving_url_loader_client2 =
              std::make_unique<PrefetchTestURLLoaderClient>();

          std::move(request_handler2)
              .Run(serving_request,
                   serving_url_loader_client2->BindURLloaderAndGetReceiver(),
                   serving_url_loader_client2
                       ->BindURLLoaderClientAndGetRemote());

          task_environment()->RunUntilIdle();
          serving_url_loader_client2->DisconnectMojoPipes();

          EXPECT_TRUE(
              serving_url_loader_client2->completion_status().has_value());
          EXPECT_EQ(serving_url_loader_client2->body_content().size(),
                    content.size());
          EXPECT_EQ(serving_url_loader_client2->body_content(), content);
        }
        break;

      case Event::kDestructPrefetchContainer:
        ASSERT_TRUE(prefetch_container);
        prefetch_container.reset();
        break;
    }
    done.insert(event);

    task_environment()->RunUntilIdle();

    // `PrefetchResponseReader` should be kept alive as long as
    // `PrefetchContainer` is alive or serving URLLoaderClients are not
    // finished.
    // The second client is not alive here because it is created and finished
    // within `kSecondClient`.
    EXPECT_EQ(!!weak_response_reader,
              !done.count(Event::kDisconnectServingClient) ||
                  !done.count(Event::kDestructPrefetchContainer));

    // `PrefetchStreamingURLLoader` is kept alive until prefetching is
    // completed.
    EXPECT_EQ(!!weak_streaming_loader, !done.count(Event::kPrefetchOnComplete));

    if (done.count(Event::kPrefetchOnComplete) &&
        done.count(Event::kCompleteBody)) {
      EXPECT_TRUE(producer_completed);
    }
    if (done.count(Event::kRequestHandler)) {
      EXPECT_EQ(serving_url_loader_client->completion_status().has_value(),
                done.count(Event::kPrefetchOnComplete));
    }
    if (done.count(Event::kCompleteBody)) {
      EXPECT_EQ(serving_url_loader_client->body_content().size(),
                content.size());
      EXPECT_EQ(serving_url_loader_client->body_content(), content);
    }
  }
}

TEST_P(PrefetchContainerTest, SpeculationRulesTagsAddedToRequestHeader) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/referrer"));

  auto request = MakeInitialResourceRequestForPrefetch(
      *CreateSpeculationRulesPrefetchRequest(
          GURL("https://test.com"),
          {.speculation_rules_tags = SpeculationRulesTags({"tag1", "tag2"})}),
      /*is_decoy=*/false);
  EXPECT_TRUE(request->headers.GetHeader(blink::kSecSpeculationTagsHeaderName)
                  .has_value());
  EXPECT_EQ(
      request->headers.GetHeader(blink::kSecSpeculationTagsHeaderName).value(),
      "\"tag1\", \"tag2\"");
}

TEST_P(PrefetchContainerTest, CrossSitePrefetchContainerNoSpeculationTag) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://other.com/referrer"));

  auto prefetch_request = CreateSpeculationRulesPrefetchRequest(
      GURL("https://test.com"),
      {.speculation_rules_tags = SpeculationRulesTags({"tag1", "tag2"})});
  EXPECT_TRUE(prefetch_request->IsCrossOriginRequest(
      url::Origin::Create(prefetch_request->key().url())));

  // Cross-site Speculation rules prefetch should not contain tag in the header.
  auto request = MakeInitialResourceRequestForPrefetch(*prefetch_request,
                                                       /*is_decoy=*/false);
  EXPECT_FALSE(request->headers.GetHeader(blink::kSecSpeculationTagsHeaderName)
                   .has_value());
}

TEST_P(PrefetchContainerTest, SpeculationRulesNoTagAddedToRequestHeader) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/referrer"));
  auto request = MakeInitialResourceRequestForPrefetch(
      *CreateSpeculationRulesPrefetchRequest(GURL("https://test.com"), {}),
      /*is_decoy=*/false);
  EXPECT_TRUE(request->headers.GetHeader(blink::kSecSpeculationTagsHeaderName)
                  .has_value());
  EXPECT_EQ(
      request->headers.GetHeader(blink::kSecSpeculationTagsHeaderName).value(),
      "null");
}

TEST_P(PrefetchContainerTest, PrivacyHeaders) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {blink::features::kGlobalPrivacyControlApi,
       blink::features::kGlobalPrivacyControlAlwaysSample},
      {});
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/referrer"));

  // By default, neither Sec-GPC nor DNT is set.
  {
    auto request = MakeInitialResourceRequestForPrefetch(
        *CreateSpeculationRulesPrefetchRequest(GURL("https://test.com"), {}),
        /*is_decoy=*/false);
    EXPECT_FALSE(
        request->headers.HasHeader(blink::kGlobalPrivacyControlHeader));
    EXPECT_FALSE(request->headers.HasHeader(blink::kDoNotTrackHeader));
    histogram_tester().ExpectTotalCount(
        "Network.GlobalPrivacyControlSource.Subsampled", 0);
  }

  // Enable GPC and DNT in the WebContents's RendererPreferences.
  web_contents()
      ->GetMutableRendererPrefs()
      ->is_global_privacy_control_setting_enabled = true;
  web_contents()->GetMutableRendererPrefs()->enable_do_not_track = true;
  {
    auto request = MakeInitialResourceRequestForPrefetch(
        *CreateSpeculationRulesPrefetchRequest(GURL("https://test.com"), {}),
        /*is_decoy=*/false);
    EXPECT_EQ(request->headers.GetHeader(blink::kGlobalPrivacyControlHeader),
              std::optional<std::string>("1"));
    EXPECT_EQ(request->headers.GetHeader(blink::kDoNotTrackHeader),
              std::optional<std::string>("1"));
    histogram_tester().ExpectUniqueSample(
        "Network.GlobalPrivacyControlSource.Subsampled",
        blink::GPCSignalSourceType::kPrefetch, 1);
  }

  // Disabling the `kPrefetchPrivacyHeaders` killswitch suppresses the headers.
  {
    base::test::ScopedFeatureList disable_killswitch;
    disable_killswitch.InitAndDisableFeature(features::kPrefetchPrivacyHeaders);
    auto request = MakeInitialResourceRequestForPrefetch(
        *CreateSpeculationRulesPrefetchRequest(GURL("https://test.com"), {}),
        /*is_decoy=*/false);
    EXPECT_FALSE(
        request->headers.HasHeader(blink::kGlobalPrivacyControlHeader));
    EXPECT_FALSE(request->headers.HasHeader(blink::kDoNotTrackHeader));
  }

  // Reset the WebContents's RendererPreferences so that the following cases
  // exercise the `UpdateRendererPreferencesForWorkerHelper()` fallback.
  web_contents()
      ->GetMutableRendererPrefs()
      ->is_global_privacy_control_setting_enabled = false;
  web_contents()->GetMutableRendererPrefs()->enable_do_not_track = false;

  class PrivacyHeadersTestContentBrowserClient
      : public TestContentBrowserClient {
   public:
    PrivacyHeadersTestContentBrowserClient() {
      old_browser_client_ = SetBrowserClientForTesting(this);
    }
    ~PrivacyHeadersTestContentBrowserClient() override {
      EXPECT_EQ(this, SetBrowserClientForTesting(old_browser_client_));
    }

    void UpdateRendererPreferencesForWorker(
        BrowserContext* browser_context,
        blink::RendererPreferences* out_prefs) override {
      out_prefs->is_global_privacy_control_setting_enabled = true;
      out_prefs->enable_do_not_track = true;
    }

   private:
    raw_ptr<ContentBrowserClient> old_browser_client_ = nullptr;
  };
  PrivacyHeadersTestContentBrowserClient test_browser_client;

  // Browser-initiated prefetches without a RenderFrameHost use
  // `UpdateRendererPreferencesForWorker()`.
  {
    auto request = MakeInitialResourceRequestForPrefetch(
        *CreateBrowserContextPrefetchRequest(GURL("https://test.com")),
        /*is_decoy=*/false);
    EXPECT_EQ(request->headers.GetHeader(blink::kGlobalPrivacyControlHeader),
              std::optional<std::string>("1"));
    EXPECT_EQ(request->headers.GetHeader(blink::kDoNotTrackHeader),
              std::optional<std::string>("1"));
    histogram_tester().ExpectUniqueSample(
        "Network.GlobalPrivacyControlSource.Subsampled",
        blink::GPCSignalSourceType::kPrefetch, 2);
  }

  // Renderer-initiated prefetches whose initiator RenderFrameHost has been
  // detached also fall back to `UpdateRendererPreferencesForWorker()`.
  {
    auto* subframe_rfh = static_cast<RenderFrameHostImpl*>(
        RenderFrameHostTester::For(main_rfh())->AppendChild("subframe"));
    auto detached_rfh_prefetch_request =
        PrefetchRequest::CreateRendererInitiated(
            *subframe_rfh, subframe_rfh->GetDocumentToken(),
            GURL("https://test.com"),
            PrefetchType(PreloadingTriggerType::kSpeculationRule,
                         /*use_prefetch_proxy=*/true,
                         blink::mojom::SpeculationEagerness::kImmediate),
            blink::mojom::Referrer(),
            /*speculation_rules_tags=*/std::nullopt,
            /*no_vary_search_hint=*/std::nullopt, /*priority=*/std::nullopt,
            /*prefetch_document_manager=*/nullptr,
            PreloadPipelineInfo::Create(
                /*planned_max_preloading_type=*/PreloadingType::kPrefetch));
    RenderFrameHostTester::For(subframe_rfh)->Detach();
    ASSERT_FALSE(detached_rfh_prefetch_request->GetRendererInitiatorInfo()
                     ->GetRenderFrameHost());

    auto request = MakeInitialResourceRequestForPrefetch(
        *detached_rfh_prefetch_request, /*is_decoy=*/false);
    EXPECT_EQ(request->headers.GetHeader(blink::kGlobalPrivacyControlHeader),
              std::optional<std::string>("1"));
    EXPECT_EQ(request->headers.GetHeader(blink::kDoNotTrackHeader),
              std::optional<std::string>("1"));
    histogram_tester().ExpectUniqueSample(
        "Network.GlobalPrivacyControlSource.Subsampled",
        blink::GPCSignalSourceType::kPrefetch, 3);
  }
}

TEST_P(PrefetchContainerTest, SpeculationRulesPrefetchSetsRequestInitiator) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/referrer"));
  auto request = MakeInitialResourceRequestForPrefetch(
      *CreateSpeculationRulesPrefetchRequest(GURL("https://test.com"), {}),
      /*is_decoy=*/false);
  EXPECT_EQ(request->request_initiator,
            url::Origin::Create(GURL("https://test.com")));
  EXPECT_TRUE(request->is_outermost_main_frame);
}

TEST_P(PrefetchContainerTest, EmbedderPrefetchSetsRequestInitiator) {
  auto request = MakeInitialResourceRequestForPrefetch(
      *CreateBrowserContextPrefetchRequest(
          GURL("https://test.com"),
          /*additional_headers=*/{},
          /*should_append_variations_header=*/true,
          /*referring_origin=*/
          url::Origin::Create(GURL("https://embedder.com"))),
      /*is_decoy=*/false);
  EXPECT_EQ(request->request_initiator,
            url::Origin::Create(GURL("https://embedder.com")));
  EXPECT_TRUE(request->is_outermost_main_frame);
}

TEST_P(PrefetchContainerTest, EmbedderPrefetchWithoutOriginRequestInitiator) {
  auto request = MakeInitialResourceRequestForPrefetch(
      *CreateBrowserContextPrefetchRequest(
          GURL("https://test.com"),
          /*additional_headers=*/{},
          /*should_append_variations_header=*/true,
          /*referring_origin=*/std::nullopt),
      /*is_decoy=*/false);
  EXPECT_EQ(request->request_initiator, std::nullopt);
  EXPECT_TRUE(request->is_outermost_main_frame);
}

TEST_P(PrefetchContainerTest, RedirectUpdatesNavigationRedirectChain) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/referrer"));

  auto prefetch_container = CreateSpeculationRulesPrefetchContainer(
      GURL("https://test.com/prefetch"));
  prefetch_container->SimulatePrefetchEligibleForTest();
  prefetch_container->SimulatePrefetchStartedForTest();

  EXPECT_EQ(prefetch_container->GetResourceRequest()->navigation_redirect_chain,
            std::vector<GURL>({GURL("https://test.com/prefetch")}));

  prefetch_container->SimulatePrefetchRedirectedForTest(
      GURL("https://other.com/redirect"));

  EXPECT_EQ(prefetch_container->GetResourceRequest()->navigation_redirect_chain,
            std::vector<GURL>({GURL("https://test.com/prefetch"),
                               GURL("https://other.com/redirect")}));
}

TEST_P(PrefetchContainerTest, SpeculationRulesPrefetchSetsClientSecurityState) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://test.com/referrer"));
  auto request = MakeInitialResourceRequestForPrefetch(
      *CreateSpeculationRulesPrefetchRequest(GURL("https://test.com"), {}),
      /*is_decoy=*/false);
  ASSERT_TRUE(request->trusted_params);
  ASSERT_TRUE(request->trusted_params->client_security_state);
  EXPECT_EQ(request->trusted_params->client_security_state,
            static_cast<RenderFrameHostImpl*>(main_rfh())
                ->BuildClientSecurityStateForNavigationalPreloading());
}

TEST_P(PrefetchContainerTest, EmbedderPrefetchDoesNotSetClientSecurityState) {
  auto request = MakeInitialResourceRequestForPrefetch(
      *CreateBrowserContextPrefetchRequest(
          GURL("https://test.com"),
          /*additional_headers=*/{},
          /*should_append_variations_header=*/true,
          /*referring_origin=*/
          url::Origin::Create(GURL("https://embedder.com"))),
      /*is_decoy=*/false);
  ASSERT_TRUE(request->trusted_params);
  EXPECT_FALSE(request->trusted_params->client_security_state);
}

class TestPrefetchContainerObserver final : public PrefetchContainerObserver {
 public:
  explicit TestPrefetchContainerObserver(base::OnceClosure callback)
      : callback_(std::move(callback)) {
    CHECK(callback_);
  }
  ~TestPrefetchContainerObserver() override = default;

  bool IsNotified() const { return !callback_; }

 private:
  void OnWillBeDestroyed(const PrefetchContainer& prefetch_container) override {
  }
  // This uses `OnGotInitialEligibility()` as an example of the `Observer` calls
  // in general.
  void OnGotInitialEligibility(
      const PrefetchContainer& prefetch_container) override {
    std::move(callback_).Run();
  }
  void OnDeterminedHead(const PrefetchContainer& prefetch_container) override {}
  void OnPrefetchCompletedOrFailed(
      const PrefetchContainer& prefetch_container) override {}

  base::OnceClosure callback_;
};

// Tests that:
// - Observers removed during notification do not get notified of the current
//   event, if not already notified.
// - Observers added during notification do not get notified of the current
//   event.
TEST_P(PrefetchContainerTest, ObserverAddedDuringNotification) {
  auto prefetch_container =
      CreateSpeculationRulesPrefetchContainer(GURL("https://test.com"));

  TestPrefetchContainerObserver observer_added_during_notification(
      base::DoNothing());
  TestPrefetchContainerObserver observer_removed_during_notification(
      base::DoNothing());
  TestPrefetchContainerObserver observer(base::BindLambdaForTesting([&]() {
    prefetch_container->AddObserver(&observer_added_during_notification);
    prefetch_container->RemoveObserver(&observer_removed_during_notification);
  }));
  prefetch_container->AddObserver(&observer);
  prefetch_container->AddObserver(&observer_removed_during_notification);

  // Trigger the observer call.
  prefetch_container->SimulatePrefetchEligibleForTest();

  // Check that the observers are not notified.
  ASSERT_TRUE(observer.IsNotified());
  EXPECT_FALSE(observer_added_during_notification.IsNotified());
  EXPECT_FALSE(observer_removed_during_notification.IsNotified());

  // Cleanup.
  prefetch_container->RemoveObserver(&observer);
  prefetch_container->RemoveObserver(&observer_added_during_notification);
}

INSTANTIATE_TEST_SUITE_P(,
                         PrefetchContainerTest,
                         testing::ValuesIn(PrefetchRearchParam::Params()));

std::vector<std::vector<Event>> ValidEventPermutations(bool has_second_client) {
  std::vector<Event> events({
      Event::kPrefetchOnComplete,
      Event::kCreateRequestHandler,
      Event::kRequestHandler,
      Event::kDisconnectServingClient,
      Event::kCompleteBody,
      Event::kDestructPrefetchContainer,
  });
  if (has_second_client) {
    events.push_back(Event::kSecondClient);
  }

  std::vector<std::vector<Event>> params;
  do {
    const auto it_prefetch_on_complete =
        std::find(events.begin(), events.end(), Event::kPrefetchOnComplete);
    const auto it_create_request_handler =
        std::find(events.begin(), events.end(), Event::kCreateRequestHandler);
    const auto it_request_handler =
        std::find(events.begin(), events.end(), Event::kRequestHandler);
    const auto it_disconnect_serving_client = std::find(
        events.begin(), events.end(), Event::kDisconnectServingClient);
    const auto it_complete_body =
        std::find(events.begin(), events.end(), Event::kCompleteBody);
    const auto it_destruct_prefetch_container = std::find(
        events.begin(), events.end(), Event::kDestructPrefetchContainer);

    // Ordering requirements due to direct data dependencies:

    // `kCreateRequestHandler` -> `kRequestHandler` (`request_handler`)
    if (it_create_request_handler > it_request_handler) {
      continue;
    }
    // `kRequestHandler` -> `kDisconnectServingClient`
    // (`serving_url_loader_client`)
    if (it_request_handler > it_disconnect_serving_client) {
      continue;
    }
    // `kCreateRequestHandler` -> `kDestructPrefetchContainer`
    // (`prefetch_container`)
    if (it_create_request_handler > it_destruct_prefetch_container) {
      continue;
    }
    // `kRequestHandler` -> `kCompleteBody` (body data pipe)
    if (it_request_handler > it_complete_body) {
      continue;
    }

    // `kPrefetchOnComplete` -> `kCompleteBody` and successful
    // `kDisconnectServingClient` (prefetch completion)
    if (it_prefetch_on_complete > it_complete_body) {
      continue;
    }
    if (it_prefetch_on_complete > it_disconnect_serving_client) {
      continue;
    }

    if (has_second_client) {
      const auto it_second_client =
          std::find(events.begin(), events.end(), Event::kSecondClient);

      // `kPrefetchOnComplete` -> `kSecondClient` ->
      // `kDestructPrefetchContainer`
      if (it_prefetch_on_complete > it_second_client ||
          it_second_client > it_destruct_prefetch_container) {
        continue;
      }

      // `kCreateRequestHandler` -> `kSecondClient` (the second request
      // starts after the first request, but doesn't necessarily complete
      // subsequent steps after those of the first request).
      if (it_create_request_handler > it_second_client) {
        continue;
      }
    }

    params.push_back(events);
  } while (std::next_permutation(events.begin(), events.end()));

  // Make sure some particular sequences are tested, where:

  if (!has_second_client) {
    // - `PrefetchContainer` is destructed before prefetch is completed:
    CHECK(std::ranges::contains(
        params,
        std::vector<Event>{Event::kCreateRequestHandler, Event::kRequestHandler,
                           Event::kDestructPrefetchContainer,
                           Event::kPrefetchOnComplete, Event::kCompleteBody,
                           Event::kDisconnectServingClient}));

    // - `PrefetchContainer` is destructed before PrefetchRequestHandler is
    // invoked and prefetch is completed:
    CHECK(std::ranges::contains(
        params,
        std::vector<Event>{
            Event::kCreateRequestHandler, Event::kDestructPrefetchContainer,
            Event::kRequestHandler, Event::kPrefetchOnComplete,
            Event::kCompleteBody, Event::kDisconnectServingClient}));

    // - `PrefetchContainer` is destructed before PrefetchRequestHandler is
    // invoked but after prefetch is completed:
    CHECK(std::ranges::contains(
        params, std::vector<Event>{
                    Event::kPrefetchOnComplete, Event::kCreateRequestHandler,
                    Event::kDestructPrefetchContainer, Event::kRequestHandler,
                    Event::kCompleteBody, Event::kDisconnectServingClient}));
  }

  return params;
}

INSTANTIATE_TEST_SUITE_P(
    SingleClient,
    PrefetchContainerLifetimeTest,
    testing::Combine(testing::ValuesIn(PrefetchRearchParam::Params()),
                     testing::ValuesIn(ValidEventPermutations(false)),
                     testing::Values(BodySize::kSmall, BodySize::kLarge)));

INSTANTIATE_TEST_SUITE_P(
    TwoClients,
    PrefetchContainerLifetimeTest,
    testing::Combine(testing::ValuesIn(PrefetchRearchParam::Params()),
                     testing::ValuesIn(ValidEventPermutations(true)),
                     testing::Values(BodySize::kSmall)));

}  // namespace content
