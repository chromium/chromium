// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/site_based_search_tool_request.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/actor/actor_surface_impl.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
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

class SiteBasedSearchToolRequestTest : public testing::Test {
 public:
  SiteBasedSearchToolRequestTest() = default;
  ~SiteBasedSearchToolRequestTest() override = default;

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

// Fails with kSiteBasedSearchNotAvailable when the TemplateURLService has not
// loaded yet (and does not trigger Load()).
TEST_F(SiteBasedSearchToolRequestTest, FailsWhenTemplateURLServiceNotLoaded) {
  template_url_service_->set_disable_load(true);
  ASSERT_FALSE(template_url_service_->loaded());
  AddSiteSearch("example.com");

  SiteBasedSearchToolRequest request(actor_surface_->GetHandle(),
                                     GURL("https://example.com/"), "kittens");

  ToolRequest::CreateToolResult result =
      request.CreateTool(TaskId(1), delegate_);
  EXPECT_EQ(result.result->code,
            mojom::ActionResultCode::kSiteBasedSearchNotAvailable);
  EXPECT_FALSE(result.tool);
  EXPECT_FALSE(template_url_service_->loaded());
}

TEST_F(SiteBasedSearchToolRequestTest, FailsWhenSiteHasNoRegistrableDomain) {
  template_url_service_->Load();
  ASSERT_TRUE(template_url_service_->loaded());

  SiteBasedSearchToolRequest request(actor_surface_->GetHandle(),
                                     GURL("http://localhost:8080/"), "status");

  ToolRequest::CreateToolResult result =
      request.CreateTool(TaskId(1), delegate_);
  EXPECT_EQ(result.result->code,
            mojom::ActionResultCode::kSiteBasedSearchNotAvailable);
  EXPECT_FALSE(result.tool);
}

}  // namespace
}  // namespace actor
