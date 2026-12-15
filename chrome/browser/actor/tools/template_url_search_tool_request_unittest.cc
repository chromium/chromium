// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/template_url_search_tool_request.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/actor/actor_surface_impl.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/search_engines/default_search_manager.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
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

  ToolRequest::CreateToolResult CreateTool(std::optional<GURL> site_url,
                                           const std::string& query) {
    return TemplateUrlSearchToolRequest(actor_surface_->GetHandle(),
                                        std::move(site_url), query)
        .CreateTool(TaskId(), delegate_);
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

// With a search engine for the site, navigates to the site's search results
// URL.
TEST_F(TemplateUrlSearchToolRequestTest, NavigatesToSiteSearchUrl) {
  template_url_service_->Load();
  ASSERT_TRUE(template_url_service_->loaded());
  AddSiteSearch("example.com");

  ToolRequest::CreateToolResult result =
      CreateTool(GURL("https://example.com/"), "  kittens ");
  ASSERT_TRUE(result.tool);
  EXPECT_EQ(result.result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(result.tool->DebugString(),
            "NavigateTool[https://example.com/search?q=kittens]");
}

// Fails with kSiteBasedSearchNotAvailable, which callers can fall back on,
// when the site has no search engine.
TEST_F(TemplateUrlSearchToolRequestTest, FailsWhenSiteHasNoSearchEngine) {
  template_url_service_->Load();
  ASSERT_TRUE(template_url_service_->loaded());

  ToolRequest::CreateToolResult result =
      CreateTool(GURL("https://example.com/"), "kittens");
  EXPECT_FALSE(result.tool);
  EXPECT_EQ(result.result->code,
            mojom::ActionResultCode::kSiteBasedSearchNotAvailable);
}

// Fails when the TemplateURLService has not loaded yet (and does not trigger
// Load()).
TEST_F(TemplateUrlSearchToolRequestTest, FailsWhenTemplateURLServiceNotLoaded) {
  template_url_service_->set_disable_load(true);
  ASSERT_FALSE(template_url_service_->loaded());
  AddSiteSearch("example.com");

  ToolRequest::CreateToolResult result =
      CreateTool(GURL("https://example.com/"), "kittens");
  EXPECT_FALSE(result.tool);
  EXPECT_EQ(result.result->code,
            mojom::ActionResultCode::kSearchServiceUnavailable);
  EXPECT_FALSE(template_url_service_->loaded());
}

TEST_F(TemplateUrlSearchToolRequestTest, FailsWhenSiteHasNoRegistrableDomain) {
  template_url_service_->Load();
  ASSERT_TRUE(template_url_service_->loaded());

  ToolRequest::CreateToolResult result =
      CreateTool(GURL("http://localhost:8080/"), "status");
  EXPECT_FALSE(result.tool);
  EXPECT_EQ(result.result->code, mojom::ActionResultCode::kArgumentsInvalid);
}

TEST_F(TemplateUrlSearchToolRequestTest, FailsWhenQueryIsBlank) {
  template_url_service_->Load();
  ASSERT_TRUE(template_url_service_->loaded());
  AddSiteSearch("example.com");

  ToolRequest::CreateToolResult empty_site =
      CreateTool(GURL("https://example.com/"), "");
  EXPECT_FALSE(empty_site.tool);
  EXPECT_EQ(empty_site.result->code,
            mojom::ActionResultCode::kArgumentsInvalid);

  ToolRequest::CreateToolResult whitespace_site =
      CreateTool(GURL("https://example.com/"), "   ");
  EXPECT_FALSE(whitespace_site.tool);
  EXPECT_EQ(whitespace_site.result->code,
            mojom::ActionResultCode::kArgumentsInvalid);

  ToolRequest::CreateToolResult whitespace_default =
      CreateTool(std::nullopt, "   ");
  EXPECT_FALSE(whitespace_default.tool);
  EXPECT_EQ(whitespace_default.result->code,
            mojom::ActionResultCode::kArgumentsInvalid);
}

// With nullopt `site_url`, navigates using the profile's default search
// engine, including HTTP URLs and before `TemplateURLService` finishes loading.
TEST_F(TemplateUrlSearchToolRequestTest, NavigatesToDefaultSearchUrl) {
  template_url_service_->set_disable_load(true);
  ASSERT_FALSE(template_url_service_->loaded());
  SetDefaultSearchProviderUrl("http://search.example.com/?q={searchTerms}");

  ToolRequest::CreateToolResult result = CreateTool(std::nullopt, "  kittens ");
  ASSERT_TRUE(result.tool);
  EXPECT_EQ(result.result->code, mojom::ActionResultCode::kOk);
  EXPECT_EQ(result.tool->DebugString(),
            "NavigateTool[http://search.example.com/?q=kittens]");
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

  ToolRequest::CreateToolResult result = CreateTool(std::nullopt, "kittens");
  EXPECT_FALSE(result.tool);
  EXPECT_EQ(result.result->code,
            mojom::ActionResultCode::kDefaultSearchProviderNotSet);
}

TEST_F(TemplateUrlSearchToolRequestTest,
       FailsWhenDefaultSearchProviderLacksReplacement) {
  SetDefaultSearchProviderUrl("https://search.example.com/static");

  ToolRequest::CreateToolResult result = CreateTool(std::nullopt, "kittens");
  EXPECT_FALSE(result.tool);
  EXPECT_EQ(result.result->code,
            mojom::ActionResultCode::kSearchUrlGenerationFailed);
}

}  // namespace
}  // namespace actor
