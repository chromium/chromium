// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/tab_disposition.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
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
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "url/gurl.h"

namespace actor {

namespace {

constexpr char kStartUrlPath[] = "/actor/blank.html?start";
constexpr char kSearchUrlPath[] = "/actor/blank.html?q={searchTerms}";
constexpr char16_t kKeyword[] = u"test";

class ActorTemplateUrlSearchToolBrowserTest : public ActorToolsTest {
 public:
  ActorTemplateUrlSearchToolBrowserTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{features::kGlicActor, {}},
         {kGlicCrossOriginNavigationGating,
          {{kGlicConfirmNavigationToNewOrigins.name, "true"}}}},
        /*disabled_features=*/{});
  }
  ~ActorTemplateUrlSearchToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    embedded_https_test_server().SetSSLConfig(
        net::EmbeddedTestServer::CERT_TEST_NAMES);
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());

    SetDefaultSearchProviderUrl(embedded_test_server()->GetURL(kSearchUrlPath));
    StubNavigationConfirmationRequest(/*permission_granted=*/true);
  }

  void SetDefaultSearchProviderUrl(const GURL& search_url) {
    TemplateURLService* template_url_service =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_TRUE(template_url_service);

    TemplateURLData data;
    data.SetURL(search_url.spec());
    data.SetShortName(kKeyword);
    data.SetKeyword(kKeyword);
    TemplateURL* default_url =
        template_url_service->Add(std::make_unique<TemplateURL>(data));
    template_url_service->SetUserSelectedDefaultSearchProvider(default_url);
  }

  GURL GetDefaultSearchURLForQuery(std::string_view query) const {
    const TemplateURLService* template_url_service =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    CHECK(template_url_service);
    const TemplateURL* default_provider =
        template_url_service->GetDefaultSearchProvider();
    CHECK(default_provider);
    return default_provider->GenerateSearchURL(
        template_url_service->search_terms_data(), base::UTF8ToUTF16(query));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test default-engine TemplateUrlSearch in current tab.
IN_PROC_BROWSER_TEST_F(ActorTemplateUrlSearchToolBrowserTest,
                       DefaultSearch_Success) {
  constexpr char kQuery[] = "test query";
  const GURL url_start = embedded_test_server()->GetURL(kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));

  std::unique_ptr<ToolRequest> action =
      MakeTemplateUrlSearchRequest(*active_tab(), /*site_url=*/std::nullopt,
                                   kQuery, TabDisposition::kExistingTab);
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(web_contents()->GetURL(), GetDefaultSearchURLForQuery(kQuery));
}

// Verifies that default-engine TemplateUrlSearch can run on a crashed tab and
// recover it by navigating to the search results page.
IN_PROC_BROWSER_TEST_F(ActorTemplateUrlSearchToolBrowserTest,
                       DefaultSearch_CrashedTab) {
  constexpr char kQuery[] = "test query";
  SetDefaultSearchProviderUrl(
      embedded_https_test_server().GetURL("b.test", kSearchUrlPath));

  const GURL url_start =
      embedded_https_test_server().GetURL("a.test", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  content::CrashTab(web_contents());
  ASSERT_TRUE(web_contents()->IsCrashed());

  std::unique_ptr<ToolRequest> action =
      MakeTemplateUrlSearchRequest(*active_tab(), /*site_url=*/std::nullopt,
                                   kQuery, TabDisposition::kExistingTab);
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_FALSE(web_contents()->IsCrashed());
  EXPECT_EQ(web_contents()->GetURL(), GetDefaultSearchURLForQuery(kQuery));
}

// Verifies that default-engine TemplateUrlSearch with default disposition opens
// search results in a new foreground tab when invoked from a content page,
// preserving the source tab.
IN_PROC_BROWSER_TEST_F(ActorTemplateUrlSearchToolBrowserTest,
                       DefaultSearch_DefaultOpensNewTabOnContentPage) {
  constexpr char kQuery[] = "test query";
  SetDefaultSearchProviderUrl(
      embedded_https_test_server().GetURL("b.test", kSearchUrlPath));
  const GURL url_start =
      embedded_https_test_server().GetURL("a.test", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));
  content::WebContents* original_contents = web_contents();
  ASSERT_EQ(browser()->tab_strip_model()->count(), 1);

  std::unique_ptr<ToolRequest> action = MakeTemplateUrlSearchRequest(
      *active_tab(), /*site_url=*/std::nullopt, kQuery);
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(browser()->tab_strip_model()->count(), 2);
  EXPECT_EQ(original_contents->GetURL(), url_start);
  EXPECT_EQ(web_contents()->GetURL(), GetDefaultSearchURLForQuery(kQuery));
  EXPECT_NE(web_contents(), original_contents);
}

// Verifies that default-engine TemplateUrlSearch with default disposition
// reuses an existing search results page in place.
IN_PROC_BROWSER_TEST_F(ActorTemplateUrlSearchToolBrowserTest,
                       DefaultSearch_DefaultReusesSearchResultsPage) {
  const GURL serp_url = GetDefaultSearchURLForQuery("initial query");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), serp_url));
  ASSERT_EQ(browser()->tab_strip_model()->count(), 1);

  std::unique_ptr<ToolRequest> action = MakeTemplateUrlSearchRequest(
      *active_tab(), /*site_url=*/std::nullopt, "refined query");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(browser()->tab_strip_model()->count(), 1);
  EXPECT_EQ(web_contents()->GetURL(),
            GetDefaultSearchURLForQuery("refined query"));
}

// Verifies that explicit kNewForegroundTab opens a new tab even when invoked
// from an existing search results page.
IN_PROC_BROWSER_TEST_F(ActorTemplateUrlSearchToolBrowserTest,
                       DefaultSearch_ExplicitNewTabOnSearchResultsPage) {
  SetDefaultSearchProviderUrl(
      embedded_https_test_server().GetURL("b.test", kSearchUrlPath));
  const GURL serp_url = GetDefaultSearchURLForQuery("initial query");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), serp_url));
  content::WebContents* original_contents = web_contents();

  std::unique_ptr<ToolRequest> action = MakeTemplateUrlSearchRequest(
      *active_tab(), /*site_url=*/std::nullopt, "second query",
      TabDisposition::kNewForegroundTab);
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(browser()->tab_strip_model()->count(), 2);
  EXPECT_EQ(original_contents->GetURL(), serp_url);
  EXPECT_EQ(web_contents()->GetURL(),
            GetDefaultSearchURLForQuery("second query"));
}

// Verifies that default-engine TemplateUrlSearch grants the default search
// provider's origin because the NavigationConfirmationRequest handler is
// stubbed to fail-open without GLIC.
IN_PROC_BROWSER_TEST_F(ActorTemplateUrlSearchToolBrowserTest,
                       DefaultSearchCrossOriginDefaultSearchProviderAllowed) {
  constexpr char kQuery[] = "test query";
  SetDefaultSearchProviderUrl(
      embedded_https_test_server().GetURL("b.test", kSearchUrlPath));

  const GURL url_start =
      embedded_https_test_server().GetURL("a.test", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));

  std::unique_ptr<ToolRequest> action = MakeTemplateUrlSearchRequest(
      *active_tab(), /*site_url=*/std::nullopt, kQuery);
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(web_contents()->GetURL(), GetDefaultSearchURLForQuery(kQuery));
}

class ActorTemplateUrlSearchToolExplicitGrantBrowserTest
    : public ActorTemplateUrlSearchToolBrowserTest {
 public:
  ActorTemplateUrlSearchToolExplicitGrantBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        kGlicCrossOriginNavigationGating,
        {{kGlicAllowImplicitToolOriginGrants.name, "false"},
         {kGlicConfirmNavigationToNewOrigins.name, "true"}});
  }

  void SetUpOnMainThread() override {
    ActorTemplateUrlSearchToolBrowserTest::SetUpOnMainThread();
    StubNavigationConfirmationRequest(/*permission_granted=*/false);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that when implicit tool origin grants are disabled, cross-origin
// default-engine TemplateUrlSearch navigations are blocked by origin gating.
IN_PROC_BROWSER_TEST_F(
    ActorTemplateUrlSearchToolExplicitGrantBrowserTest,
    DefaultSearchCrossOriginBlockedWhenImplicitGrantsDisabled) {
  constexpr char kQuery[] = "test query";
  SetDefaultSearchProviderUrl(
      embedded_https_test_server().GetURL("b.test", kSearchUrlPath));

  const GURL url_start =
      embedded_https_test_server().GetURL("a.test", kStartUrlPath);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));

  std::unique_ptr<ToolRequest> action = MakeTemplateUrlSearchRequest(
      *active_tab(), /*site_url=*/std::nullopt, kQuery);
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

IN_PROC_BROWSER_TEST_F(ActorTemplateUrlSearchToolBrowserTest, EmptyQueryFails) {
  std::unique_ptr<ToolRequest> action = MakeTemplateUrlSearchRequest(
      *active_tab(), /*site_url=*/std::nullopt, "");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);
}

IN_PROC_BROWSER_TEST_F(ActorTemplateUrlSearchToolBrowserTest,
                       WhitespaceOnlyQueryFails) {
  std::unique_ptr<ToolRequest> action = MakeTemplateUrlSearchRequest(
      *active_tab(), /*site_url=*/std::nullopt, "   ");
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);
}

IN_PROC_BROWSER_TEST_F(ActorTemplateUrlSearchToolBrowserTest,
                       TabWentAwayFails) {
  constexpr char kQuery[] = "test query";
  int index = browser()->tab_strip_model()->count();
  std::unique_ptr<content::WebContents> new_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  browser()->tab_strip_model()->AppendWebContents(std::move(new_contents),
                                                  /*foreground=*/true);
  tabs::TabInterface* new_tab =
      browser()->tab_strip_model()->GetTabAtIndex(index);

  std::unique_ptr<ToolRequest> action =
      MakeTemplateUrlSearchRequest(*new_tab, /*site_url=*/std::nullopt, kQuery);

  browser()->tab_strip_model()->CloseWebContentsAt(index,
                                                   TabCloseTypes::CLOSE_NONE);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kTabWentAway);
}

IN_PROC_BROWSER_TEST_F(ActorTemplateUrlSearchToolBrowserTest,
                       NoDefaultSearchProviderSetFails) {
  constexpr char kQuery[] = "test query";
  DefaultSearchManager::SetFallbackSearchEnginesDisabledForTesting(true);
  base::ScopedClosureRunner reset_fallback(base::BindOnce([]() {
    DefaultSearchManager::SetFallbackSearchEnginesDisabledForTesting(false);
  }));

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(template_url_service);
  template_url_service->SetUserSelectedDefaultSearchProvider(nullptr);

  std::unique_ptr<ToolRequest> action = MakeTemplateUrlSearchRequest(
      *active_tab(), /*site_url=*/std::nullopt, kQuery);
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kDefaultSearchProviderNotSet);
}

IN_PROC_BROWSER_TEST_F(ActorTemplateUrlSearchToolBrowserTest,
                       DefaultSearchProviderWithoutReplacementFails) {
  constexpr char kQuery[] = "test query";
  SetDefaultSearchProviderUrl(embedded_test_server()->GetURL(kStartUrlPath));

  std::unique_ptr<ToolRequest> action = MakeTemplateUrlSearchRequest(
      *active_tab(), /*site_url=*/std::nullopt, kQuery);
  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(action)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kSearchUrlGenerationFailed);
}

}  // namespace

}  // namespace actor
