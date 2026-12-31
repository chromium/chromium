// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/overscroll_actions/ui_bundled/overscroll_actions_controller.h"

#import <UIKit/UIKit.h>

#import <utility>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/overscroll_actions/ui_bundled/overscroll_actions_view.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/test/fakes/fake_overscroll_actions_controller_delegate.h"
#import "ios/web/common/features.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

constexpr CGFloat kHeaderWidth = 440;
constexpr CGFloat kHeaderHeight = 64;
constexpr CGFloat kBottomContentInset = 82;
constexpr CGFloat kMaximumInsetExpansion = 56;

}  // namespace

// Tests OverscrollActionsController pull initialization, state transitions, and
// fullscreen disabling behavior.
class OverscrollActionsControllerTest : public PlatformTest {
 protected:
  struct ControllerHarness {
    CRWWebViewScrollViewProxy* scroll_view_proxy;
    UIScrollView* scroll_view;
    id web_view_proxy;
    FakeOverscrollActionsControllerDelegate* delegate;
    OverscrollActionsController* controller;
    // Declared last so `invalidate` runs before the controller, delegate, or
    // mocks are released.
    base::ScopedClosureRunner cleanup;
  };

  // Creates an `OverscrollActionsController` wired to a scroll view, mock
  // `CRWWebViewProxy`, and `FakeOverscrollActionsControllerDelegate`.
  ControllerHarness CreateControllerHarness(
      id<FullscreenCommands> fullscreen_handler = nil) {
    CRWWebViewScrollViewProxy* scroll_view_proxy =
        [[CRWWebViewScrollViewProxy alloc] init];
    UIScrollView* scroll_view = [[UIScrollView alloc] init];
    [scroll_view_proxy setScrollView:scroll_view];
    scroll_view_proxy.contentInset =
        UIEdgeInsetsMake(kHeaderHeight, 0, kBottomContentInset, 0);
    scroll_view_proxy.contentOffset = CGPointMake(0, -kHeaderHeight);

    id web_view_proxy = OCMProtocolMock(@protocol(CRWWebViewProxy));
    OCMStub([web_view_proxy scrollViewProxy]).andReturn(scroll_view_proxy);
    OCMStub([web_view_proxy shouldUseViewContentInset]).andReturn(YES);
    OCMStub([web_view_proxy contentInset])
        .andReturn(UIEdgeInsetsMake(kHeaderHeight, 0, kBottomContentInset, 0));

    OverscrollActionsController* controller =
        [[OverscrollActionsController alloc]
            initWithWebViewProxy:web_view_proxy];

    FakeOverscrollActionsControllerDelegate* delegate =
        [[FakeOverscrollActionsControllerDelegate alloc] init];
    delegate.headerView.frame = CGRectMake(0, 0, kHeaderWidth, kHeaderHeight);
    delegate.headerInset = kHeaderHeight;
    delegate.headerHeight = kHeaderHeight;
    delegate.fullscreenHandler = fullscreen_handler;
    controller.delegate = delegate;

    base::ScopedClosureRunner cleanup(base::BindOnce(^{
      [controller invalidate];
    }));
    return {scroll_view_proxy, scroll_view, web_view_proxy,
            delegate,          controller,  std::move(cleanup)};
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::SingleThreadTaskEnvironment::MainThreadType::UI};
};

// A large first scroll update must initialize the view while preserving
// resistance beyond the ready threshold.
TEST_F(OverscrollActionsControllerTest, FirstPullPastThreshold) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(web::features::kSmoothScrollingDefault);
  // Release the mock and its retained proxy before restoring feature flags.
  @autoreleasepool {
    const CGFloat initial_content_inset = kHeaderHeight;
    const CGFloat pull_origin_inset = kHeaderHeight;
    ControllerHarness harness = CreateControllerHarness();
    UIView* snapshot = [[UIView alloc] init];
    harness.delegate.toolbarSnapshotView = snapshot;

    [harness.scroll_view.delegate
        scrollViewWillBeginDragging:harness.scroll_view];
    EXPECT_EQ(OverscrollState::NO_PULL_STARTED,
              harness.controller.overscrollState);
    EXPECT_EQ(0u, harness.delegate.headerView.subviews.count);

    constexpr CGFloat kInitialPullDistance = 200;
    harness.scroll_view_proxy.contentOffset =
        CGPointMake(0, -pull_origin_inset - kInitialPullDistance);
    EXPECT_EQ(OverscrollState::ACTION_READY,
              harness.controller.overscrollState);
    EXPECT_EQ(pull_origin_inset + kMaximumInsetExpansion,
              harness.scroll_view_proxy.contentInset.top);
    OverscrollActionsView* action_view =
        base::apple::ObjCCast<OverscrollActionsView>(
            harness.delegate.headerView.subviews.firstObject);
    ASSERT_TRUE(action_view);
    EXPECT_EQ(kHeaderHeight + kInitialPullDistance,
              action_view.frame.size.height);
    EXPECT_EQ(snapshot.superview, action_view.backgroundView);
    EXPECT_EQ(1u, harness.delegate.toolbarSnapshotRequestCount);

    // Retreating within READY must keep the inset capped and reuse the
    // snapshot.
    constexpr CGFloat kReadyRetreatDistance = 180;
    harness.scroll_view_proxy.contentOffset =
        CGPointMake(0, -pull_origin_inset - kReadyRetreatDistance);
    EXPECT_EQ(OverscrollState::ACTION_READY,
              harness.controller.overscrollState);
    EXPECT_EQ(pull_origin_inset + kMaximumInsetExpansion,
              harness.scroll_view_proxy.contentInset.top);
    EXPECT_EQ(kHeaderHeight + kReadyRetreatDistance,
              action_view.frame.size.height);
    EXPECT_EQ(harness.delegate.headerView, action_view.superview);
    EXPECT_EQ(1u, harness.delegate.toolbarSnapshotRequestCount);

    // Retreating below the ready threshold must update the inset and state.
    constexpr CGFloat kRetreatedPullDistance = 40;
    harness.scroll_view_proxy.contentOffset =
        CGPointMake(0, -pull_origin_inset - kRetreatedPullDistance);
    EXPECT_EQ(OverscrollState::STARTED_PULLING,
              harness.controller.overscrollState);
    EXPECT_EQ(pull_origin_inset + kRetreatedPullDistance,
              harness.scroll_view_proxy.contentInset.top);
    EXPECT_EQ(kHeaderHeight + kRetreatedPullDistance,
              action_view.frame.size.height);
    EXPECT_EQ(harness.delegate.headerView, action_view.superview);
    EXPECT_EQ(1u, harness.delegate.toolbarSnapshotRequestCount);

    // Becoming ready again must reuse the initialized view and snapshot.
    constexpr CGFloat kReadyPullDistance = 60;
    harness.scroll_view_proxy.contentOffset =
        CGPointMake(0, -pull_origin_inset - kReadyPullDistance);
    EXPECT_EQ(OverscrollState::ACTION_READY,
              harness.controller.overscrollState);
    EXPECT_EQ(pull_origin_inset + kRetreatedPullDistance,
              harness.scroll_view_proxy.contentInset.top);
    EXPECT_EQ(kHeaderHeight + kReadyPullDistance,
              action_view.frame.size.height);
    EXPECT_EQ(harness.delegate.headerView, action_view.superview);
    EXPECT_EQ(1u, harness.delegate.toolbarSnapshotRequestCount);

    [harness.controller clear];
    EXPECT_EQ(OverscrollState::NO_PULL_STARTED,
              harness.controller.overscrollState);
    EXPECT_FALSE(action_view.superview);
    EXPECT_EQ(initial_content_inset,
              harness.scroll_view_proxy.contentInset.top);
    EXPECT_EQ(1u, harness.delegate.toolbarSnapshotRequestCount);
  }
}

// Tests that pulling past the header inset disables fullscreen with
// `kDisabledByOverscrollActions` and clearing reenables fullscreen.
TEST_F(OverscrollActionsControllerTest,
       PullAndClearRecordsOverscrollActionsTrigger) {
  @autoreleasepool {
    id mock_fullscreen_handler =
        OCMStrictProtocolMock(@protocol(FullscreenCommands));
    ControllerHarness harness =
        CreateControllerHarness(mock_fullscreen_handler);

    [harness.scroll_view.delegate
        scrollViewWillBeginDragging:harness.scroll_view];
    EXPECT_EQ(OverscrollState::NO_PULL_STARTED,
              harness.controller.overscrollState);

    OCMExpect([mock_fullscreen_handler
        disableFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                         kDisabledByOverscrollActions
                            animated:NO]);
    constexpr CGFloat kPullDistance = 40;
    harness.scroll_view_proxy.contentOffset =
        CGPointMake(0, -kHeaderHeight - kPullDistance);
    EXPECT_EQ(OverscrollState::STARTED_PULLING,
              harness.controller.overscrollState);
    EXPECT_OCMOCK_VERIFY(mock_fullscreen_handler);

    OCMExpect([mock_fullscreen_handler reenableFullscreen]);
    [harness.controller clear];
    EXPECT_EQ(OverscrollState::NO_PULL_STARTED,
              harness.controller.overscrollState);
    EXPECT_OCMOCK_VERIFY(mock_fullscreen_handler);
  }
}
