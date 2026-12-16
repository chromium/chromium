// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/content/web_state/content_web_state.h"

#import <vector>

#import "content/public/browser/render_frame_host.h"
#import "content/public/browser/visibility.h"
#import "content/public/browser/web_contents.h"
#import "content/public/browser/web_contents_delegate.h"
#import "content/public/browser/web_contents_observer.h"
#import "content/public/test/browser_task_environment.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_state_delegate.h"
#import "ios/web/public/test/fakes/fake_web_state_observer.h"
#import "ios/web/public/test/fakes/fake_web_state_policy_decider.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "ios/web/public/web_client.h"
#import "net/base/net_errors.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace web {

namespace {

// Records every page-load completion, including duplicate notifications.
class PageLoadCountingObserver : public FakeWebStateObserver {
 public:
  explicit PageLoadCountingObserver(WebState* web_state)
      : FakeWebStateObserver(web_state) {}

  const std::vector<PageLoadCompletionStatus>& load_results() const {
    return load_results_;
  }

 private:
  void PageLoaded(WebState* web_state,
                  PageLoadCompletionStatus load_completion_status) override {
    EXPECT_EQ(this->web_state(), web_state);
    load_results_.push_back(load_completion_status);
  }

  std::vector<PageLoadCompletionStatus> load_results_;
};

}  // namespace

class ContentWebStateTest : public PlatformTest {
 public:
  void SetUp() override {
    web::SetWebClient(&web_client_);
    content_web_state_ = std::make_unique<ContentWebState>(
        WebState::CreateParams(browser_state()));
  }

  FakeBrowserState* browser_state() { return &browser_state_; }
  ContentWebState* content_web_state() { return content_web_state_.get(); }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  FakeBrowserState browser_state_;
  FakeWebClient web_client_;
  // The web state for testing.
  std::unique_ptr<ContentWebState> content_web_state_;
};

// Test if WasShown/WasHidden/IsVisible methods work correctly when a web
// contents's visibility is changed.
TEST_F(ContentWebStateTest, VisibilityTest) {
  auto observer = std::make_unique<FakeWebStateObserver>(content_web_state());
  EXPECT_EQ(content_web_state(), observer->web_state());
  EXPECT_TRUE(content_web_state()->IsVisible());

  // Check if the observer receives the web state, and the IsVisible returns
  // false.
  content_web_state()->GetWebContents()->WasHidden();
  ASSERT_TRUE(observer->was_hidden_info());
  EXPECT_EQ(content_web_state(), observer->was_hidden_info()->web_state);
  EXPECT_FALSE(content_web_state()->IsVisible());

  // Check if the observer receives the web state, and the IsVisible returns
  // true.
  content_web_state()->GetWebContents()->WasShown();
  ASSERT_TRUE(observer->was_shown_info());
  EXPECT_EQ(content_web_state(), observer->was_shown_info()->web_state);
  EXPECT_TRUE(content_web_state()->IsVisible());
}

// A completed document produces both content callbacks, but only one PageLoaded
// notification. Repeated loads of the same URL must each notify observers.
TEST_F(ContentWebStateTest, PageLoadedOncePerMainFrameLoad) {
  PageLoadCountingObserver observer(content_web_state());
  content::WebContentsObserver* content_observer = content_web_state();
  content::RenderFrameHost* main_frame =
      content_web_state()->GetWebContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(main_frame);
  ASSERT_TRUE(main_frame->IsInPrimaryMainFrame());
  const GURL url("https://chromium.test/page");

  content_observer->DocumentOnLoadCompletedInPrimaryMainFrame();
  content_observer->DidFinishLoad(main_frame, url);
  EXPECT_THAT(observer.load_results(),
              testing::ElementsAre(PageLoadCompletionStatus::SUCCESS));

  content_observer->DocumentOnLoadCompletedInPrimaryMainFrame();
  content_observer->DidFinishLoad(main_frame, url);
  EXPECT_THAT(observer.load_results(),
              testing::ElementsAre(PageLoadCompletionStatus::SUCCESS,
                                   PageLoadCompletionStatus::SUCCESS));
}

TEST_F(ContentWebStateTest, PageLoadedReportsMainFrameLoadFailure) {
  PageLoadCountingObserver observer(content_web_state());
  content::WebContentsObserver* content_observer = content_web_state();
  content::RenderFrameHost* main_frame =
      content_web_state()->GetWebContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(main_frame);
  ASSERT_TRUE(main_frame->IsInPrimaryMainFrame());

  content_observer->DidFailLoad(main_frame, GURL("https://chromium.test/page"),
                                net::ERR_FAILED);
  EXPECT_THAT(observer.load_results(),
              testing::ElementsAre(PageLoadCompletionStatus::FAILURE));
}

// Native frame resizing must not also reserve toolbar space in Blink.
TEST_F(ContentWebStateTest, NativeFrameDoesNotReserveBrowserControls) {
  const UIEdgeInsets insets = UIEdgeInsetsMake(59, 0, 134, 0);
  content_web_state()->GetView().frame =
      UIEdgeInsetsInsetRect(CGRectMake(0, 0, 390, 844), insets);
  id<CRWWebViewProxy> proxy = content_web_state()->GetWebViewProxy();
  proxy.shouldUseViewContentInset = NO;
  proxy.contentInset = insets;

  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(insets, proxy.contentInset));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      UIEdgeInsetsZero, proxy.scrollViewProxy.contentInset));
  content::WebContentsDelegate* delegate =
      content_web_state()->GetWebContents()->GetDelegate();
  EXPECT_EQ(0, delegate->GetTopControlsHeight());
  EXPECT_EQ(0, delegate->GetBottomControlsHeight());
}

// Full-size views apply obscured insets natively, with no extra Blink controls.
TEST_F(ContentWebStateTest, NativeObscuredInsetsDoNotReserveBrowserControls) {
  content_web_state()->GetView().frame = CGRectMake(0, 0, 390, 844);
  id<CRWWebViewProxy> proxy = content_web_state()->GetWebViewProxy();
  proxy.shouldUseViewContentInset = YES;
  const UIEdgeInsets insets = UIEdgeInsetsMake(109, 0, 78, 0);
  [proxy setObscuredInsets:insets];

  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      insets, proxy.scrollViewProxy.contentInset));
  content::WebContentsDelegate* delegate =
      content_web_state()->GetWebContents()->GetDelegate();
  EXPECT_EQ(0, delegate->GetTopControlsHeight());
  EXPECT_EQ(0, delegate->GetBottomControlsHeight());
}

// Switching layout modes preserves padding while clearing the old strategy.
TEST_F(ContentWebStateTest, ContentInsetModeTransition) {
  id<CRWWebViewProxy> proxy = content_web_state()->GetWebViewProxy();
  const UIEdgeInsets insets = UIEdgeInsetsMake(50, 4, 40, 6);
  proxy.contentInset = insets;
  proxy.shouldUseViewContentInset = YES;
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      insets, proxy.scrollViewProxy.contentInset));

  const UIEdgeInsets updated_insets = UIEdgeInsetsMake(20, 2, 10, 3);
  proxy.scrollViewProxy.contentInset = updated_insets;
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(updated_insets, proxy.contentInset));
  proxy.shouldUseViewContentInset = NO;
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(updated_insets, proxy.contentInset));
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(updated_insets, proxy.obscuredInsets));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      UIEdgeInsetsZero, proxy.scrollViewProxy.contentInset));
}

// Tests that setting and getting user agent override works.
TEST_F(ContentWebStateTest, UserAgentOverride) {
  EXPECT_FALSE(content_web_state()->GetUserAgentOverride().has_value());
  std::string ua_override = "Fake UA String";
  content_web_state()->SetUserAgentOverride(ua_override);
  EXPECT_EQ(ua_override, content_web_state()->GetUserAgentOverride().value());

  content_web_state()->SetUserAgentOverride(std::nullopt);
  EXPECT_FALSE(content_web_state()->GetUserAgentOverride().has_value());

  content_web_state()->SetUserAgentOverride(ua_override);
  EXPECT_TRUE(content_web_state()->GetUserAgentOverride().has_value());

  // An explicit empty string is treated as no override (std::nullopt).
  content_web_state()->SetUserAgentOverride("");
  EXPECT_FALSE(content_web_state()->GetUserAgentOverride().has_value());
}

// Tests that setting an invalid user agent override is ignored.
TEST_F(ContentWebStateTest, UserAgentOverrideValidation) {
  EXPECT_FALSE(content_web_state()->GetUserAgentOverride().has_value());

  // String with a newline is an invalid header value.
  std::string invalid_ua = "Fake\nUA";
  content_web_state()->SetUserAgentOverride(invalid_ua);
  EXPECT_FALSE(content_web_state()->GetUserAgentOverride().has_value());

  // Normal string should still work.
  std::string valid_ua = "Fake UA";
  content_web_state()->SetUserAgentOverride(valid_ua);
  EXPECT_EQ(valid_ua, content_web_state()->GetUserAgentOverride().value());

  // Clearing still works.
  content_web_state()->SetUserAgentOverride(std::nullopt);
  EXPECT_FALSE(content_web_state()->GetUserAgentOverride().has_value());
}

// Tests that the web state has an opener after calling SetHasOpener().
TEST_F(ContentWebStateTest, SetHasOpener) {
  ASSERT_FALSE(content_web_state()->HasOpener());
  content_web_state()->SetHasOpener(true);
  EXPECT_TRUE(content_web_state()->HasOpener());
}

// Tests that a WebStatePolicyDecider is detached (web_state() becomes null)
// when the ContentWebState it's attached to is destroyed.
TEST_F(ContentWebStateTest, PolicyDecider) {
  auto policy_decider =
      std::make_unique<FakeWebStatePolicyDecider>(content_web_state());
  EXPECT_EQ(content_web_state(), policy_decider->web_state());

  content_web_state_.reset();

  EXPECT_FALSE(policy_decider->web_state());
}

// Tests that GetCreationTime()/GetLastActiveTime() start out equal, and that
// WasShown() advances only the last active time.
TEST_F(ContentWebStateTest, CreationAndLastActiveTime) {
  base::Time creation_time = content_web_state()->GetCreationTime();
  EXPECT_EQ(creation_time, content_web_state()->GetLastActiveTime());

  content_web_state()->WasShown();

  EXPECT_EQ(creation_time, content_web_state()->GetCreationTime());
  EXPECT_GE(content_web_state()->GetLastActiveTime(), creation_time);
}

// Tests that setting and getting the favicon status works.
//
// The visible NavigationItem's own favicon status starts out invalid (no
// favicon fetched yet), so GetFaviconStatus() falls back to the value set via
// SetFaviconStatus().
TEST_F(ContentWebStateTest, FaviconStatus) {
  EXPECT_FALSE(content_web_state()->GetFaviconStatus().valid);

  FaviconStatus favicon_status;
  favicon_status.valid = true;
  favicon_status.url = GURL("https://chromium.test/favicon.ico");
  content_web_state()->SetFaviconStatus(favicon_status);

  EXPECT_TRUE(content_web_state()->GetFaviconStatus().valid);
  EXPECT_EQ(favicon_status.url, content_web_state()->GetFaviconStatus().url);
}

// Tests that reload with web::ReloadType::NORMAL is no-op when navigation
// manager only has the initial NavigationEntry that content::WebContents is
// created with (i.e. no real navigation has happened yet).
//
// Unlike WKBasedNavigationManager used by the existing WebKit-based WebState,
// content::NavigationController always starts with an initial
// NavigationEntry, so the last committed item is never null even before any
// real navigation happens.
TEST_F(ContentWebStateTest,
       ReloadWithNormalTypeWithInitialNavigationEntryOnly) {
  NavigationManager* navigation_manager =
      content_web_state()->GetNavigationManager();
  ASSERT_FALSE(navigation_manager->GetPendingItem());
  ASSERT_TRUE(navigation_manager->GetLastCommittedItem());
  int initial_item_count = navigation_manager->GetItemCount();

  navigation_manager->Reload(web::ReloadType::NORMAL,
                             /*check_for_repost=*/false);

  EXPECT_FALSE(navigation_manager->GetPendingItem());
  EXPECT_EQ(initial_item_count, navigation_manager->GetItemCount());
}

// Tests that reload with web::ReloadType::ORIGINAL_REQUEST_URL is a no-op
// (falls back to a normal reload) when navigation manager only has the
// initial NavigationEntry that content::WebContents is created with (i.e. no
// real navigation has happened yet).
TEST_F(ContentWebStateTest,
       ReloadWithOriginalTypeWithInitialNavigationEntryOnly) {
  NavigationManager* navigation_manager =
      content_web_state()->GetNavigationManager();
  ASSERT_FALSE(navigation_manager->GetPendingItem());
  ASSERT_TRUE(navigation_manager->GetLastCommittedItem());
  int initial_item_count = navigation_manager->GetItemCount();

  navigation_manager->Reload(web::ReloadType::ORIGINAL_REQUEST_URL,
                             /*check_for_repost=*/false);

  EXPECT_FALSE(navigation_manager->GetPendingItem());
  EXPECT_EQ(initial_item_count, navigation_manager->GetItemCount());
}

}  // namespace web
