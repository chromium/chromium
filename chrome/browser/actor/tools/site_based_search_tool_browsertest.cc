// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/site_based_search_tool_request.h"
#include "chrome/browser/actor/tools/tab_disposition.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/search_test_utils.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/search_engines/default_search_manager.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "url/gurl.h"

namespace actor {

namespace {

constexpr char kStartUrlPath[] = "/actor/blank.html?start";
constexpr char kSearchUrlPath[] = "/actor/blank.html?q={searchTerms}";
// Host of the default search engine used for fallback searches.
constexpr char kDefaultSearchHost[] = "dse.example.com";

class ActorSiteBasedSearchToolBrowserTest : public ActorToolsTest {
 public:
  ActorSiteBasedSearchToolBrowserTest() = default;
  ~ActorSiteBasedSearchToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
    search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service());
    RegisterDefaultSearchEngine();
    // Fail open on navigation confirmations, simulating users without a GLIC
    // request handler.
    StubNavigationConfirmationRequest(/*permission_granted=*/true);
  }

  TemplateURLService* template_url_service() {
    return TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  }

  // Makes a search engine on `kDefaultSearchHost` the default search engine,
  // which fallback searches use.
  void RegisterDefaultSearchEngine() {
    TemplateURLData data;
    data.SetURL(embedded_https_test_server()
                    .GetURL(kDefaultSearchHost, kSearchUrlPath)
                    .spec());
    data.SetShortName(u"Default");
    data.SetKeyword(u"default");
    TemplateURL* turl =
        template_url_service()->Add(std::make_unique<TemplateURL>(data));
    ASSERT_TRUE(turl);
    template_url_service()->SetUserSelectedDefaultSearchProvider(turl);
  }

  // Returns the URL the default search engine uses to search for `query`.
  GURL GetDefaultSearchUrl(std::u16string_view query) {
    return template_url_service()
        ->GetDefaultSearchProvider()
        ->GenerateSearchURL(template_url_service()->search_terms_data(),
                            std::u16string(query));
  }

  // Registers a search template for `host` on the test server.
  const TemplateURL* AddSiteSearch(std::string_view host) {
    const GURL site_url = embedded_https_test_server().GetURL(host, "/");
    TemplateURLData data;
    data.SetURL(
        embedded_https_test_server().GetURL(host, kSearchUrlPath).spec());
    data.SetShortName(u"SiteSearch");
    data.SetKeyword(TemplateURL::GenerateKeyword(site_url));
    return template_url_service()->Add(std::make_unique<TemplateURL>(data));
  }
};

IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       FailsWhenQueryEmpty) {
  const GURL url_start =
      embedded_https_test_server().GetURL("example.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));

  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(), embedded_https_test_server().GetURL("example.com", "/"),
      "");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);
}

IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       FailsWhenSiteUrlNotHttp) {
  const GURL url_start =
      embedded_https_test_server().GetURL("example.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));

  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(), GURL("chrome://settings"), "search terms");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);
}

// With a registered template for the current site, the search navigates
// straight to the site's search results.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       SearchesCurrentSiteWithRegisteredTemplate) {
  const GURL url_start =
      embedded_https_test_server().GetURL("example.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const TemplateURL* site_turl = AddSiteSearch("example.com");
  ASSERT_TRUE(site_turl);

  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(), embedded_https_test_server().GetURL("example.com", "/"),
      "opensearch query");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(
      web_contents()->GetLastCommittedURL(),
      site_turl->GenerateSearchURL(template_url_service()->search_terms_data(),
                                   u"opensearch query"));
}

// Verifies that SiteBasedSearch can run on a crashed tab and recover it by
// navigating to the site's search results page.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       SearchesSiteOnCrashedTab) {
  const GURL url_start =
      embedded_https_test_server().GetURL("example.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const TemplateURL* site_turl = AddSiteSearch("example.com");
  ASSERT_TRUE(site_turl);
  content::CrashTab(web_contents());
  ASSERT_TRUE(web_contents()->IsCrashed());

  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(), embedded_https_test_server().GetURL("example.com", "/"),
      "opensearch query");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_FALSE(web_contents()->IsCrashed());
  EXPECT_EQ(
      web_contents()->GetLastCommittedURL(),
      site_turl->GenerateSearchURL(template_url_service()->search_terms_data(),
                                   u"opensearch query"));
}

// An http:// site URL matches the site's https:// search template, even when
// the template is on a different host of the same site (here, www.), and opens
// in a new tab when starting on another site's content page.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       HttpSiteUrlMatchesHttpsWwwTemplate) {
  const GURL url_start =
      embedded_https_test_server().GetURL("a.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  ASSERT_TRUE(AddSiteSearch("www.example.com"));
  content::WebContents* original_contents = web_contents();

  const GURL http_site_url(base::StrCat(
      {"http://example.com:",
       embedded_https_test_server().GetURL("example.com", "/").GetPort()}));
  std::unique_ptr<ToolRequest> action =
      MakeSiteBasedSearchRequest(*active_tab(), http_site_url, "kittens");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  ASSERT_EQ(browser()->tab_strip_model()->count(), 2);
  EXPECT_EQ(original_contents->GetLastCommittedURL(), url_start);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(),
            embedded_https_test_server().GetURL("www.example.com",
                                                "/actor/blank.html?q=kittens"));
}

// The named site doesn't have to be the current site; searching another site
// opens in a new tab and leaves the starting page intact.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       SearchesOtherSiteWithRegisteredTemplate) {
  const GURL url_start =
      embedded_https_test_server().GetURL("a.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  ASSERT_TRUE(AddSiteSearch("b.com"));
  content::WebContents* original_contents = web_contents();

  // Pass a deep URL: the lookup only cares about the site.
  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(),
      embedded_https_test_server().GetURL("b.com", "/some/page.html"),
      "kittens");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  ASSERT_EQ(browser()->tab_strip_model()->count(), 2);
  EXPECT_EQ(original_contents->GetLastCommittedURL(), url_start);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(),
            embedded_https_test_server().GetURL("b.com",
                                                "/actor/blank.html?q=kittens"));
}

// Without a registered template for the site, the tool searches the default
// search engine for the query restricted to the site in a new tab.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       FallsBackToDefaultSearchWhenSiteHasNoTemplate) {
  const GURL url_start =
      embedded_https_test_server().GetURL("a.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const GURL expected_url = GetDefaultSearchUrl(u"kittens site:b.com");
  content::WebContents* original_contents = web_contents();

  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(), embedded_https_test_server().GetURL("b.com", "/"),
      "kittens");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  ASSERT_EQ(browser()->tab_strip_model()->count(), 2);
  EXPECT_EQ(original_contents->GetLastCommittedURL(), url_start);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), expected_url);
}

// Without a registered template for the site, the tool fails without
// navigating if the default search engine fallback fails too.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       FailsWhenDefaultSearchFallbackFails) {
  DefaultSearchManager::SetFallbackSearchEnginesDisabledForTesting(true);
  base::ScopedClosureRunner reset_fallback(base::BindOnce([]() {
    DefaultSearchManager::SetFallbackSearchEnginesDisabledForTesting(false);
  }));
  template_url_service()->SetUserSelectedDefaultSearchProvider(nullptr);
  ASSERT_FALSE(template_url_service()->GetDefaultSearchProvider());

  const GURL url_start =
      embedded_https_test_server().GetURL("a.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));

  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(), embedded_https_test_server().GetURL("b.com", "/"),
      "kittens");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kDefaultSearchProviderNotSet);
  EXPECT_EQ(browser()->tab_strip_model()->count(), 1);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), url_start);
}

// A template whose search URL isn't HTTPS is ignored, and the tool falls back
// to the default search engine in a new tab instead.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       IgnoresInsecureTemplate) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url_start =
      embedded_https_test_server().GetURL("example.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const GURL expected_url = GetDefaultSearchUrl(u"kittens site:b.com");
  content::WebContents* original_contents = web_contents();

  const GURL site_url = embedded_https_test_server().GetURL("b.com", "/");
  TemplateURLData data;
  data.SetURL(embedded_test_server()->GetURL("b.com", kSearchUrlPath).spec());
  data.SetShortName(u"Insecure");
  data.SetKeyword(TemplateURL::GenerateKeyword(site_url));
  ASSERT_TRUE(template_url_service()->Add(std::make_unique<TemplateURL>(data)));

  std::unique_ptr<ToolRequest> action =
      MakeSiteBasedSearchRequest(*active_tab(), site_url, "kittens");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  ASSERT_EQ(browser()->tab_strip_model()->count(), 2);
  EXPECT_EQ(original_contents->GetLastCommittedURL(), url_start);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), expected_url);
}

// A template whose search URL leaves the requested site is ignored, and the
// tool falls back to the default search engine instead.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       IgnoresTemplateThatLeavesSite) {
  const GURL url_start =
      embedded_https_test_server().GetURL("a.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  const GURL expected_url = GetDefaultSearchUrl(u"kittens site:a.com");

  // A user-defined keyword for the site that points somewhere else.
  TemplateURLData data;
  data.SetURL(
      embedded_https_test_server().GetURL("c.com", kSearchUrlPath).spec());
  data.SetShortName(u"Elsewhere");
  data.SetKeyword(TemplateURL::GenerateKeyword(url_start));
  ASSERT_TRUE(template_url_service()->Add(std::make_unique<TemplateURL>(data)));

  std::unique_ptr<ToolRequest> action =
      MakeSiteBasedSearchRequest(*active_tab(), url_start, "kittens");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), expected_url);
}

IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       WhiteSpaceOnlyQueryFails) {
  std::unique_ptr<ToolRequest> whitespace_action = MakeSiteBasedSearchRequest(
      *active_tab(), embedded_https_test_server().GetURL("example.com", "/"),
      "   ");
  ActResultFuture whitespace_result;
  actor_task().Act(ToRequestList(std::move(whitespace_action)),
                   whitespace_result.GetCallback());
  ExpectErrorResult(whitespace_result,
                    mojom::ActionResultCode::kArgumentsInvalid);
}

// When implicit tool origin grants are disabled and the user denies navigation
// confirmations, cross-origin SiteBasedSearch navigations are blocked by origin
// gating.
IN_PROC_BROWSER_TEST_F(
    ActorSiteBasedSearchToolBrowserTest,
    SiteBasedSearchCrossOriginBlockedWhenImplicitGrantsDisabled) {
  StubNavigationConfirmationRequest(/*permission_granted=*/false);
  const GURL url_start =
      embedded_https_test_server().GetURL("a.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  ASSERT_TRUE(AddSiteSearch("www.example.com"));

  const GURL site_url = embedded_https_test_server().GetURL("example.com", "/");
  std::unique_ptr<ToolRequest> action =
      MakeSiteBasedSearchRequest(*active_tab(), site_url, "kittens");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kTriggeredNavigationBlocked);
  EXPECT_EQ(browser()->tab_strip_model()->count(), 1);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), url_start);
}

IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       ExplicitExistingTabOnOtherSiteReusesTab) {
  const GURL url_start =
      embedded_https_test_server().GetURL("a.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  ASSERT_TRUE(AddSiteSearch("b.com"));

  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(), embedded_https_test_server().GetURL("b.com", "/"),
      "kittens", TabDisposition::kExistingTab);
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(browser()->tab_strip_model()->count(), 1);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(),
            embedded_https_test_server().GetURL("b.com",
                                                "/actor/blank.html?q=kittens"));
}

IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       ExplicitNewTabOnSameSiteOpensNewTab) {
  const GURL url_start =
      embedded_https_test_server().GetURL("example.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  ASSERT_TRUE(AddSiteSearch("example.com"));
  content::WebContents* original_contents = web_contents();

  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(), embedded_https_test_server().GetURL("example.com", "/"),
      "kittens", TabDisposition::kNewForegroundTab);
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  ASSERT_EQ(browser()->tab_strip_model()->count(), 2);
  EXPECT_EQ(original_contents->GetLastCommittedURL(), url_start);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(),
            embedded_https_test_server().GetURL("example.com",
                                                "/actor/blank.html?q=kittens"));
}

IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       FallbackFromDefaultSearchResultsPageReusesCurrentTab) {
  const GURL serp_url = GetDefaultSearchUrl(u"boots");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), serp_url));
  ASSERT_EQ(browser()->tab_strip_model()->count(), 1);

  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(), embedded_https_test_server().GetURL("b.com", "/"),
      "kittens");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(browser()->tab_strip_model()->count(), 1);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(),
            GetDefaultSearchUrl(u"kittens site:b.com"));
}

IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       FallbackFromSameSiteWithoutTemplateOpensNewTab) {
  const GURL url_start =
      embedded_https_test_server().GetURL("b.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  content::WebContents* original_contents = web_contents();
  ASSERT_EQ(browser()->tab_strip_model()->count(), 1);

  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(), embedded_https_test_server().GetURL("b.com", "/"),
      "kittens");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  ASSERT_EQ(browser()->tab_strip_model()->count(), 2);
  EXPECT_EQ(original_contents->GetLastCommittedURL(), url_start);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(),
            GetDefaultSearchUrl(u"kittens site:b.com"));
}

}  // namespace

}  // namespace actor
