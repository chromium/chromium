// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>
#import <WebKit/WebKit.h>

#import <string>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/ios/block_types.h"
#import "base/scoped_observation.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "ios/web/common/features.h"
#import "ios/web/common/uikit_ui_util.h"
#import "ios/web/navigation/navigation_manager_impl.h"
#import "ios/web/public/sustained_page_mode.h"
#import "ios/web/public/test/navigation_test_util.h"
#import "ios/web/public/test/web_state_test_util.h"
#import "ios/web/public/test/web_test_with_web_state.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/web_state/ui/crw_web_controller.h"
#import "ios/web/web_state/web_state_impl.h"
#import "net/test/embedded_test_server/default_handlers.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "url/gurl.h"

namespace web {
namespace {

// Observes `web_state` until a page load finishes with `SUCCESS`. Assumes
// `web_state` is non-null.
class PageLoadObserver : public WebStateObserver {
 public:
  explicit PageLoadObserver(WebState* web_state) {
    DCHECK(web_state);
    observation_.Observe(web_state);
  }

  bool succeeded() const { return succeeded_; }

  // WebStateObserver:
  void PageLoaded(WebState* web_state,
                  PageLoadCompletionStatus load_completion_status) override {
    if (load_completion_status == PageLoadCompletionStatus::SUCCESS) {
      succeeded_ = true;
    }
  }

  void WebStateDestroyed(WebState* web_state) override { observation_.Reset(); }

 private:
  base::ScopedObservation<WebState, WebStateObserver> observation_{this};
  bool succeeded_ = false;
};

}  // namespace

// Tests how `//ios/web` creates web views for a `WebState` in sustained page
// mode.
class SustainedPageModeTest : public WebTestWithWebState {
 protected:
  SustainedPageModeTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kSustainedPageMode);
    net::test_server::RegisterDefaultHandlers(&server_);
  }

  void SetUp() override {
    WebTestWithWebState::SetUp();
    [GetAnyKeyWindow() addSubview:web_state()->GetView()];
    ASSERT_TRUE(server_.Start());
  }

  void TearDown() override {
    if (web_state()) {
      [web_state()->GetView() removeFromSuperview];
    }
    WebTestWithWebState::TearDown();
  }

  // Runs `trigger` while observing `web_state()` and waits for the resulting
  // page load to finish. Assumes `trigger` is non-nil.
  [[nodiscard]] bool TriggerAndWaitForPageLoad(ProceduralBlock trigger) {
    DCHECK(trigger);
    PageLoadObserver observer(web_state());
    trigger();
    const PageLoadObserver* observer_ptr = &observer;

    return base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForPageLoadTimeout, ^{
          return observer_ptr->succeeded() && !web_state()->IsLoading();
        });
  }

  // Loads `path` on `server_` in `web_state()` and waits for completion.
  [[nodiscard]] bool LoadTestPage(const std::string& path) {
    const GURL url = server_.GetURL(path);

    return TriggerAndWaitForPageLoad(^{
      test::LoadUrl(web_state(), url);
    });
  }

  // Returns the current `WKWebView` of `target_web_state` without creating one,
  // or `nil` if none exists. Assumes `target_web_state` is non-null.
  WKWebView* CurrentWebView(WebState* target_web_state) {
    return base::apple::ObjCCast<WKWebView>(
        test::GetWebController(target_web_state).webViewNavigationProxy);
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  net::EmbeddedTestServer server_;
};

// Tests that `SetSustainedPageMode(kActive)` returns false without replacing
// the web view when the provider reports the mode is unsupported.
TEST_F(SustainedPageModeTest, UnsupportedProviderLeavesWebViewUntouched) {
  // Runs when the linked provider reports the mode unsupported; skip otherwise.
  if (IsSustainedPageModeSupported()) {
    GTEST_SKIP() << "Sustained page mode is supported by the linked provider.";
  }

  ASSERT_TRUE(LoadTestPage("/echo"));
  WKWebView* initial_web_view = CurrentWebView(web_state());
  ASSERT_NE(initial_web_view, nil);

  EXPECT_FALSE(web_state()->SetSustainedPageMode(SustainedPageMode::kActive));
  EXPECT_EQ(CurrentWebView(web_state()), initial_web_view);
  EXPECT_FALSE(web_state()->IsLoading());
  EXPECT_FALSE(
      test::GetWebController(web_state()).webViewCreatedInSustainedPageMode);
}

// Tests that removing a real `WKWebView` and restoring via
// `NavigationManagerImpl::RestoreAfterWebViewRemoval()` creates a new web view
// and preserves navigation history and the last committed URL.
TEST_F(SustainedPageModeTest,
       RestoreAfterWebViewRemovalPreservesHistoryWithRealWebView) {
  ASSERT_TRUE(LoadTestPage("/echo?1"));
  ASSERT_TRUE(LoadTestPage("/echo?2"));
  NavigationManagerImpl& navigation_manager =
      WebStateImpl::FromWebState(web_state())->GetNavigationManagerImpl();
  ASSERT_EQ(navigation_manager.GetItemCount(), 2);
  ASSERT_EQ(web_state()->GetLastCommittedURL(), server_.GetURL("/echo?2"));

  WKWebView* initial_web_view = CurrentWebView(web_state());
  ASSERT_NE(initial_web_view, nil);
  NSData* session_data = web_state()->SessionStateData();
  ASSERT_GT(session_data.length, 0u);

  [test::GetWebController(web_state()) removeWebView];
  ASSERT_EQ(CurrentWebView(web_state()), nil);

  __block bool restored = false;
  NavigationManagerImpl* navigation_manager_ptr = &navigation_manager;
  ASSERT_TRUE(TriggerAndWaitForPageLoad(^{
    restored = navigation_manager_ptr->RestoreAfterWebViewRemoval(session_data);
  }));

  EXPECT_TRUE(restored);
  WKWebView* restored_web_view = CurrentWebView(web_state());
  ASSERT_NE(restored_web_view, nil);
  EXPECT_NE(restored_web_view, initial_web_view);
  ASSERT_EQ(navigation_manager.GetItemCount(), 2);
  EXPECT_TRUE(navigation_manager.CanGoBack());
  EXPECT_EQ(navigation_manager.GetItemAtIndex(0)->GetURL(),
            server_.GetURL("/echo?1"));
  EXPECT_EQ(web_state()->GetLastCommittedURL(), server_.GetURL("/echo?2"));
  EXPECT_FALSE(navigation_manager.IsRestoreSessionInProgress());
}

// Integration tests with `kSustainedPageMode` disabled.
class SustainedPageModeFlagDisabledTest : public SustainedPageModeTest {
 protected:
  SustainedPageModeFlagDisabledTest() {
    disabled_feature_list_.InitAndDisableFeature(features::kSustainedPageMode);
  }

 private:
  base::test::ScopedFeatureList disabled_feature_list_;
};

// Tests that with `kSustainedPageMode` disabled, requesting `kActive` is
// ignored: the mode stays `kDefault`, the page still loads in a web view, and
// requesting `kActive` again does not replace that web view.
TEST_F(SustainedPageModeFlagDisabledTest, ActiveModeIsIgnoredWhenFlagDisabled) {
  EXPECT_FALSE(web_state()->SetSustainedPageMode(SustainedPageMode::kActive));

  ASSERT_TRUE(LoadTestPage("/echo"));
  EXPECT_EQ(WebStateImpl::FromWebState(web_state())->GetSustainedPageMode(),
            SustainedPageMode::kDefault);
  WKWebView* initial_web_view = CurrentWebView(web_state());
  ASSERT_NE(initial_web_view, nil);
  EXPECT_FALSE(
      test::GetWebController(web_state()).webViewCreatedInSustainedPageMode);

  EXPECT_FALSE(web_state()->SetSustainedPageMode(SustainedPageMode::kActive));
  EXPECT_FALSE(web_state()->IsLoading());
  EXPECT_EQ(CurrentWebView(web_state()), initial_web_view);
  EXPECT_FALSE(
      test::GetWebController(web_state()).webViewCreatedInSustainedPageMode);
}

}  // namespace web
