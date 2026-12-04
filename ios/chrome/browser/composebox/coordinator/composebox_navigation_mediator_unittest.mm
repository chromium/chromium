// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/coordinator/composebox_navigation_mediator.h"

#import <memory>

#import "base/memory/raw_ptr.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"
#import "url/origin.h"
#import "url/url_constants.h"

namespace {

class ComposeboxNavigationMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
    FakeUrlLoadingBrowserAgent::InjectForBrowser(browser_.get());
    url_loader_ = FakeUrlLoadingBrowserAgent::FromUrlLoadingBrowserAgent(
        UrlLoadingBrowserAgent::FromBrowser(browser_.get()));
    mock_browser_coordinator_handler_ =
        OCMStrictProtocolMock(@protocol(BrowserCoordinatorCommands));
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    PlatformTest::TearDown();
  }

  struct AddedWebState {
    raw_ptr<web::FakeWebState> web_state;
    raw_ptr<web::FakeNavigationManager> navigation_manager;
    raw_ptr<web::FakeWebFramesManager> frames_manager;
  };

  // Inserts a FakeWebState with `url` and a main frame with `origin`,
  // optionally activating it.
  AddedWebState AddWebState(const GURL& url,
                            const url::Origin& origin,
                            bool activate = true) {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    web_state->SetCurrentURL(url);
    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    web::FakeNavigationManager* raw_navigation_manager =
        navigation_manager.get();
    web_state->SetNavigationManager(std::move(navigation_manager));
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager->AddWebFrame(web::FakeWebFrame::CreateMainWebFrame(origin));
    web::FakeWebFramesManager* raw_frames_manager = frames_manager.get();
    web_state->SetWebFramesManager(web::ContentWorld::kPageContentWorld,
                                   std::move(frames_manager));
    web::FakeWebState* raw_web_state = web_state.get();
    WebStateList::InsertionParams params =
        WebStateList::InsertionParams::Automatic();
    if (activate) {
      params = params.Activate();
    }
    browser_->GetWebStateList()->InsertWebState(std::move(web_state), params);
    return {raw_web_state, raw_navigation_manager, raw_frames_manager};
  }

  // Creates `mediator_`, capturing the active tab's current page as the target.
  void CreateMediator() {
    mediator_ = [[ComposeboxNavigationMediator alloc]
        initWithUrlLoadingBrowserAgent:url_loader_
             browserCoordinatorHandler:mock_browser_coordinator_handler_];
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<FakeUrlLoadingBrowserAgent> url_loader_ = nullptr;
  id mock_browser_coordinator_handler_;
  ComposeboxNavigationMediator* mediator_;
};

// Tests that loading a non-JavaScript URL forwards to UrlLoadingBrowserAgent
// and dismisses the composebox.
TEST_F(ComposeboxNavigationMediatorTest, LoadsNormalURLAndDismisses) {
  const GURL page_url("https://example.com/page");
  AddWebState(page_url, url::Origin::Create(page_url));
  CreateMediator();

  const GURL target_url("https://chromium.org/");
  OCMExpect([mock_browser_coordinator_handler_ hideComposebox]);
  [mediator_ loadURLParams:UrlLoadParams::InCurrentTab(target_url)];

  EXPECT_EQ(1, url_loader_->load_current_tab_call_count);
  EXPECT_EQ(target_url, url_loader_->last_params.web_params.url);
  EXPECT_EQ(0, url_loader_->load_javascript_url_call_count);
  EXPECT_OCMOCK_VERIFY(mock_browser_coordinator_handler_);
}

// Tests that after `-disconnect`, loading normal or `javascript:` URLs does
// neither URL loading nor composebox dismissal.
TEST_F(ComposeboxNavigationMediatorTest, DoesNothingAfterDisconnect) {
  const GURL page_url("https://example.com/page");
  AddWebState(page_url, url::Origin::Create(page_url));
  CreateMediator();

  [mediator_ disconnect];
  [mediator_
      loadURLParams:UrlLoadParams::InCurrentTab(GURL("https://chromium.org/"))];
  [mediator_
      loadURLParams:UrlLoadParams::InCurrentTab(GURL("javascript:void(0)"))];

  EXPECT_EQ(0, url_loader_->load_current_tab_call_count);
  EXPECT_EQ(0, url_loader_->load_javascript_url_call_count);
  EXPECT_OCMOCK_VERIFY(mock_browser_coordinator_handler_);
}

// Tests that a `javascript:` URL runs when the active tab is still on the
// initial page, and dismisses the composebox.
TEST_F(ComposeboxNavigationMediatorTest, RunsJavaScriptURLOnUnchangedPage) {
  const GURL page_url("https://example.com/page");
  AddWebState(page_url, url::Origin::Create(page_url));
  CreateMediator();

  const GURL js_url("javascript:void(0)");
  OCMExpect([mock_browser_coordinator_handler_ hideComposebox]);
  [mediator_ loadURLParams:UrlLoadParams::InCurrentTab(js_url)];

  EXPECT_EQ(1, url_loader_->load_javascript_url_call_count);
  EXPECT_EQ(js_url, url_loader_->last_javascript_url);
  EXPECT_EQ(0, url_loader_->load_current_tab_call_count);
  EXPECT_OCMOCK_VERIFY(mock_browser_coordinator_handler_);
}

// Tests that a `javascript:` URL runs on an unchanged page with an opaque
// origin.
TEST_F(ComposeboxNavigationMediatorTest,
       RunsJavaScriptURLOnUnchangedOpaqueOriginPage) {
  const GURL page_url(url::kAboutBlankURL);
  AddWebState(page_url, url::Origin());
  CreateMediator();

  const GURL js_url("javascript:void(0)");
  OCMExpect([mock_browser_coordinator_handler_ hideComposebox]);
  [mediator_ loadURLParams:UrlLoadParams::InCurrentTab(js_url)];

  EXPECT_EQ(1, url_loader_->load_javascript_url_call_count);
  EXPECT_EQ(js_url, url_loader_->last_javascript_url);
  EXPECT_EQ(0, url_loader_->load_current_tab_call_count);
  EXPECT_OCMOCK_VERIFY(mock_browser_coordinator_handler_);
}

// Tests that a `javascript:` URL doesn't run if the active tab navigated away
// while the composebox was open.
TEST_F(ComposeboxNavigationMediatorTest, BlocksJavaScriptURLAfterNavigation) {
  const GURL page_url("https://example.com/page");
  AddedWebState added = AddWebState(page_url, url::Origin::Create(page_url));
  CreateMediator();

  added.web_state->SetCurrentURL(GURL("https://other.example/"));
  OCMExpect([mock_browser_coordinator_handler_ hideComposebox]);
  [mediator_
      loadURLParams:UrlLoadParams::InCurrentTab(GURL("javascript:void(0)"))];

  EXPECT_EQ(0, url_loader_->load_javascript_url_call_count);
  EXPECT_OCMOCK_VERIFY(mock_browser_coordinator_handler_);
}

// Tests that a `javascript:` URL doesn't run if the active tab switched to
// another tab with the same URL and origin while the composebox was open.
TEST_F(ComposeboxNavigationMediatorTest,
       BlocksJavaScriptURLWhenActiveTabSwitches) {
  const GURL page_url("https://example.com/page");
  const url::Origin origin = url::Origin::Create(page_url);
  AddWebState(page_url, origin, /*activate=*/true);
  AddWebState(page_url, origin, /*activate=*/false);
  CreateMediator();

  browser_->GetWebStateList()->ActivateWebStateAt(1);
  OCMExpect([mock_browser_coordinator_handler_ hideComposebox]);
  [mediator_
      loadURLParams:UrlLoadParams::InCurrentTab(GURL("javascript:void(0)"))];

  EXPECT_EQ(0, url_loader_->load_javascript_url_call_count);
  EXPECT_OCMOCK_VERIFY(mock_browser_coordinator_handler_);
}

// Tests that a `javascript:` URL doesn't run if a navigation is pending on the
// active tab.
TEST_F(ComposeboxNavigationMediatorTest,
       BlocksJavaScriptURLWhenNavigationPending) {
  const GURL page_url("https://example.com/page");
  AddedWebState added = AddWebState(page_url, url::Origin::Create(page_url));
  CreateMediator();

  std::unique_ptr<web::NavigationItem> pending_item =
      web::NavigationItem::Create();
  pending_item->SetURL(GURL("https://other.example/"));
  added.navigation_manager->SetPendingItem(pending_item.get());
  OCMExpect([mock_browser_coordinator_handler_ hideComposebox]);
  [mediator_
      loadURLParams:UrlLoadParams::InCurrentTab(GURL("javascript:void(0)"))];

  EXPECT_EQ(0, url_loader_->load_javascript_url_call_count);
  EXPECT_OCMOCK_VERIFY(mock_browser_coordinator_handler_);
}

// Tests that a `javascript:` URL doesn't run if the main frame origin changed
// while the URL stayed the same.
TEST_F(ComposeboxNavigationMediatorTest, BlocksJavaScriptURLWhenOriginChanges) {
  const GURL page_url(url::kAboutBlankURL);
  // Each default-constructed `url::Origin()` creates an opaque origin with a
  // unique nonce, so the replacement frame below has a distinct origin.
  AddedWebState added = AddWebState(page_url, url::Origin());
  CreateMediator();

  added.frames_manager->RemoveWebFrame(web::kMainFakeFrameId);
  added.frames_manager->AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(url::Origin()));
  OCMExpect([mock_browser_coordinator_handler_ hideComposebox]);
  [mediator_
      loadURLParams:UrlLoadParams::InCurrentTab(GURL("javascript:void(0)"))];

  EXPECT_EQ(0, url_loader_->load_javascript_url_call_count);
  EXPECT_OCMOCK_VERIFY(mock_browser_coordinator_handler_);
}

}  // namespace
