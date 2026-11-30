// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/site_based_search_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/test/base/search_test_utils.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {

namespace {

constexpr char kStartUrlPath[] = "/actor/blank.html?start";
constexpr char kSearchUrlPath[] = "/actor/blank.html?q={searchTerms}";

class ActorSiteBasedSearchToolBrowserTest : public ActorToolsTest {
 public:
  ActorSiteBasedSearchToolBrowserTest() = default;
  ~ActorSiteBasedSearchToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
    search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service());
    // Fail open on navigation confirmations, simulating users without a GLIC
    // request handler.
    StubNavigationConfirmationRequest(/*permission_granted=*/true);
  }

  TemplateURLService* template_url_service() {
    return TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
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

// The named site doesn't have to be the current site.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       SearchesOtherSiteWithRegisteredTemplate) {
  const GURL url_start =
      embedded_https_test_server().GetURL("a.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  ASSERT_TRUE(AddSiteSearch("b.com"));

  // Pass a deep URL: the lookup only cares about the site.
  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(),
      embedded_https_test_server().GetURL("b.com", "/some/page.html"),
      "kittens");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(web_contents()->GetLastCommittedURL(),
            embedded_https_test_server().GetURL("b.com",
                                                "/actor/blank.html?q=kittens"));
}

// Without a registered template for the site, the search fails without
// navigating.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       FailsWithoutNavigatingWhenSiteHasNoTemplate) {
  const GURL url_start =
      embedded_https_test_server().GetURL("a.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));

  std::unique_ptr<ToolRequest> action = MakeSiteBasedSearchRequest(
      *active_tab(), embedded_https_test_server().GetURL("b.com", "/"),
      "kittens");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kSiteBasedSearchNotAvailable);

  EXPECT_EQ(web_contents()->GetLastCommittedURL(), url_start);
}

// A template whose search URL isn't HTTPS is ignored.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       IgnoresInsecureTemplate) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url_start =
      embedded_https_test_server().GetURL("example.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));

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
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kSiteBasedSearchNotAvailable);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), url_start);
}

// A template whose search URL leaves the requested site is ignored.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       IgnoresTemplateThatLeavesSite) {
  const GURL url_start =
      embedded_https_test_server().GetURL("a.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));

  // A user-defined keyword for the site that points somewhere else.
  TemplateURLData data;
  data.SetURL(
      embedded_https_test_server().GetURL("c.com", kSearchUrlPath).spec());
  data.SetShortName(u"Elsewhere");
  data.SetKeyword(TemplateURL::GenerateKeyword(url_start));
  ASSERT_TRUE(template_url_service()->Add(std::make_unique<TemplateURL>(data)));

  std::unique_ptr<ToolRequest> action =
      MakeSiteBasedSearchRequest(*active_tab(), url_start, "kittens");
  EXPECT_EQ(action->AssociatedOriginGrant(), std::nullopt);
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kSiteBasedSearchNotAvailable);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), url_start);
}

// AssociatedOriginGrant() resolves to the vetted search URL's origin (e.g.
// https://www.example.com even if the model passed http://example.com), or
// nullopt when no usable template exists or the query is blank.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolBrowserTest,
                       AssociatedOriginGrantMatchesResolvedSearchUrl) {
  const GURL url_start =
      embedded_https_test_server().GetURL("a.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));

  ASSERT_TRUE(AddSiteSearch("www.example.com"));
  const GURL http_site_url(base::StrCat(
      {"http://example.com:",
       embedded_https_test_server().GetURL("example.com", "/").GetPort()}));

  std::unique_ptr<ToolRequest> matched_action =
      MakeSiteBasedSearchRequest(*active_tab(), http_site_url, "kittens");
  EXPECT_EQ(matched_action->AssociatedOriginGrant(),
            url::Origin::Create(
                embedded_https_test_server().GetURL("www.example.com", "/")));

  std::unique_ptr<ToolRequest> blank_query_action =
      MakeSiteBasedSearchRequest(*active_tab(), http_site_url, "   ");
  EXPECT_EQ(blank_query_action->AssociatedOriginGrant(), std::nullopt);

  std::unique_ptr<ToolRequest> missing_template_action =
      MakeSiteBasedSearchRequest(
          *active_tab(),
          embedded_https_test_server().GetURL("missing.com", "/"), "kittens");
  EXPECT_EQ(missing_template_action->AssociatedOriginGrant(), std::nullopt);
}

class ActorSiteBasedSearchToolOriginGatingBrowserTest
    : public ActorSiteBasedSearchToolBrowserTest {
 public:
  ActorSiteBasedSearchToolOriginGatingBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        kGlicCrossOriginNavigationGating,
        {{kGlicAllowImplicitToolOriginGrants.name, "true"},
         {kGlicConfirmNavigationToNewOrigins.name, "true"}});
  }

  void SetUpOnMainThread() override {
    ActorSiteBasedSearchToolBrowserTest::SetUpOnMainThread();
    StubNavigationConfirmationRequest(/*permission_granted=*/false);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// With implicit tool origin grants enabled, cross-origin navigation to the
// resolved search URL succeeds even though navigation confirmations are denied,
// because AssociatedOriginGrant() grants the resolved search origin.
IN_PROC_BROWSER_TEST_F(ActorSiteBasedSearchToolOriginGatingBrowserTest,
                       SearchesCrossOriginSiteWithOriginGating) {
  const GURL url_start =
      embedded_https_test_server().GetURL("a.com", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  ASSERT_TRUE(AddSiteSearch("www.example.com"));

  const GURL site_url = embedded_https_test_server().GetURL("example.com", "/");
  std::unique_ptr<ToolRequest> action =
      MakeSiteBasedSearchRequest(*active_tab(), site_url, "kittens");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(web_contents()->GetLastCommittedURL(),
            embedded_https_test_server().GetURL("www.example.com",
                                                "/actor/blank.html?q=kittens"));
}

class ActorSiteBasedSearchToolExplicitGrantBrowserTest
    : public ActorSiteBasedSearchToolBrowserTest {
 public:
  ActorSiteBasedSearchToolExplicitGrantBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        kGlicCrossOriginNavigationGating,
        {{kGlicAllowImplicitToolOriginGrants.name, "false"},
         {kGlicConfirmNavigationToNewOrigins.name, "true"}});
  }

  void SetUpOnMainThread() override {
    ActorSiteBasedSearchToolBrowserTest::SetUpOnMainThread();
    StubNavigationConfirmationRequest(/*permission_granted=*/false);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// When implicit tool origin grants are disabled, cross-origin SiteBasedSearch
// navigations are blocked by origin gating.
IN_PROC_BROWSER_TEST_F(
    ActorSiteBasedSearchToolExplicitGrantBrowserTest,
    SiteBasedSearchCrossOriginBlockedWhenImplicitGrantsDisabled) {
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
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), url_start);
}

}  // namespace

}  // namespace actor
