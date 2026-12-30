// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string_view>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/preloading/preloading_features.h"
#include "chrome/browser/preloading/prerender/prerender_manager.h"
#include "chrome/browser/preloading/prerender/prerender_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/google/core/common/google_util.h"
#include "components/google/core/common/search_host_override.h"
#include "components/regional_capabilities/regional_capabilities_switches.h"
#include "components/search_engines/search_engine_type.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/url_loader_interceptor.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

constexpr char kOverrideHost[] = "alt.google.com";

// Base fixture for Google search host override browser tests. Configures Google
// as the default search engine and intercepts navigations to www.google.com and
// the override host so tests do not depend on external DNS resolution.
class GoogleSearchHostOverrideBrowserTestBase : public InProcessBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Google is the default search engine in the US.
    command_line->AppendSwitchASCII(switches::kSearchEngineChoiceCountry, "US");
  }

  void SetUpOnMainThread() override {
    interceptor_ =
        std::make_unique<content::URLLoaderInterceptor>(base::BindRepeating(
            [](content::URLLoaderInterceptor::RequestParams* params) {
              const std::string_view host = params->url_request.url.host();
              if (host != "www.google.com" && host != kOverrideHost) {
                return false;
              }
              content::URLLoaderInterceptor::WriteResponse(
                  "HTTP/1.1 200 OK\nContent-Type: text/html\n\n",
                  "<html></html>", params->client.get());
              return true;
            }));
  }

  void TearDownOnMainThread() override { interceptor_.reset(); }

 private:
  std::unique_ptr<content::URLLoaderInterceptor> interceptor_;
};

// Runs Chrome with Google as the default search engine and the Google search
// host override disabled.
class GoogleSearchHostOverrideDisabledBrowserTest
    : public GoogleSearchHostOverrideBrowserTestBase {
 public:
  GoogleSearchHostOverrideDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(google_util::kGoogleSearchHostOverride);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Runs Chrome with Google as the default search engine and the Google search
// host override enabled.
class GoogleSearchHostOverrideBrowserTest
    : public GoogleSearchHostOverrideBrowserTestBase {
 public:
  GoogleSearchHostOverrideBrowserTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        google_util::kGoogleSearchHostOverride,
        {{google_util::kGoogleSearchHostOverrideHostname.name, kOverrideHost}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Runs Chrome with Google as the default search engine, Search prewarm enabled
// without automatic triggers, and the Google search host override enabled.
class GoogleSearchHostOverridePrewarmBrowserTest
    : public GoogleSearchHostOverrideBrowserTestBase {
 public:
  GoogleSearchHostOverridePrewarmBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kPrewarm, {}},
         {google_util::kGoogleSearchHostOverride,
          {{google_util::kGoogleSearchHostOverrideHostname.name,
            kOverrideHost}}}},
        {features::kPrewarmDisableOnStartup,
         features::kPrewarmZeroSuggestTrigger,
         features::kPrewarmPageLoadAndTabSwitchAfterPaintTrigger});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

// Checks that with the override disabled, omnibox search and the Search prewarm
// page keep using www.google.com.
IN_PROC_BROWSER_TEST_F(GoogleSearchHostOverrideDisabledBrowserTest,
                       OmniboxSearchAndPrewarmUseGoogleBaseUrl) {
  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(GetProfile());
  search_test_utils::WaitForTemplateURLServiceToLoad(service);

  const GURL prewarm_url = prerender_utils::GetPrewarmUrl(*service);
  const url::Origin dse_origin = service->GetDefaultSearchProviderOrigin();
  EXPECT_EQ("www.google.com", prewarm_url.host());
  EXPECT_EQ(prewarm_url, ChromeContentBrowserClient::GetPrewarmUrl());
  EXPECT_TRUE(dse_origin.IsSameOriginWith(prewarm_url));
  EXPECT_TRUE(prerender_utils::IsPrewarmUrl(prewarm_url, *service));
  EXPECT_FALSE(prerender_utils::IsPrewarmUrl(
      GURL("https://alt.google.com/search/warmup.html"), *service));

  content::TestNavigationObserver observer(
      chrome_test_utils::GetActiveWebContents(this));
  ui_test_utils::SendToOmniboxAndSubmit(browser(), "chromium test query");
  observer.Wait();

  const GURL& url = observer.last_navigation_url();
  EXPECT_EQ("www.google.com", url.host());
  EXPECT_EQ("/search", url.path());
  EXPECT_TRUE(google_util::IsGoogleSearchUrl(url));
  EXPECT_TRUE(service->IsSearchResultsPageFromDefaultSearchProvider(url));
}

// Checks that an omnibox search goes to the override host, that Chrome still
// treats the engine and the results page as Google's, and that the suggest URL
// keeps using the Google base URL.
IN_PROC_BROWSER_TEST_F(GoogleSearchHostOverrideBrowserTest, OmniboxSearch) {
  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(GetProfile());
  search_test_utils::WaitForTemplateURLServiceToLoad(service);
  const TemplateURL* engine = service->GetDefaultSearchProvider();
  ASSERT_EQ(SEARCH_ENGINE_GOOGLE,
            engine->GetEngineType(service->search_terms_data()));
  EXPECT_EQ("www.google.com", engine->suggestions_url_ref().GetHost(
                                  service->search_terms_data()));

  content::TestNavigationObserver observer(
      chrome_test_utils::GetActiveWebContents(this));
  ui_test_utils::SendToOmniboxAndSubmit(browser(), "chromium test query");
  observer.Wait();

  const GURL& url = observer.last_navigation_url();
  EXPECT_EQ(kOverrideHost, url.host());
  EXPECT_EQ("/search", url.path());
  EXPECT_TRUE(google_util::IsGoogleSearchUrl(url));
  EXPECT_TRUE(service->IsSearchResultsPageFromDefaultSearchProvider(url));
}

// Checks that the Search prewarm page shares the default search engine's
// origin and is recognized by IsPrewarmUrl(), which prewarming requires.
IN_PROC_BROWSER_TEST_F(GoogleSearchHostOverrideBrowserTest,
                       PrewarmUrlMatchesDefaultSearchEngine) {
  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(GetProfile());
  search_test_utils::WaitForTemplateURLServiceToLoad(service);
  const GURL prewarm_url = prerender_utils::GetPrewarmUrl(*service);
  const url::Origin dse_origin = service->GetDefaultSearchProviderOrigin();
  EXPECT_EQ(kOverrideHost, prewarm_url.host());
  EXPECT_EQ(prewarm_url, ChromeContentBrowserClient::GetPrewarmUrl());
  EXPECT_TRUE(dse_origin.IsSameOriginWith(prewarm_url));
  EXPECT_TRUE(prerender_utils::IsPrewarmUrl(prewarm_url, *service));
  EXPECT_FALSE(prerender_utils::IsPrewarmUrl(
      GURL("https://www.google.com/search/warmup.html"), *service));
  EXPECT_TRUE(
      prerender_utils::IsDefaultSearchEngine(GetProfile(), prewarm_url));
  EXPECT_FALSE(prerender_utils::IsDefaultSearchEngine(
      GetProfile(), GURL("https://www.google.com/search/warmup.html")));
}

// Checks that PrerenderManager starts prewarming the overridden Search prewarm
// page without test URL overrides.
IN_PROC_BROWSER_TEST_F(GoogleSearchHostOverridePrewarmBrowserTest,
                       StartsPrewarmOnOverrideHost) {
  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(GetProfile());
  search_test_utils::WaitForTemplateURLServiceToLoad(service);

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  PrerenderManager::CreateForWebContents(web_contents);
  PrerenderManager* prerender_manager =
      PrerenderManager::FromWebContents(web_contents);
  ASSERT_TRUE(prerender_manager);

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(prerender_manager->MaybeStartPrewarmSearchResult());
  histogram_tester.ExpectUniqueSample("Prerender.Experimental.PrewarmDecision",
                                      PrerenderManager::PrewarmDecision::kReady,
                                      1);
}
