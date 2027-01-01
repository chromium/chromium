// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/template_url_search_tool_request.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_surface_impl.h"
#include "chrome/browser/actor/execution_engine_dispatcher.h"
#include "chrome/browser/actor/tools/navigate_tool_request.h"
#include "chrome/browser/actor/tools/open_url_tool_request.h"
#include "chrome/browser/actor/tools/tab_disposition.h"
#include "chrome/browser/actor/tools/tab_management_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/search_engines/default_search_manager.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_web_contents_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace actor {
namespace {

class TemplateUrlSearchToolRequestTest : public testing::Test {
 public:
  TemplateUrlSearchToolRequestTest() = default;
  ~TemplateUrlSearchToolRequestTest() override = default;

  void SetUp() override {
    profile_ = TestingProfile::Builder().Build();
    TemplateURLServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile_.get(),
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
    template_url_service_ =
        TemplateURLServiceFactory::GetForProfile(profile_.get());
    ASSERT_TRUE(template_url_service_);

    web_contents_ = web_contents_factory_.CreateWebContents(profile_.get());
    mock_tab_ = std::make_unique<tabs::MockTabInterface>();
    ON_CALL(*mock_tab_, GetContents())
        .WillByDefault(testing::Return(web_contents_));
    actor_surface_ = std::make_unique<ActorSurfaceImpl>(
        ActorSurfaceHandle::CreateForTesting(), mock_tab_->GetHandle());

    ON_CALL(delegate_, GetProfile())
        .WillByDefault(testing::ReturnRef(*profile_));
    ON_CALL(delegate_, GetJournal())
        .WillByDefault(testing::ReturnRef(journal_));
  }

  void TearDown() override {
    actor_surface_.reset();
    mock_tab_.reset();
    web_contents_ = nullptr;
    template_url_service_ = nullptr;
  }

  void AddSiteSearch(const std::string& host) {
    const GURL site_url("https://" + host + "/");
    TemplateURLData data;
    data.SetURL("https://" + host + "/search?q={searchTerms}");
    data.SetShortName(u"SiteSearch");
    data.SetKeyword(TemplateURL::GenerateKeyword(site_url));
    ASSERT_TRUE(
        template_url_service_->Add(std::make_unique<TemplateURL>(data)));
  }

  void SetDefaultSearchProviderUrl(const std::string& search_url) {
    TemplateURLData data;
    data.SetURL(search_url);
    data.SetShortName(u"DefaultSearch");
    data.SetKeyword(u"default");
    TemplateURL* default_url =
        template_url_service_->Add(std::make_unique<TemplateURL>(data));
    ASSERT_TRUE(default_url);
    template_url_service_->SetUserSelectedDefaultSearchProvider(default_url);
  }

  struct DispatchedSearch {
    GURL url;
    OpenUrlToolRequest::TargetTab target_tab;
  };

  DispatchedSearch DispatchSearch(
      std::optional<GURL> site_url,
      const std::string& query,
      TabDisposition tab_disposition = TabDisposition::kDefault) {
    TemplateUrlSearchToolRequest request(actor_surface_->GetHandle(),
                                         std::move(site_url), query,
                                         tab_disposition);
    std::unique_ptr<ExecutionEngineDispatcher> dispatcher =
        request.CreateDispatcher();
    CHECK(dispatcher);
    ExecutionEngineDispatcher::NextAction first =
        dispatcher->GetNext(delegate_);
    CHECK(std::holds_alternative<std::unique_ptr<ToolRequest>>(first));
    const ToolRequest& first_req =
        *std::get<std::unique_ptr<ToolRequest>>(first);
    if (first_req.Name() == NavigateToolRequest::kName) {
      return {static_cast<const NavigateToolRequest&>(first_req).url(),
              OpenUrlToolRequest::TargetTab::kExistingTab};
    }
    CHECK_EQ(first_req.Name(), "OpenUrlValidate");
    const GURL url = first_req.GetURLForJournal();
    const base::TimeTicks now = base::TimeTicks::Now();
    dispatcher->OnToolCompleted(
        ToolResultWithLatencyInfo(now, now, MakeOkResult(), first_req.Name()));
    ExecutionEngineDispatcher::NextAction second =
        dispatcher->GetNext(delegate_);
    CHECK(std::holds_alternative<std::unique_ptr<ToolRequest>>(second));
    CHECK_EQ(std::get<std::unique_ptr<ToolRequest>>(second)->Name(),
             CreateTabToolRequest::kName);
    return {url, OpenUrlToolRequest::TargetTab::kNewForegroundTab};
  }

  mojom::ActionResultPtr CreateFailingTool(
      std::optional<GURL> site_url,
      const std::string& query,
      TabDisposition tab_disposition = TabDisposition::kDefault) {
    TemplateUrlSearchToolRequest request(actor_surface_->GetHandle(),
                                         std::move(site_url), query,
                                         tab_disposition);
    CHECK(!request.CreateDispatcher());
    ToolRequest::CreateToolResult result =
        request.CreateTool(TaskId(), delegate_);
    CHECK(!result.tool);
    return std::move(result.result);
  }

  void NavigateTab(const GURL& url) {
    content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents_,
                                                               url);
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<TemplateURLService> template_url_service_ = nullptr;
  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
  std::unique_ptr<tabs::MockTabInterface> mock_tab_;
  std::unique_ptr<ActorSurfaceImpl> actor_surface_;
  AggregatedJournal journal_;
  testing::NiceMock<MockToolDelegate> delegate_;
};

// With a search engine for the site, delegates via OpenUrlToolRequest's
// dispatcher for the site's search results URL.
TEST_F(TemplateUrlSearchToolRequestTest, NavigatesToSiteSearchUrl) {
  template_url_service_->Load();
  ASSERT_TRUE(template_url_service_->loaded());
  AddSiteSearch("example.com");

  DispatchedSearch search =
      DispatchSearch(GURL("https://example.com/"), "  kittens ");
  EXPECT_EQ(search.url, GURL("https://example.com/search?q=kittens"));
  // Empty/blank initial page reuses the current tab.
  EXPECT_EQ(search.target_tab, OpenUrlToolRequest::TargetTab::kExistingTab);
}

TEST_F(TemplateUrlSearchToolRequestTest,
       SiteSearchOnOtherContentPageOpensNewTabAndRespectsOverrides) {
  template_url_service_->Load();
  ASSERT_TRUE(template_url_service_->loaded());
  AddSiteSearch("example.com");
  NavigateTab(GURL("https://other.test/article.html"));

  DispatchedSearch default_search =
      DispatchSearch(GURL("https://example.com/"), "kittens");
  EXPECT_EQ(default_search.target_tab,
            OpenUrlToolRequest::TargetTab::kNewForegroundTab);

  DispatchedSearch existing_search = DispatchSearch(
      GURL("https://example.com/"), "kittens", TabDisposition::kExistingTab);
  EXPECT_EQ(existing_search.target_tab,
            OpenUrlToolRequest::TargetTab::kExistingTab);

  NavigateTab(GURL("https://www.example.com/product/1"));
  DispatchedSearch new_tab_search =
      DispatchSearch(GURL("https://example.com/"), "kittens",
                     TabDisposition::kNewForegroundTab);
  EXPECT_EQ(new_tab_search.target_tab,
            OpenUrlToolRequest::TargetTab::kNewForegroundTab);
}

// Fails with kSiteBasedSearchNotAvailable, which callers can fall back on,
// when the site has no search engine.
TEST_F(TemplateUrlSearchToolRequestTest, FailsWhenSiteHasNoSearchEngine) {
  template_url_service_->Load();
  ASSERT_TRUE(template_url_service_->loaded());

  mojom::ActionResultPtr result =
      CreateFailingTool(GURL("https://example.com/"), "kittens");
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kSiteBasedSearchNotAvailable);
}

// Returns kTabWentAway instead of kSiteBasedSearchNotAvailable when the target
// surface is gone, even for a site without a registered search engine.
TEST_F(TemplateUrlSearchToolRequestTest,
       ReturnsTabWentAwayWhenSurfaceMissingForUnregisteredSite) {
  template_url_service_->Load();
  ASSERT_TRUE(template_url_service_->loaded());

  TemplateUrlSearchToolRequest request(ActorSurfaceHandle::CreateForTesting(),
                                       GURL("https://example.com/"), "kittens",
                                       TabDisposition::kExistingTab);
  EXPECT_FALSE(request.CreateDispatcher());
  ToolRequest::CreateToolResult result =
      request.CreateTool(TaskId(), delegate_);
  ASSERT_FALSE(result.tool);
  EXPECT_EQ(result.result->code, mojom::ActionResultCode::kTabWentAway);
}

// Fails when the TemplateURLService has not loaded yet (and does not trigger
// Load()).
TEST_F(TemplateUrlSearchToolRequestTest, FailsWhenTemplateURLServiceNotLoaded) {
  template_url_service_->set_disable_load(true);
  ASSERT_FALSE(template_url_service_->loaded());
  AddSiteSearch("example.com");

  mojom::ActionResultPtr result =
      CreateFailingTool(GURL("https://example.com/"), "kittens");
  EXPECT_EQ(result->code, mojom::ActionResultCode::kSearchServiceUnavailable);
  EXPECT_FALSE(template_url_service_->loaded());
}

TEST_F(TemplateUrlSearchToolRequestTest, FailsWhenSiteHasNoRegistrableDomain) {
  template_url_service_->Load();
  ASSERT_TRUE(template_url_service_->loaded());

  mojom::ActionResultPtr result =
      CreateFailingTool(GURL("http://localhost:8080/"), "status");
  EXPECT_EQ(result->code, mojom::ActionResultCode::kArgumentsInvalid);
}

TEST_F(TemplateUrlSearchToolRequestTest, FailsWhenQueryIsBlank) {
  template_url_service_->Load();
  ASSERT_TRUE(template_url_service_->loaded());
  AddSiteSearch("example.com");

  EXPECT_EQ(CreateFailingTool(GURL("https://example.com/"), "")->code,
            mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_EQ(CreateFailingTool(GURL("https://example.com/"), "   ")->code,
            mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_EQ(CreateFailingTool(std::nullopt, "   ")->code,
            mojom::ActionResultCode::kArgumentsInvalid);
}

// With nullopt `site_url`, navigates using the profile's default search
// engine, including HTTP URLs and before `TemplateURLService` finishes loading.
TEST_F(TemplateUrlSearchToolRequestTest, NavigatesToDefaultSearchUrl) {
  template_url_service_->set_disable_load(true);
  ASSERT_FALSE(template_url_service_->loaded());
  SetDefaultSearchProviderUrl("http://search.example.com/?q={searchTerms}");

  DispatchedSearch search = DispatchSearch(std::nullopt, "  kittens ");
  EXPECT_EQ(search.url, GURL("http://search.example.com/?q=kittens"));
  EXPECT_EQ(search.target_tab, OpenUrlToolRequest::TargetTab::kExistingTab);
}

TEST_F(TemplateUrlSearchToolRequestTest,
       DefaultSearchDispositionPolicyAndOverrides) {
  SetDefaultSearchProviderUrl(
      "https://search.example.com/search?q={searchTerms}");

  // DSE SERP stays in the current tab by default.
  NavigateTab(GURL("https://search.example.com/search?q=dogs"));
  EXPECT_EQ(DispatchSearch(std::nullopt, "kittens").target_tab,
            OpenUrlToolRequest::TargetTab::kExistingTab);

  // Content page opens a new foreground tab by default.
  NavigateTab(GURL("https://news.example.org/article"));
  EXPECT_EQ(DispatchSearch(std::nullopt, "kittens").target_tab,
            OpenUrlToolRequest::TargetTab::kNewForegroundTab);

  // Explicit override forces kExistingTab even on a content page.
  EXPECT_EQ(
      DispatchSearch(std::nullopt, "kittens", TabDisposition::kExistingTab)
          .target_tab,
      OpenUrlToolRequest::TargetTab::kExistingTab);

  // Explicit override forces kNewForegroundTab even on NTP.
  NavigateTab(GURL(chrome::kChromeUINewTabURL));
  EXPECT_EQ(
      DispatchSearch(std::nullopt, "kittens", TabDisposition::kNewForegroundTab)
          .target_tab,
      OpenUrlToolRequest::TargetTab::kNewForegroundTab);
}

TEST_F(TemplateUrlSearchToolRequestTest, FailsWhenDefaultSearchProviderNotSet) {
  // Set a user-selected DSE first so clearing it triggers a pref-change
  // notification that refreshes `TemplateURLService`'s cached DSE to null once
  // fallbacks are disabled.
  SetDefaultSearchProviderUrl("https://search.example.com/?q={searchTerms}");
  DefaultSearchManager::SetFallbackSearchEnginesDisabledForTesting(true);
  base::ScopedClosureRunner reset_fallback(base::BindOnce([]() {
    DefaultSearchManager::SetFallbackSearchEnginesDisabledForTesting(false);
  }));
  template_url_service_->SetUserSelectedDefaultSearchProvider(nullptr);
  ASSERT_FALSE(template_url_service_->GetDefaultSearchProvider());

  mojom::ActionResultPtr result = CreateFailingTool(std::nullopt, "kittens");
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kDefaultSearchProviderNotSet);
}

TEST_F(TemplateUrlSearchToolRequestTest,
       FailsWhenDefaultSearchProviderLacksReplacement) {
  SetDefaultSearchProviderUrl("https://search.example.com/static");

  mojom::ActionResultPtr result = CreateFailingTool(std::nullopt, "kittens");
  EXPECT_EQ(result->code, mojom::ActionResultCode::kSearchUrlGenerationFailed);
}

}  // namespace
}  // namespace actor
