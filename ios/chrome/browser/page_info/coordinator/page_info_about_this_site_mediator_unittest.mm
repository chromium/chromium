// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/page_info/coordinator/page_info_about_this_site_mediator.h"

#import <memory>
#import <optional>
#import <vector>

#import "base/memory/raw_ptr.h"
#import "components/optimization_guide/core/hints/optimization_guide_decision.h"
#import "components/optimization_guide/core/hints/optimization_metadata.h"
#import "components/page_info/core/about_this_site_service.h"
#import "components/search_engines/search_engines_test_environment.h"
#import "components/search_engines/template_url_service.h"
#import "ios/chrome/browser/page_info/ui/page_info_about_this_site_consumer.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

namespace {

// `AboutThisSiteService` that records the URL it is queried for and never has
// information for it.
class FakeAboutThisSiteService : public page_info::AboutThisSiteService {
 public:
  explicit FakeAboutThisSiteService(TemplateURLService* template_url_service)
      : AboutThisSiteService(/*optimization_guide_decider=*/nullptr,
                             /*is_off_the_record=*/false,
                             /*prefs=*/nullptr,
                             template_url_service) {}

  // Returns the URL of the last query, or an empty URL if none happened.
  const GURL& last_queried_url() const { return last_queried_url_; }

 private:
  // page_info::AboutThisSiteService:
  bool IsOptimizationGuideAllowed() const override { return true; }
  optimization_guide::OptimizationGuideDecision CanApplyOptimization(
      const GURL& url,
      optimization_guide::OptimizationMetadata* metadata) const override {
    last_queried_url_ = url;
    return optimization_guide::OptimizationGuideDecision::kFalse;
  }

  mutable GURL last_queried_url_;
};

}  // namespace

// Tests for `PageInfoAboutThisSiteMediator`.
class PageInfoAboutThisSiteMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    search_engines_test_environment_.template_url_service()->Load();
    service_.emplace(search_engines_test_environment_.template_url_service());

    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager_ = navigation_manager.get();
    web_state_.SetNavigationManager(std::move(navigation_manager));

    mediator_ = [[PageInfoAboutThisSiteMediator alloc]
        initWithWebState:&web_state_
                 service:&service_.value()];
  }

  // Returns a navigation item for `url`, owned by the fixture.
  web::NavigationItem* CreateItem(const GURL& url) {
    items_.push_back(web::NavigationItem::Create());
    items_.back()->SetURL(url);
    return items_.back().get();
  }

  web::WebTaskEnvironment task_environment_;
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
  std::optional<FakeAboutThisSiteService> service_;
  // Declared before `web_state_` so that they outlive the navigation manager.
  std::vector<std::unique_ptr<web::NavigationItem>> items_;
  web::FakeWebState web_state_;
  raw_ptr<web::FakeNavigationManager> navigation_manager_;
  PageInfoAboutThisSiteMediator* mediator_;
};

// Tests that the committed page is queried rather than a pending navigation.
TEST_F(PageInfoAboutThisSiteMediatorTest, QueriesCommittedPage) {
  const GURL committed_url("https://committed.test/");
  navigation_manager_->SetLastCommittedItem(CreateItem(committed_url));
  navigation_manager_->SetVisibleItem(
      CreateItem(GURL("https://pending.test/")));

  mediator_.consumer =
      OCMProtocolMock(@protocol(PageInfoAboutThisSiteConsumer));

  EXPECT_EQ(committed_url, service_->last_queried_url());
}

// Tests that nothing is queried or dispatched before the first commit.
TEST_F(PageInfoAboutThisSiteMediatorTest, DoesNotQueryWithoutCommittedItem) {
  navigation_manager_->SetVisibleItem(
      CreateItem(GURL("https://pending.test/")));
  id consumer = OCMStrictProtocolMock(@protocol(PageInfoAboutThisSiteConsumer));

  mediator_.consumer = consumer;

  EXPECT_TRUE(service_->last_queried_url().is_empty());
  EXPECT_OCMOCK_VERIFY(consumer);
}
