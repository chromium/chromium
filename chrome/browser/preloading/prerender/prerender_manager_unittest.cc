// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/preloading/prerender/prerender_manager.h"

#include <memory>
#include <string>

#include "base/feature_list.h"
#include "base/metrics/field_trial.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/after_startup_task_utils.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/preloading/chrome_preloading.h"
#include "chrome/browser/preloading/preloading_features.h"
#include "chrome/browser/preloading/prerender/prerender_utils.h"
#include "chrome/browser/preloading/prerender/prewarm_tab_helper.h"
#include "chrome/browser/preloading/prerender/search_preload_progress_service.h"
#include "chrome/browser/preloading/prerender/search_preload_progress_service_factory.h"
#include "chrome/browser/preloading/scoped_prewarm_feature_list.h"
#include "chrome/browser/preloading/search_preload/search_preload_features.h"
#include "chrome/browser/preloading/search_preload/search_preload_pipeline_manager.h"
#include "chrome/browser/preloading/search_preload/search_preload_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory_test_util.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/google/core/common/search_host_override.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/page_load_metrics/google/browser/search_preload_process_data.h"
#include "components/page_load_metrics/google/browser/search_prewarm_outcome.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/default_search_manager.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_data_util.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/preloading_data.h"
#include "content/public/browser/prerender_handle.h"
#include "content/public/browser/prerender_host_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/preloading_test_util.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/web_contents_tester.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/search_engines_data/resources/definitions/prepopulated_engines.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/android/preloading/android_prerender_manager.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "components/account_id/account_id.h"
#include "components/user_manager/scoped_user_manager.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {

class PrerenderManagerTest : public ChromeRenderViewHostTestHarness {
 public:
  PrerenderManagerTest(const PrerenderManagerTest&) = delete;
  PrerenderManagerTest& operator=(const PrerenderManagerTest&) = delete;
  PrerenderManagerTest()
      : ChromeRenderViewHostTestHarness(
            content::BrowserTaskEnvironment::REAL_IO_THREAD),
        prerender_helper_(
            base::BindRepeating(&PrerenderManagerTest::GetActiveWebContents,
                                base::Unretained(this))) {
    reuse_feature_list_.InitAndEnableFeatureWithParameters(
        features::kPrerender2ReuseHost, {{"reuse_search_host", "true"}});
  }

  void SetUp() override {
    prerender_helper_.RegisterServerRequestMonitor(&test_server_);
    ASSERT_TRUE(test_server_.Start());
    ChromeRenderViewHostTestHarness::SetUp();

    // Set up TemplateURLService for search prerendering.
    TemplateURLServiceFactoryTestUtil factory_util(profile());
    factory_util.VerifyLoad();

    TemplateURLData template_url_data;
    template_url_data.SetURL(GetUrl(search_site() + "?q={searchTerms}").spec());
    factory_util.model()->SetUserSelectedDefaultSearchProvider(
        factory_util.model()->Add(
            std::make_unique<TemplateURL>(template_url_data)));

    PrerenderManager::CreateForWebContents(GetActiveWebContents());
    ASSERT_TRUE(PrerenderManager::FromWebContents(web_contents()));
    web_contents_delegate_ =
        std::make_unique<content::test::ScopedPrerenderWebContentsDelegate>(
            *web_contents());
  }

  content::WebContents* GetActiveWebContents() { return web_contents(); }

  GURL GetSearchSuggestionUrl(const std::string& original_query,
                              const std::string& search_terms) {
    return GetUrl(search_site() + "?q=" + search_terms +
                  "&oq=" + original_query);
  }

  GURL GetCanonicalSearchUrl(const GURL& search_suggestion_url) {
    GURL canonical_search_url;
    EXPECT_TRUE(HasCanonicalPreloadingOmniboxSearchURL(
        search_suggestion_url, profile(), &canonical_search_url));
    return canonical_search_url;
  }

  content::WebContentsTester* web_contents_tester() {
    return content::WebContentsTester::For(web_contents());
  }

 protected:
  GURL GetUrl(const std::string& path) { return test_server_.GetURL(path); }

  PrerenderManager* prerender_manager() {
    return PrerenderManager::FromWebContents(web_contents());
  }

  content::test::PrerenderTestHelper& prerender_helper() {
    return prerender_helper_;
  }

  content::PreloadingFailureReason ToPreloadingFailureReason(
      PrerenderPredictionStatus status) {
    return static_cast<content::PreloadingFailureReason>(
        static_cast<int>(status) +
        static_cast<int>(content::PreloadingFailureReason::
                             kPreloadingFailureReasonContentEnd));
  }

  content::PreloadingAttempt* TriggerDirectUrlInputPrerender(
      const GURL& prerendering_url) {
    auto* preloading_data = content::PreloadingData::GetOrCreateForWebContents(
        GetActiveWebContents());
    content::PreloadingURLMatchCallback same_url_matcher =
        content::PreloadingData::GetSameURLMatcher(prerendering_url);
    content::PreloadingAttempt* preloading_attempt =
        preloading_data->AddPreloadingAttempt(
            chrome_preloading_predictor::kOmniboxDirectURLInput,
            content::PreloadingType::kPrerender, same_url_matcher,
            GetActiveWebContents()
                ->GetPrimaryMainFrame()
                ->GetPageUkmSourceId());
    prerender_manager()->StartPrerenderDirectUrlInput(prerendering_url,
                                                      *preloading_attempt);
    return preloading_attempt;
  }

 private:
  static std::string search_site() { return "/title1.html"; }

  content::test::PrerenderTestHelper prerender_helper_;
  test::ScopedPrewarmFeatureList scoped_prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::kDisabled};
  base::test::ScopedFeatureList reuse_feature_list_;
  std::unique_ptr<content::test::ScopedPrerenderWebContentsDelegate>
      web_contents_delegate_;

  net::EmbeddedTestServer test_server_;
};

TEST_F(PrerenderManagerTest, StartCleanSearchSuggestionPrerender) {
  GURL prerendering_url = GetSearchSuggestionUrl("pre", "prerender");
  GURL canonical_url = GetCanonicalSearchUrl(prerendering_url);
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  prerender_manager()->StartPrerenderSearchResult(
      canonical_url, prerendering_url, /*attempt=*/nullptr);
  registry_observer.WaitForTrigger(prerendering_url);
  content::PrerenderHostId prerender_host_id =
      prerender_helper().GetHostForUrl(prerendering_url);
  EXPECT_TRUE(prerender_host_id);
}

// Tests that the old prerender will be destroyed when starting prerendering a
// different search result.
TEST_F(PrerenderManagerTest, StartNewSuggestionPrerender) {
  GURL prerendering_url1 = GetSearchSuggestionUrl("pre", "prefetch");
  GURL canonical_url1 = GetCanonicalSearchUrl(prerendering_url1);
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  prerender_manager()->StartPrerenderSearchResult(
      canonical_url1, prerendering_url1, /*attempt=*/nullptr);

  registry_observer.WaitForTrigger(prerendering_url1);
  content::PrerenderHostId prerender_host_id1 =
      prerender_helper().GetHostForUrl(prerendering_url1);
  ASSERT_TRUE(prerender_host_id1);
  content::FrameTreeNodeId prerender_frame_tree_node_id1 =
      prerender_helper()
          .GetPrerenderedMainFrameHost(prerender_host_id1)
          ->GetFrameTreeNodeId();
  ASSERT_TRUE(prerender_frame_tree_node_id1);
  content::test::PrerenderHostObserver host_observer(*GetActiveWebContents(),
                                                     prerender_host_id1);
  GURL prerendering_url2 = GetSearchSuggestionUrl("prer", "prerender");
  GURL canonical_url2 = GetCanonicalSearchUrl(prerendering_url2);
  prerender_manager()->StartPrerenderSearchResult(
      canonical_url2, prerendering_url2, /*attempt=*/nullptr);
  host_observer.WaitForDestroyed();
  registry_observer.WaitForTrigger(prerendering_url2);
  EXPECT_TRUE(prerender_manager()->HasSearchResultPagePrerendered());
  EXPECT_EQ(canonical_url2,
            prerender_manager()->GetPrerenderCanonicalSearchURLForTesting());
  content::PrerenderHostId prerender_host_id2 =
      prerender_helper().GetHostForUrl(prerendering_url2);
  content::FrameTreeNodeId prerender_frame_tree_node_id2 =
      prerender_helper()
          .GetPrerenderedMainFrameHost(prerender_host_id2)
          ->GetFrameTreeNodeId();
  // Search prerender reuses existing frames, so `FrameTreeNodeId`s should be
  // the same, while `PrerenderHostId`s should be different.
  EXPECT_EQ(prerender_frame_tree_node_id1, prerender_frame_tree_node_id2);
  EXPECT_NE(prerender_host_id1, prerender_host_id2);
}

// Tests that the old prerender is not destroyed when starting prerendering the
// same search suggestion.
TEST_F(PrerenderManagerTest, StartSameSuggestionPrerender) {
  GURL prerendering_url1 = GetSearchSuggestionUrl("pre", "prerender");
  GURL canonical_url = GetCanonicalSearchUrl(prerendering_url1);
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  prerender_manager()->StartPrerenderSearchResult(
      canonical_url, prerendering_url1, /*attempt=*/nullptr);
  registry_observer.WaitForTrigger(prerendering_url1);
  content::PrerenderHostId prerender_host_id1 =
      prerender_helper().GetHostForUrl(prerendering_url1);
  EXPECT_TRUE(prerender_host_id1);
  GURL prerendering_url2 = GetSearchSuggestionUrl("prer", "prerender");
  prerender_manager()->StartPrerenderSearchResult(
      canonical_url, prerendering_url2, /*attempt=*/nullptr);
  EXPECT_TRUE(prerender_manager()->HasSearchResultPagePrerendered());

  // The created prerender for `prerendering_url1` still exists, so the
  // prerender_host_id should be the same.
  content::PrerenderHostId prerender_host_id2 =
      prerender_helper().GetHostForUrl(prerendering_url2);
  EXPECT_EQ(prerender_host_id2, prerender_host_id1);
}

TEST_F(PrerenderManagerTest, StartCleanPrerenderDirectUrlInput) {
  GURL prerendering_url = GetUrl("/foo");
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());

  TriggerDirectUrlInputPrerender(prerendering_url);
  registry_observer.WaitForTrigger(prerendering_url);
  content::PrerenderHostId prerender_host_id =
      prerender_helper().GetHostForUrl(prerendering_url);
  EXPECT_TRUE(prerender_host_id);
}

TEST_F(PrerenderManagerTest, StartPrerenderDirectUrlInputDisabledByFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kOmniboxDuiPrerendering);

  GURL prerendering_url = GetUrl("/foo");
  auto* preloading_data = content::PreloadingData::GetOrCreateForWebContents(
      GetActiveWebContents());
  content::PreloadingAttempt* preloading_attempt =
      preloading_data->AddPreloadingAttempt(
          chrome_preloading_predictor::kOmniboxDirectURLInput,
          content::PreloadingType::kPrerender,
          content::PreloadingData::GetSameURLMatcher(prerendering_url),
          GetActiveWebContents()->GetPrimaryMainFrame()->GetPageUkmSourceId());

  auto handle = prerender_manager()->StartPrerenderDirectUrlInput(
      prerendering_url, *preloading_attempt);
  EXPECT_FALSE(handle);
}

TEST_F(PrerenderManagerTest,
       StartPrerenderDirectUrlInputDisabledInOffTheRecord) {
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(otr_profile);

  std::unique_ptr<content::WebContents> otr_web_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  content::test::ScopedPrerenderWebContentsDelegate otr_web_contents_delegate(
      *otr_web_contents);
  PrerenderManager::CreateForWebContents(otr_web_contents.get());
  auto* otr_prerender_manager =
      PrerenderManager::FromWebContents(otr_web_contents.get());
  ASSERT_TRUE(otr_prerender_manager);

  GURL prerendering_url = GetUrl("/foo");
  auto* preloading_data = content::PreloadingData::GetOrCreateForWebContents(
      otr_web_contents.get());
  content::PreloadingAttempt* preloading_attempt =
      preloading_data->AddPreloadingAttempt(
          chrome_preloading_predictor::kOmniboxDirectURLInput,
          content::PreloadingType::kPrerender,
          content::PreloadingData::GetSameURLMatcher(prerendering_url),
          otr_web_contents->GetPrimaryMainFrame()->GetPageUkmSourceId());

  auto handle = otr_prerender_manager->StartPrerenderDirectUrlInput(
      prerendering_url, *preloading_attempt);
  EXPECT_FALSE(handle);
  EXPECT_EQ(content::test::PreloadingAttemptAccessor(preloading_attempt)
                .GetTriggeringOutcome(),
            content::PreloadingTriggeringOutcome::kUnspecified);
}

// Test that the PreloadingTriggeringOutcome is set to kFailure when the DUI
// predictor suggests a different URL.
TEST_F(PrerenderManagerTest, StartNewPrerenderDirectUrlInput) {
  GURL prerendering_url = GetUrl("/foo");
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  content::PreloadingAttempt* preloading_attempt =
      TriggerDirectUrlInputPrerender(prerendering_url);
  registry_observer.WaitForTrigger(prerendering_url);
  content::PrerenderHostId prerender_host_id =
      prerender_helper().GetHostForUrl(prerendering_url);
  EXPECT_TRUE(prerender_host_id);
  content::test::PrerenderHostObserver host_observer(*GetActiveWebContents(),
                                                     prerender_host_id);
  GURL prerendering_url2 = GetUrl("/bar");
  TriggerDirectUrlInputPrerender(prerendering_url2);
  host_observer.WaitForDestroyed();
  registry_observer.WaitForTrigger(prerendering_url2);
  EXPECT_EQ(ToPreloadingFailureReason(PrerenderPredictionStatus::kCancelled),
            content::test::PreloadingAttemptAccessor(preloading_attempt)
                .GetFailureReason());
}

// TODO(https://crbug.com/334988071): Add all embedder triggers and make it
// mandatory when adding new triggers to PrerenderManager.
enum TriggerType {
  kDirectUrlInput = 0,
  kSearchSuggestion = 1,
};

class PrerenderManagerBasicRequirementTest
    : public testing::WithParamInterface<TriggerType>,
      public PrerenderManagerTest {
 public:
  static std::string DescribeParams(
      const testing::TestParamInfo<ParamType>& info) {
    switch (info.param) {
      case kDirectUrlInput:
        return "DirectUrlInput";
      case kSearchSuggestion:
        return "SearchSuggestion";
    }
  }

  content::PrerenderHostId StartPrerender() {
    content::test::PrerenderHostRegistryObserver registry_observer(
        *GetActiveWebContents());
    GURL prerendering_url;
    switch (GetParam()) {
      case kDirectUrlInput:
        prerendering_url = GetUrl("/foo");
        TriggerDirectUrlInputPrerender(prerendering_url);
        break;
      case kSearchSuggestion:
        prerendering_url = GetSearchSuggestionUrl("pre", "prerender");
        GURL canonical_url = GetCanonicalSearchUrl(prerendering_url);
        prerender_manager()->StartPrerenderSearchResult(
            canonical_url, prerendering_url, /*attempt=*/nullptr);
        break;
    }
    registry_observer.WaitForTrigger(prerendering_url);
    return prerender_helper().GetHostForUrl(prerendering_url);
  }

  std::string GetMetricSuffix() {
    switch (GetParam()) {
      case kDirectUrlInput:
        return prerender_utils::kDirectUrlInputMetricSuffix;
      case kSearchSuggestion:
        return prerender_utils::kDefaultSearchEngineMetricSuffix;
    }
    NOTREACHED();
  }

  // Navigates to another page that cannot be prerendered.
  void NavigateAway() {
    web_contents_tester()->NavigateAndCommit(GetUrl("/empty.html"));
  }
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    PrerenderManagerBasicRequirementTest,
    testing::Values(TriggerType::kDirectUrlInput,
                    TriggerType::kSearchSuggestion),
    PrerenderManagerBasicRequirementTest::DescribeParams);

// Tests that the PrerenderHandle is destroyed when the primary page changed.
TEST_P(PrerenderManagerBasicRequirementTest, NavigateAway) {
  base::HistogramTester histogram_tester;
  content::PrerenderHostId prerender_host_id = StartPrerender();
  ASSERT_TRUE(prerender_host_id);
  content::test::PrerenderHostObserver host_observer(*GetActiveWebContents(),
                                                     prerender_host_id);
  NavigateAway();
  host_observer.WaitForDestroyed();

  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_" +
          GetMetricSuffix(),
      /*kTriggerDestroyed*/ 16, 1);

  switch (GetParam()) {
    case kSearchSuggestion:
      EXPECT_FALSE(prerender_manager()->HasSearchResultPagePrerendered());
      break;
    default:
      return;
  }
}

class PrerenderManagerPrewarmTest : public PrerenderManagerTest {
 public:
  PrerenderManagerPrewarmTest() = default;
  ~PrerenderManagerPrewarmTest() override = default;

 private:
  test::ScopedPrewarmFeatureList scoped_prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::kEnabledWithNoTrigger};
};

TEST_F(PrerenderManagerPrewarmTest, StartPrewarmSearchResult) {
  TemplateURLServiceFactoryTestUtil factory_util(profile());
  TemplateURLService* model = factory_util.model();
  ASSERT_TRUE(model);
  TemplateURLData template_url_data;
  template_url_data.SetURL("https://search.example.com/?q={searchTerms}");
  model->SetUserSelectedDefaultSearchProvider(
      model->Add(std::make_unique<TemplateURL>(template_url_data)));

  const GURL prewarm_url("https://search.example.com/prewarm.html");
  ASSERT_TRUE(prewarm_url.is_valid());
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  // Prerender the prewarm page.
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  ASSERT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
  registry_observer.WaitForTrigger(prewarm_url);

  content::PrerenderHostId host_id =
      prerender_helper().GetPrewarmSearchResultHost(prewarm_url);
  content::RenderFrameHost* prewarm_rfh =
      prerender_helper().GetPrerenderedMainFrameHost(host_id);
  ASSERT_TRUE(prewarm_rfh);
  EXPECT_NE(page_load_metrics::SearchPreloadProcessData::Get(
                prewarm_rfh->GetProcess()),
            nullptr);

  // Prewarm page should not be found here as it's matcher was set as not
  // matching to any URL.
  content::PrerenderHostId prerender_host_id =
      prerender_helper().GetHostForUrl(prewarm_url);
  EXPECT_EQ(prerender_host_id, content::PrerenderHostId());
}

TEST_F(PrerenderManagerPrewarmTest,
       PrewarmPageCreatedAgainWhenRevalidateEnabled) {
  // Use same origin url as the test search URL so that it can be reused
  // by the search prerender.
  const GURL prewarm_url = GetUrl("/foo");
  ASSERT_TRUE(prewarm_url.is_valid());
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  // Prerender the prewarm page.
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
  registry_observer.WaitForTrigger(prewarm_url);

  // Trigger a new search prerender.
  GURL search_suggestion_url = GetSearchSuggestionUrl("pre", "prerender");
  GURL canonical_search_url = GetCanonicalSearchUrl(search_suggestion_url);

  prerender_manager()->StartPrerenderSearchResult(canonical_search_url,
                                                  search_suggestion_url,
                                                  /*attempt=*/nullptr);

  // Trying to prewarm again won't create a new prewarm page because we have a
  // prerender running right now.
  EXPECT_FALSE(prerender_manager()->MaybeStartPrewarmSearchResult());

  // Now cancel the search prerender.
  prerender_manager()->StopPrerenderSearchResult(canonical_search_url);

  // Trigger prewarm again and it should create a new prewarm page.
  EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
  registry_observer.WaitForTrigger(prewarm_url);
}

class PrerenderManagerPrewarmRevalidateDisabledTest
    : public PrerenderManagerPrewarmTest {
 public:
  PrerenderManagerPrewarmRevalidateDisabledTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        features::kPrewarm,
        {
            {"url", "https://search.example.com/prewarm.html"},
            {"throttle_prefetch", "true"},
            {"revalidate", "false"},
            {"throttle_user_navigation", "true"},
        });
  }
  ~PrerenderManagerPrewarmRevalidateDisabledTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(PrerenderManagerPrewarmRevalidateDisabledTest,
       PrewarmPageNotCreatedAgainWhenRevalidateDisabled) {
  // Use same origin url as the test search URL so that it can be reused
  // by the search prerender.
  const GURL prewarm_url = GetUrl("/foo");
  ASSERT_TRUE(prewarm_url.is_valid());
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  // Prerender the prewarm page.
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
  registry_observer.WaitForTrigger(prewarm_url);

  // Trigger a new search prerender, reusing the prewarm host.
  GURL search_suggestion_url = GetSearchSuggestionUrl("pre", "prerender");
  GURL canonical_search_url = GetCanonicalSearchUrl(search_suggestion_url);
  prerender_manager()->StartPrerenderSearchResult(canonical_search_url,
                                                  search_suggestion_url,
                                                  /*attempt=*/nullptr);

  // Cancel the search prerender.
  prerender_manager()->StopPrerenderSearchResult(canonical_search_url);

  // When revalidate is disabled, `search_prewarm_task_` is retained and
  // `MaybeStartPrewarmSearchResult()` returns false.
  EXPECT_TRUE(prerender_manager()->HasSearchPrewarmTaskForTesting());
  EXPECT_FALSE(prerender_manager()->MaybeStartPrewarmSearchResult());
}

TEST_F(PrerenderManagerPrewarmTest, SearchPrewarmTaskLifecycleObserver) {
  const GURL prewarm_url = GetUrl("/foo");
  ASSERT_TRUE(prewarm_url.is_valid());
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  auto* service = SearchPreloadProgressServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  EXPECT_FALSE(service->HasOnGoingSearchPrewarm());

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
  registry_observer.WaitForTrigger(prewarm_url);
  EXPECT_TRUE(service->HasOnGoingSearchPrewarm());

  // Simulate prewarm receiving headers via SearchPrewarmTask's observer.
  content::PrerenderHandle::Observer* observer =
      prerender_manager()->GetPrewarmObserverForTesting();
  ASSERT_TRUE(observer);
  observer->OnLifecycleStateChanged(
      content::PrerenderLifecycleStatus::kHTTPSuccessResponse);
  EXPECT_FALSE(service->HasOnGoingSearchPrewarm());
}

TEST_F(PrerenderManagerPrewarmTest,
       SearchPrewarmUnthrottlesOnWebContentsDestruction) {
  const GURL prewarm_url = GetUrl("/foo");
  ASSERT_TRUE(prewarm_url.is_valid());
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  auto* service = SearchPreloadProgressServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  EXPECT_FALSE(service->HasOnGoingSearchPrewarm());

  {
    content::test::PrerenderHostRegistryObserver registry_observer(
        *GetActiveWebContents());
    EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
    registry_observer.WaitForTrigger(prewarm_url);
  }
  EXPECT_TRUE(service->HasOnGoingSearchPrewarm());

  DeleteContents();
  EXPECT_FALSE(service->HasOnGoingSearchPrewarm());
}

TEST_F(PrerenderManagerPrewarmTest, PrewarmOutcome_Unused) {
  base::HistogramTester histogram_tester;
  const GURL prewarm_url = GetUrl("/foo");
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  {
    content::test::PrerenderHostRegistryObserver registry_observer(
        *GetActiveWebContents());
    EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
    registry_observer.WaitForTrigger(prewarm_url);
  }

  // Simulate prewarm receiving headers so it becomes ready.
  content::PrerenderHandle::Observer* observer =
      prerender_manager()->GetPrewarmObserverForTesting();
  ASSERT_TRUE(observer);
  observer->OnLifecycleStateChanged(
      content::PrerenderLifecycleStatus::kHTTPSuccessResponse);

  // Navigate to a page not reusing prewarm.
  web_contents_tester()->NavigateAndCommit(GetUrl("/empty.html"));
  histogram_tester.ExpectTotalCount(internal::kHistogramSearchPrewarmOutcome,
                                    0);

  // Destroy the WebContents to simulate tab exit.
  DeleteContents();

  histogram_tester.ExpectUniqueSample(
      internal::kHistogramSearchPrewarmOutcome,
      page_load_metrics::SearchPrewarmOutcome::kUnused, 1);
}

TEST_F(PrerenderManagerPrewarmTest, PrewarmOutcome_CancelledBeforeReady) {
  base::HistogramTester histogram_tester;
  const GURL prewarm_url = GetUrl("/foo");
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
  registry_observer.WaitForTrigger(prewarm_url);

  prerender_manager()->StopPrewarmSearchResultForTesting();

  histogram_tester.ExpectUniqueSample(
      internal::kHistogramSearchPrewarmOutcome,
      page_load_metrics::SearchPrewarmOutcome::kCancelledBeforeReady, 1);
}

TEST_F(PrerenderManagerPrewarmTest, PrewarmOutcome_FailedBeforeReady) {
  base::HistogramTester histogram_tester;
  const GURL prewarm_url = GetUrl("/foo");
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
  registry_observer.WaitForTrigger(prewarm_url);

  content::PrerenderHandle::Observer* observer =
      prerender_manager()->GetPrewarmObserverForTesting();
  ASSERT_TRUE(observer);
  observer->OnLifecycleStateChanged(
      content::PrerenderLifecycleStatus::kHttpBadResponse);

  histogram_tester.ExpectUniqueSample(
      internal::kHistogramSearchPrewarmOutcome,
      page_load_metrics::SearchPrewarmOutcome::kFailedBeforeReady, 1);
}

TEST_F(PrerenderManagerPrewarmTest, PrewarmOutcome_CancelledByNewPrewarm) {
  base::HistogramTester histogram_tester;
  const GURL prewarm_url = GetUrl("/foo");
  ASSERT_TRUE(prewarm_url.is_valid());
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
  registry_observer.WaitForTrigger(prewarm_url);

  // Simulate prewarm receiving headers so it becomes ready.
  content::PrerenderHandle::Observer* observer =
      prerender_manager()->GetPrewarmObserverForTesting();
  ASSERT_TRUE(observer);
  observer->OnLifecycleStateChanged(
      content::PrerenderLifecycleStatus::kHTTPSuccessResponse);

  // Trigger search prerender to reuse the prewarm host.
  GURL search_suggestion_url = GetSearchSuggestionUrl("pre", "prerender");
  GURL canonical_search_url = GetCanonicalSearchUrl(search_suggestion_url);
  prerender_manager()->StartPrerenderSearchResult(canonical_search_url,
                                                  search_suggestion_url,
                                                  /*attempt=*/nullptr);

  // Stop the search prerender. The prewarm handle is now invalid, but
  // search_prewarm_task_ is still held.
  prerender_manager()->StopPrerenderSearchResult(canonical_search_url);

  // Triggering another prewarm with revalidation will cancel the old prewarm
  // task.
  EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());

  histogram_tester.ExpectUniqueSample(
      internal::kHistogramSearchPrewarmOutcome,
      page_load_metrics::SearchPrewarmOutcome::kCancelledByNewPrewarm, 1);
}

TEST_F(PrerenderManagerPrewarmTest, PrewarmOutcome_DirectProcessReused) {
  base::HistogramTester histogram_tester;
  const GURL prewarm_url = GetUrl("/foo");
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
  registry_observer.WaitForTrigger(prewarm_url);

  // Tag primary process with SearchPreloadProcessData.
  page_load_metrics::SearchPreloadProcessData::GetOrCreate(
      main_rfh()->GetProcess());

  // Navigate to Google SRP and commit.
  GURL srp_url("https://www.google.com/search?q=prerender");
  web_contents_tester()->NavigateAndCommit(srp_url);

  histogram_tester.ExpectUniqueSample(
      internal::kHistogramSearchPrewarmOutcome,
      page_load_metrics::SearchPrewarmOutcome::kProcessReusedByPrimarySearch,
      1);
}

TEST_F(PrerenderManagerPrewarmTest,
       PrewarmOutcome_NonSearchNavigationThenSearchNavigation) {
  base::HistogramTester histogram_tester;
  const GURL prewarm_url = GetUrl("/foo");
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
  registry_observer.WaitForTrigger(prewarm_url);

  // Tag primary process with SearchPreloadProcessData.
  page_load_metrics::SearchPreloadProcessData::GetOrCreate(
      main_rfh()->GetProcess());

  // Navigate to non-SRP URL and commit.
  GURL non_srp_url("https://www.google.com/imghp");
  web_contents_tester()->NavigateAndCommit(non_srp_url);

  // Verify that the outcome is NOT recorded yet.
  histogram_tester.ExpectTotalCount(internal::kHistogramSearchPrewarmOutcome,
                                    0);

  // Navigate to Google SRP and commit in the same process.
  GURL srp_url("https://www.google.com/search?q=prerender");
  web_contents_tester()->NavigateAndCommit(srp_url);

  histogram_tester.ExpectUniqueSample(
      internal::kHistogramSearchPrewarmOutcome,
      page_load_metrics::SearchPrewarmOutcome::kProcessReusedByPrimarySearch,
      1);
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(PrerenderManagerPrewarmTest, StartPrewarmInKioskSessionForKioskMode) {
  base::HistogramTester histogram_tester;

  // Set up Kiosk user session.
  auto* user_manager = new ash::FakeChromeUserManager();
  user_manager::ScopedUserManager enabler{
      std::unique_ptr<user_manager::UserManager>(user_manager)};
  const AccountId account_id =
      AccountId::FromUserEmail("test-kiosk-app@localhost");
  user_manager->AddKioskWebAppUser(account_id);
  user_manager->LoginUser(account_id);

  const GURL prewarm_url(ChromeContentBrowserClient::GetPrewarmUrl());
  ASSERT_TRUE(prewarm_url.is_valid());
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  // Prerender the prewarm page.
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  EXPECT_FALSE(prerender_manager()->MaybeStartPrewarmSearchResult());

  // Verify that the correct decision was logged.
  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.PrewarmDecision",
      PrerenderManager::PrewarmDecision::kInKioskSession, 1);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(PrerenderManagerTest, PrewarmDisableOnStartup) {
  base::HistogramTester histogram_tester;
  bool was_complete = AfterStartupTaskUtils::IsBrowserStartupComplete();

  const GURL prewarm_url = GetUrl("/prewarm.html");
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  // Configure feature to disable on startup.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{features::kPrewarm,
        {{features::kPrewarmUrlOverride.name, prewarm_url.spec()}}},
       {features::kPrewarmDisableOnStartup, {}}},
      /*disabled_features=*/{});

  // Ensure startup is NOT complete.
  AfterStartupTaskUtils::UnsafeResetForTesting();
  ASSERT_FALSE(AfterStartupTaskUtils::IsBrowserStartupComplete());

  // Try to prewarm. It should be blocked.
  EXPECT_FALSE(prerender_manager()->MaybeStartPrewarmSearchResult());

  // Verify histogram.
  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.PrewarmDecision",
      PrerenderManager::PrewarmDecision::kDisabledOnStartup, 1);

  // Now mark startup as complete.
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  AfterStartupTaskUtils::SetBrowserStartupIsCompleteForTesting();
  ASSERT_TRUE(AfterStartupTaskUtils::IsBrowserStartupComplete());

  // Verify that the prerender was triggered.
  registry_observer.WaitForTrigger(GetUrl("/prewarm.html"));

  histogram_tester.ExpectBucketCount("Prerender.Experimental.PrewarmDecision",
                                     PrerenderManager::PrewarmDecision::kReady,
                                     1);

  // Restore startup state.
  if (was_complete) {
    AfterStartupTaskUtils::SetBrowserStartupIsCompleteForTesting();
  } else {
    AfterStartupTaskUtils::UnsafeResetForTesting();
  }
}

// Initializes `kPrewarm` and `kGoogleSearchHostOverride` before
// `ChromeRenderViewHostTestHarness` creates `BrowserTaskEnvironment`, and tears
// them down after teardown, avoiding TSAN data races on `base::FeatureList`.
class GoogleSearchHostOverridePrewarmFeatureMixin {
 protected:
  GoogleSearchHostOverridePrewarmFeatureMixin() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kPrewarm, {}},
         {google_util::kGoogleSearchHostOverride,
          {{google_util::kGoogleSearchHostOverrideHostname.name,
            "alt.google.com"}}}},
        {features::kPrewarmDisableOnStartup});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class PrerenderManagerGoogleSearchHostOverrideTest
    : private GoogleSearchHostOverridePrewarmFeatureMixin,
      public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    // Configure a non-Google default search provider pref before constructing
    // `TemplateURLService` so `Init()` does not load the built-in Google engine
    // and activate `kGoogleSearchHostOverride` during setup.
    TemplateURLData initial_dse;
    initial_dse.SetShortName(u"Initial");
    initial_dse.SetKeyword(u"initial");
    initial_dse.SetURL("http://127.0.0.1:8080/title1.html?q={searchTerms}");
    profile()->GetPrefs()->SetDict(
        DefaultSearchManager::kDefaultSearchProviderDataPrefName,
        TemplateURLDataToDictionary(initial_dse));

    TemplateURLServiceFactoryTestUtil factory_util(profile());

    PrerenderManager::CreateForWebContents(web_contents());
    ASSERT_TRUE(PrerenderManager::FromWebContents(web_contents()));
    web_contents_delegate_ =
        std::make_unique<content::test::ScopedPrerenderWebContentsDelegate>(
            *web_contents());
  }

  void TearDown() override {
    web_contents_delegate_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  PrerenderManager* prerender_manager() {
    return PrerenderManager::FromWebContents(web_contents());
  }

 private:
  std::unique_ptr<content::test::ScopedPrerenderWebContentsDelegate>
      web_contents_delegate_;
};

// Checks that trying to prewarm with a non-Google default search engine
// doesn't activate the Google search host override field trial.
TEST_F(PrerenderManagerGoogleSearchHostOverrideTest,
       PrewarmWithNonGoogleDSEDoesNotActivateGoogleSearchHostOverride) {
  base::HistogramTester histogram_tester;

  // The fixture's default search engine is a non-Google HTTP engine on a
  // non-default port.
  EXPECT_FALSE(prerender_manager()->MaybeStartPrewarmSearchResult());
  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.PrewarmDecision",
      PrerenderManager::PrewarmDecision::kNotSameOriginWithDSE, 1);

  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(google_util::kGoogleSearchHostOverride);
  ASSERT_TRUE(trial);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // Also test an HTTPS default-port non-Google DSE to verify prewarm does not
  // activate the trial for non-built-in search engines.
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(template_url_service);
  TemplateURLData template_url_data;
  template_url_data.SetURL("https://example.com/?q={searchTerms}");
  template_url_service->SetUserSelectedDefaultSearchProvider(
      template_url_service->Add(
          std::make_unique<TemplateURL>(template_url_data)));

  EXPECT_FALSE(prerender_manager()->MaybeStartPrewarmSearchResult());
  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.PrewarmDecision",
      PrerenderManager::PrewarmDecision::kNotSameOriginWithDSE, 2);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // Reading the prewarm URL queries the override and activates the trial.
  EXPECT_EQ(GURL("https://alt.google.com/search/warmup.html"),
            ChromeContentBrowserClient::GetPrewarmUrl());
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

// Checks that custom and policy-set www.google.com DSEs keep using the base
// prewarm URL without activating the Google search host override field trial.
TEST_F(PrerenderManagerGoogleSearchHostOverrideTest,
       PrewarmWithPolicyOrCustomGoogleDSEDoesNotActivateOverride) {
  base::HistogramTester histogram_tester;

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(template_url_service);
  const GURL www_prewarm("https://www.google.com/search/warmup.html");
  const GURL alt_prewarm("https://alt.google.com/search/warmup.html");

  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(google_util::kGoogleSearchHostOverride);
  ASSERT_TRUE(trial);

  // User-created custom www.google.com DSE (prepopulate_id == 0).
  {
    TemplateURLData custom_google;
    custom_google.SetShortName(u"Custom Google");
    custom_google.SetKeyword(u"custom-google");
    custom_google.SetURL("https://www.google.com/search?q={searchTerms}");
    template_url_service->SetUserSelectedDefaultSearchProvider(
        template_url_service->Add(
            std::make_unique<TemplateURL>(custom_google)));

    EXPECT_EQ(www_prewarm,
              prerender_utils::GetPrewarmUrl(*template_url_service));
    EXPECT_TRUE(
        prerender_utils::IsPrewarmUrl(www_prewarm, *template_url_service));
    EXPECT_FALSE(
        prerender_utils::IsPrewarmUrl(alt_prewarm, *template_url_service));

    content::test::PrerenderHostRegistryObserver registry_observer(
        *web_contents());
    EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
    registry_observer.WaitForTrigger(www_prewarm);
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
    prerender_manager()->StopPrewarmSearchResultForTesting();
  }

  // Policy-set www.google.com DSE (even with Google's prepopulate_id).
  {
    TemplateURLData policy_google;
    policy_google.SetShortName(u"Policy Google");
    policy_google.SetKeyword(u"policy-google");
    policy_google.SetURL("https://www.google.com/search?q={searchTerms}");
    policy_google.prepopulate_id = TemplateURLPrepopulateData::google.id;
    policy_google.policy_origin =
        TemplateURLData::PolicyOrigin::kDefaultSearchProvider;
    ASSERT_TRUE(template_url_service->ApplyDefaultSearchChangeForTesting(
        &policy_google, DefaultSearchManager::FROM_POLICY));
    const TemplateURL* dse = template_url_service->GetDefaultSearchProvider();
    ASSERT_TRUE(dse);
    ASSERT_TRUE(dse->CreatedByPolicy());
    ASSERT_EQ(dse->prepopulate_id(), TemplateURLPrepopulateData::google.id);

    EXPECT_EQ(www_prewarm,
              prerender_utils::GetPrewarmUrl(*template_url_service));
    EXPECT_TRUE(
        prerender_utils::IsPrewarmUrl(www_prewarm, *template_url_service));
    EXPECT_FALSE(
        prerender_utils::IsPrewarmUrl(alt_prewarm, *template_url_service));

    content::test::PrerenderHostRegistryObserver registry_observer(
        *web_contents());
    EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
    registry_observer.WaitForTrigger(www_prewarm);
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
    prerender_manager()->StopPrewarmSearchResultForTesting();
  }

  histogram_tester.ExpectUniqueSample("Prerender.Experimental.PrewarmDecision",
                                      PrerenderManager::PrewarmDecision::kReady,
                                      2);
}

class PrerenderManagerPageLoadAndTabSwitchAfterPaintTest
    : public PrerenderManagerTest {
 public:
  PrerenderManagerPageLoadAndTabSwitchAfterPaintTest() = default;
  ~PrerenderManagerPageLoadAndTabSwitchAfterPaintTest() override = default;

  void SetUp() override {
    PrerenderManagerTest::SetUp();
    ON_CALL(mock_tab_, IsInNormalWindow()).WillByDefault(testing::Return(true));
    // WebContentsImpl::UpdateWebContentsVisibility() ignores transitions to
    // HIDDEN/OCCLUDED until it has been set to VISIBLE at least once.
    web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
    prewarm_tab_helper_ =
        PrewarmTabHelper::MaybeCreate(mock_tab_, GetActiveWebContents());
    ASSERT_TRUE(prewarm_tab_helper_);
  }

  void TearDown() override {
    prewarm_tab_helper_.reset();
    PrerenderManagerTest::TearDown();
  }

 protected:
  tabs::MockTabInterface& mock_tab() { return mock_tab_; }

 private:
  test::ScopedPrewarmFeatureList scoped_prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::
          kEnabledWithPageLoadAndTabSwitchAfterPaintTrigger};
  tabs::MockTabInterface mock_tab_;
  std::unique_ptr<PrewarmTabHelper> prewarm_tab_helper_;
};

TEST_F(PrerenderManagerPageLoadAndTabSwitchAfterPaintTest,
       ForegroundTabTriggersOnFirstPaint) {
  const GURL prewarm_url("https://search.example.com/prewarm.html");
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  // Tab is visible.
  web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  prerender_manager()->StopPrewarmSearchResultForTesting();
  EXPECT_FALSE(prerender_manager()->HasSearchPrewarmTaskForTesting());

  // Start navigation and commit while keeping the tab in the loading state.
  auto simulator = content::NavigationSimulator::CreateRendererInitiated(
      GetUrl("/test.html"), web_contents()->GetPrimaryMainFrame());
  simulator->SetKeepLoading(true);
  simulator->Commit();
  EXPECT_TRUE(web_contents()->IsLoading());
  EXPECT_FALSE(prerender_manager()->HasSearchPrewarmTaskForTesting());

  // DidFirstVisuallyNonEmptyPaint while still loading should not trigger
  // prewarm yet.
  web_contents_tester()->TestDidFirstVisuallyNonEmptyPaint();
  EXPECT_TRUE(web_contents()->CompletedFirstVisuallyNonEmptyPaint());
  EXPECT_FALSE(prerender_manager()->HasSearchPrewarmTaskForTesting());

  // Finishing loading after first paint triggers prewarm via DidStopLoading().
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  simulator->StopLoading();
  EXPECT_FALSE(web_contents()->IsLoading());
  registry_observer.WaitForTrigger(prewarm_url);
  EXPECT_TRUE(prerender_manager()->HasSearchPrewarmTaskForTesting());
}

TEST_F(PrerenderManagerPageLoadAndTabSwitchAfterPaintTest,
       HiddenTabTriggersOnVisibilityChangedAfterLoadAndFirstPaint) {
  const GURL prewarm_url("https://search.example.com/prewarm.html");
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  // If the tab is hidden, finishing load and DidFirstVisuallyNonEmptyPaint
  // should not trigger prewarm.
  web_contents()->UpdateWebContentsVisibility(content::Visibility::HIDDEN);
  auto simulator = content::NavigationSimulator::CreateRendererInitiated(
      GetUrl("/test.html"), web_contents()->GetPrimaryMainFrame());
  simulator->Commit();
  EXPECT_FALSE(web_contents()->IsLoading());
  web_contents_tester()->TestDidFirstVisuallyNonEmptyPaint();
  EXPECT_TRUE(web_contents()->CompletedFirstVisuallyNonEmptyPaint());
  EXPECT_FALSE(prerender_manager()->HasSearchPrewarmTaskForTesting());

  // Switching to the tab (making it visible) triggers prewarm via
  // OnVisibilityChanged(VISIBLE).
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  registry_observer.WaitForTrigger(prewarm_url);
  EXPECT_TRUE(prerender_manager()->HasSearchPrewarmTaskForTesting());
}

TEST_F(PrerenderManagerPageLoadAndTabSwitchAfterPaintTest,
       SwitchToUnpaintedNonLoadingTabDefersUntilPaint) {
  const GURL prewarm_url("https://search.example.com/prewarm.html");
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  // Start with a hidden tab that is not loading and has not painted yet.
  web_contents()->UpdateWebContentsVisibility(content::Visibility::HIDDEN);
  EXPECT_FALSE(web_contents()->IsLoading());
  EXPECT_FALSE(web_contents()->CompletedFirstVisuallyNonEmptyPaint());
  EXPECT_FALSE(prerender_manager()->HasSearchPrewarmTaskForTesting());

  // Switching to the tab (making it visible) should not trigger prewarm before
  // it has completed its first visually non-empty paint.
  web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  EXPECT_FALSE(prerender_manager()->HasSearchPrewarmTaskForTesting());

  // Once first paint occurs, prewarm is triggered.
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  web_contents_tester()->TestDidFirstVisuallyNonEmptyPaint();
  registry_observer.WaitForTrigger(prewarm_url);
  EXPECT_TRUE(prerender_manager()->HasSearchPrewarmTaskForTesting());
}

TEST_F(PrerenderManagerPageLoadAndTabSwitchAfterPaintTest,
       SwitchToLoadingTabWithoutPaintDefersUntilPaint) {
  const GURL prewarm_url("https://search.example.com/prewarm.html");
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  // Start hidden.
  web_contents()->UpdateWebContentsVisibility(content::Visibility::HIDDEN);

  // Start a navigation so the tab is loading and has not painted yet.
  auto simulator = content::NavigationSimulator::CreateRendererInitiated(
      GetUrl("/test.html"), web_contents()->GetPrimaryMainFrame());
  simulator->Start();
  EXPECT_TRUE(web_contents()->IsLoading());
  EXPECT_FALSE(web_contents()->CompletedFirstVisuallyNonEmptyPaint());
  EXPECT_FALSE(prerender_manager()->HasSearchPrewarmTaskForTesting());

  // Switch to the tab while it is still loading and hasn't painted.
  web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  // Prewarm should NOT be triggered yet because it is still loading and has not
  // completed first paint.
  EXPECT_FALSE(prerender_manager()->HasSearchPrewarmTaskForTesting());

  // Finishing load before first paint should still not trigger prewarm.
  simulator->Commit();
  EXPECT_FALSE(web_contents()->IsLoading());
  EXPECT_FALSE(prerender_manager()->HasSearchPrewarmTaskForTesting());

  // When first paint occurs, prewarm is triggered.
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  web_contents_tester()->TestDidFirstVisuallyNonEmptyPaint();
  registry_observer.WaitForTrigger(prewarm_url);
  EXPECT_TRUE(prerender_manager()->HasSearchPrewarmTaskForTesting());
}

TEST_F(PrerenderManagerPageLoadAndTabSwitchAfterPaintTest,
       NonNormalWindowDoesNotTriggerPrewarm) {
  const GURL prewarm_url("https://search.example.com/prewarm.html");
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);
  ON_CALL(mock_tab(), IsInNormalWindow()).WillByDefault(testing::Return(false));

  auto simulator = content::NavigationSimulator::CreateRendererInitiated(
      GetUrl("/test.html"), web_contents()->GetPrimaryMainFrame());
  simulator->Commit();
  web_contents_tester()->TestDidFirstVisuallyNonEmptyPaint();
  EXPECT_FALSE(prerender_manager()->HasSearchPrewarmTaskForTesting());

  web_contents()->UpdateWebContentsVisibility(content::Visibility::HIDDEN);
  web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  EXPECT_FALSE(prerender_manager()->HasSearchPrewarmTaskForTesting());

  // If the tab is later reparented into a normal browser window (e.g., on
  // Android), subsequent visibility transitions trigger prewarm.
  ON_CALL(mock_tab(), IsInNormalWindow()).WillByDefault(testing::Return(true));
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  web_contents()->UpdateWebContentsVisibility(content::Visibility::HIDDEN);
  web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  registry_observer.WaitForTrigger(prewarm_url);
  EXPECT_TRUE(prerender_manager()->HasSearchPrewarmTaskForTesting());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(PrerenderManagerPageLoadAndTabSwitchAfterPaintTest,
       AndroidPrerenderManagerStartsPrewarm) {
  const GURL prewarm_url("https://search.example.com/prewarm.html");
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  AndroidPrerenderManager::StartPrewarm(GetActiveWebContents());
  registry_observer.WaitForTrigger(prewarm_url);
  EXPECT_TRUE(prerender_manager()->HasSearchPrewarmTaskForTesting());
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(PrerenderManagerPageLoadAndTabSwitchAfterPaintTest,
       OffTheRecordTabTriggersPrewarmWithIsolatedProgressService) {
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(otr_profile);

  auto* regular_service =
      SearchPreloadProgressServiceFactory::GetForProfile(profile());
  auto* otr_service =
      SearchPreloadProgressServiceFactory::GetForProfile(otr_profile);
  ASSERT_TRUE(regular_service);
  ASSERT_TRUE(otr_service);
  EXPECT_NE(regular_service, otr_service);

  std::unique_ptr<content::WebContents> otr_web_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);
  content::test::ScopedPrerenderWebContentsDelegate otr_web_contents_delegate(
      *otr_web_contents);
  PrerenderManager::CreateForWebContents(otr_web_contents.get());
  auto* otr_prerender_manager =
      PrerenderManager::FromWebContents(otr_web_contents.get());
  ASSERT_TRUE(otr_prerender_manager);

  const GURL prewarm_url("https://search.example.com/prewarm.html");
  otr_prerender_manager->SetPrewarmUrlForTesting(prewarm_url);

  otr_web_contents->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  tabs::MockTabInterface otr_tab;
  ON_CALL(otr_tab, IsInNormalWindow()).WillByDefault(testing::Return(true));
  std::unique_ptr<PrewarmTabHelper> otr_prewarm_tab_helper =
      PrewarmTabHelper::MaybeCreate(otr_tab, otr_web_contents.get());
  ASSERT_TRUE(otr_prewarm_tab_helper);

  auto simulator = content::NavigationSimulator::CreateRendererInitiated(
      GetUrl("/test.html"), otr_web_contents->GetPrimaryMainFrame());
  simulator->Commit();
  EXPECT_FALSE(otr_web_contents->IsLoading());
  EXPECT_FALSE(otr_prerender_manager->HasSearchPrewarmTaskForTesting());

  content::test::PrerenderHostRegistryObserver registry_observer(
      *otr_web_contents);
  content::WebContentsTester::For(otr_web_contents.get())
      ->TestDidFirstVisuallyNonEmptyPaint();
  registry_observer.WaitForTrigger(prewarm_url);
  EXPECT_TRUE(otr_prerender_manager->HasSearchPrewarmTaskForTesting());
  EXPECT_TRUE(otr_service->HasOnGoingSearchPrewarm());
  EXPECT_FALSE(regular_service->HasOnGoingSearchPrewarm());
}

// Unit tests for `PrerenderManager` prewarm behavior with `DsePreload2`
// enabled.
class PrerenderManagerPrewarmWithDsePreload2Test
    : public PrerenderManagerPrewarmTest {
 public:
  PrerenderManagerPrewarmWithDsePreload2Test() {
    dse_preload2_feature_list_.InitAndEnableFeatureWithParameters(
        features::kDsePreload2,
        {{"kDsePreload2DeviceMemoryThresholdMiB", "0"}});
  }
  ~PrerenderManagerPrewarmWithDsePreload2Test() override = default;

 private:
  base::test::ScopedFeatureList dse_preload2_feature_list_;
};

// Verifies that `PrerenderManager::MaybeStartPrewarmSearchResult()` skips
// duplicate prewarm while a `SearchPreload` prerender is valid and re-enables
// prewarm once that prerender is invalidated.
//
// Scenario:
//
// - Trigger a `SearchPreload` prefetch + prerender via `SearchPreloadService`
//   and wait for the prerender trigger.
// - Call `MaybeStartPrewarmSearchResult()` and verify it returns `false` and
//   records `PrewarmDecision::kAlreadyExists`.
// - Cancel the prerender (leaving the pipeline entry alive via its prefetch),
//   verify `HasValidPrerender()` becomes `false`, and verify
//   `MaybeStartPrewarmSearchResult()` now returns `true` and records
//   `PrewarmDecision::kReady`.
TEST_F(PrerenderManagerPrewarmWithDsePreload2Test,
       ActiveSearchPreloadPrerenderSuppressesDuplicatePrewarm) {
  base::HistogramTester histogram_tester;
  const GURL prewarm_url = GetUrl("/foo");
  ASSERT_TRUE(prewarm_url.is_valid());
  prerender_manager()->SetPrewarmUrlForTesting(prewarm_url);

  const GURL search_suggestion_url = GetSearchSuggestionUrl("ca", "cat");
  AutocompleteMatch match;
  match.search_terms_args =
      std::make_unique<TemplateURLRef::SearchTermsArgs>(u"cat");
  match.search_terms_args->original_query = u"ca";
  match.destination_url = search_suggestion_url;
  match.keyword = u"ca";
  match.allowed_to_be_default_match = true;
  match.RecordAdditionalInfo("should_prefetch", "true");
  match.RecordAdditionalInfo("should_prerender", "true");

  AutocompleteResult autocomplete_result;
  autocomplete_result.AppendMatches({match});

  auto* search_preload_service = SearchPreloadService::GetForProfile(profile());
  ASSERT_TRUE(search_preload_service);

  const GURL expected_prerender_url = GetUrl("/title1.html?q=cat");
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  search_preload_service->OnAutocompleteResultChanged(
      /*initiator_web_contents=*/nullptr,
      /*target_web_contents=*/GetActiveWebContents(), autocomplete_result);
  registry_observer.WaitForTrigger(expected_prerender_url);

  auto* pipeline_manager =
      SearchPreloadPipelineManager::FromWebContents(GetActiveWebContents());
  ASSERT_TRUE(pipeline_manager);
  EXPECT_TRUE(pipeline_manager->HasValidPrerender());

  const content::PrerenderHostId cat_host_id =
      prerender_helper().GetHostForUrl(expected_prerender_url);
  ASSERT_TRUE(cat_host_id);

  EXPECT_FALSE(prerender_manager()->MaybeStartPrewarmSearchResult());
  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.PrewarmDecision",
      PrerenderManager::PrewarmDecision::kAlreadyExists, 1);

  {
    content::test::PrerenderHostObserver cat_observer(*GetActiveWebContents(),
                                                      cat_host_id);
    prerender_helper().CancelPrerenderedPage(cat_host_id);
    cat_observer.WaitForDestroyed();
  }

  // Cancelling the prerender leaves the pipeline entry in `pipelines_` while
  // invalidating its prerender handle, which must re-enable prewarm.
  EXPECT_FALSE(pipeline_manager->HasValidPrerender());
  EXPECT_TRUE(prerender_manager()->MaybeStartPrewarmSearchResult());
  registry_observer.WaitForTrigger(prewarm_url);
  histogram_tester.ExpectBucketCount("Prerender.Experimental.PrewarmDecision",
                                     PrerenderManager::PrewarmDecision::kReady,
                                     1);
}

TEST_F(PrerenderManagerTest, SearchPrerenderDoesNotMatchUnsupportedModes) {
  GURL prerendering_url = GetSearchSuggestionUrl("pre", "prerender");
  GURL canonical_url = GetCanonicalSearchUrl(prerendering_url);
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  prerender_manager()->StartPrerenderSearchResult(
      canonical_url, prerendering_url, /*attempt=*/nullptr);
  registry_observer.WaitForTrigger(prerendering_url);

  content::PrerenderHostId prerender_host_id =
      prerender_helper().GetHostForUrl(prerendering_url);
  ASSERT_TRUE(prerender_host_id);

  // Conventional search URL for the same query still matches.
  EXPECT_EQ(prerender_host_id,
            prerender_helper().GetHostForUrl(
                GetSearchSuggestionUrl("prer", "prerender")));

  // SHAQ, multimodal, and AIM SRP navigations must never match the conventional
  // prerender.
  for (const std::string& suffix :
       {"&imgn=1&amc=1", "&amc=1", "&cinpts=encoded_ctx", "&aai=encoded_inputs",
        "&nem=143", "&vsrid=encoded_req", "&vsint=encoded_int", "&udm=50"}) {
    GURL unsupported_url = GetUrl("/title1.html?q=prerender&oq=prer" + suffix);
    EXPECT_FALSE(prerender_helper().GetHostForUrl(unsupported_url)) << suffix;
  }
}

TEST_F(PrerenderManagerPrewarmWithDsePreload2Test,
       SearchPreloadPrerenderDoesNotMatchUnsupportedModes) {
  const GURL search_suggestion_url = GetSearchSuggestionUrl("ca", "cat");
  AutocompleteMatch match;
  match.search_terms_args =
      std::make_unique<TemplateURLRef::SearchTermsArgs>(u"cat");
  match.search_terms_args->original_query = u"ca";
  match.destination_url = search_suggestion_url;
  match.keyword = u"ca";
  match.allowed_to_be_default_match = true;
  match.RecordAdditionalInfo("should_prefetch", "true");
  match.RecordAdditionalInfo("should_prerender", "true");

  AutocompleteResult autocomplete_result;
  autocomplete_result.AppendMatches({match});

  auto* search_preload_service = SearchPreloadService::GetForProfile(profile());
  ASSERT_TRUE(search_preload_service);

  const GURL expected_prerender_url = GetUrl("/title1.html?q=cat");
  content::test::PrerenderHostRegistryObserver registry_observer(
      *GetActiveWebContents());
  search_preload_service->OnAutocompleteResultChanged(
      /*initiator_web_contents=*/nullptr,
      /*target_web_contents=*/GetActiveWebContents(), autocomplete_result);
  registry_observer.WaitForTrigger(expected_prerender_url);

  const content::PrerenderHostId cat_host_id =
      prerender_helper().GetHostForUrl(expected_prerender_url);
  ASSERT_TRUE(cat_host_id);

  EXPECT_EQ(cat_host_id, prerender_helper().GetHostForUrl(
                             GetSearchSuggestionUrl("cat", "cat")));
  for (const std::string& suffix :
       {"&imgn=1&amc=1", "&amc=1", "&cinpts=encoded_ctx", "&aai=encoded_inputs",
        "&nem=143", "&vsrid=encoded_req", "&vsint=encoded_int", "&udm=50"}) {
    GURL unsupported_url = GetUrl("/title1.html?q=cat&oq=cat" + suffix);
    EXPECT_FALSE(prerender_helper().GetHostForUrl(unsupported_url)) << suffix;
  }
}

}  // namespace
