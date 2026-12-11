// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/overscroll_actions/ui_bundled/overscroll_actions_controller.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/overscroll_actions/ui_bundled/overscroll_actions_view.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/test/fakes/fake_overscroll_actions_controller_delegate.h"
#import "ios/web/common/features.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

namespace {

constexpr CGFloat kHeaderWidth = 440;
constexpr CGFloat kHeaderHeight = 64;
constexpr CGFloat kLegacyWebViewTopInset = 32;
constexpr CGFloat kBottomContentInset = 82;
constexpr CGFloat kMaximumInsetExpansion = 56;

}  // namespace

// Tests pull initialization with both the legacy WebKit frame adjustment and
// the fullscreen layout that uses the scroll view's content inset.
class OverscrollActionsControllerInitializationTest
    : public PlatformTest,
      public testing::WithParamInterface<bool> {};

// A large first scroll update must initialize the view while preserving
// resistance beyond the ready threshold.
TEST_P(OverscrollActionsControllerInitializationTest, FirstPullPastThreshold) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureStates(
      {{kChromeNextIa, false},
       {kFullscreenRefactoring, GetParam()},
       {web::features::kSmoothScrollingDefault, false}});
  base::test::SingleThreadTaskEnvironment task_environment{
      base::test::SingleThreadTaskEnvironment::MainThreadType::UI};
  // Release the mock and its retained proxy before restoring feature flags.
  @autoreleasepool {
    const CGFloat initial_content_inset = GetParam() ? kHeaderHeight : 0;
    const CGFloat web_view_top_inset =
        GetParam() ? kHeaderHeight : kLegacyWebViewTopInset;
    // A legacy frame adjustment shifts the pull origin independently of the
    // scroll view's resting inset. Use unequal header and proxy insets.
    const CGFloat pull_origin_inset =
        GetParam() ? kHeaderHeight : kHeaderHeight - web_view_top_inset;
    CRWWebViewScrollViewProxy* scroll_view_proxy =
        [[CRWWebViewScrollViewProxy alloc] init];
    UIScrollView* scroll_view = [[UIScrollView alloc] init];
    [scroll_view_proxy setScrollView:scroll_view];
    scroll_view_proxy.contentInset =
        UIEdgeInsetsMake(initial_content_inset, 0, kBottomContentInset, 0);
    scroll_view_proxy.contentOffset = CGPointMake(0, -initial_content_inset);

    id web_view_proxy = OCMProtocolMock(@protocol(CRWWebViewProxy));
    OCMStub([web_view_proxy scrollViewProxy]).andReturn(scroll_view_proxy);
    OCMStub([web_view_proxy shouldUseViewContentInset]).andReturn(GetParam());
    OCMStub([web_view_proxy contentInset])
        .andReturn(
            UIEdgeInsetsMake(web_view_top_inset, 0, kBottomContentInset, 0));
    OverscrollActionsController* controller =
        [[OverscrollActionsController alloc]
            initWithWebViewProxy:web_view_proxy];

    FakeOverscrollActionsControllerDelegate* delegate =
        [[FakeOverscrollActionsControllerDelegate alloc] init];
    delegate.headerView.frame = CGRectMake(0, 0, kHeaderWidth, kHeaderHeight);
    delegate.headerInset = kHeaderHeight;
    delegate.headerHeight = kHeaderHeight;
    UIView* snapshot = [[UIView alloc] init];
    delegate.toolbarSnapshotView = snapshot;
    controller.delegate = delegate;
    base::ScopedClosureRunner cleanup(base::BindOnce(^{
      [controller invalidate];
    }));

    [scroll_view.delegate scrollViewWillBeginDragging:scroll_view];
    EXPECT_EQ(OverscrollState::NO_PULL_STARTED, controller.overscrollState);
    EXPECT_EQ(0u, delegate.headerView.subviews.count);

    constexpr CGFloat kInitialPullDistance = 200;
    scroll_view_proxy.contentOffset =
        CGPointMake(0, -pull_origin_inset - kInitialPullDistance);
    EXPECT_EQ(OverscrollState::ACTION_READY, controller.overscrollState);
    EXPECT_EQ(pull_origin_inset + kMaximumInsetExpansion,
              scroll_view_proxy.contentInset.top);
    OverscrollActionsView* action_view =
        base::apple::ObjCCast<OverscrollActionsView>(
            delegate.headerView.subviews.firstObject);
    ASSERT_TRUE(action_view);
    EXPECT_EQ(kHeaderHeight + kInitialPullDistance,
              action_view.frame.size.height);
    EXPECT_EQ(snapshot.superview, action_view.backgroundView);
    EXPECT_EQ(1u, delegate.toolbarSnapshotRequestCount);

    // Retreating within READY must keep the inset capped and reuse the
    // snapshot.
    constexpr CGFloat kReadyRetreatDistance = 180;
    scroll_view_proxy.contentOffset =
        CGPointMake(0, -pull_origin_inset - kReadyRetreatDistance);
    EXPECT_EQ(OverscrollState::ACTION_READY, controller.overscrollState);
    EXPECT_EQ(pull_origin_inset + kMaximumInsetExpansion,
              scroll_view_proxy.contentInset.top);
    EXPECT_EQ(kHeaderHeight + kReadyRetreatDistance,
              action_view.frame.size.height);
    EXPECT_EQ(delegate.headerView, action_view.superview);
    EXPECT_EQ(1u, delegate.toolbarSnapshotRequestCount);

    // Retreating below the ready threshold must update the inset and state.
    constexpr CGFloat kRetreatedPullDistance = 40;
    scroll_view_proxy.contentOffset =
        CGPointMake(0, -pull_origin_inset - kRetreatedPullDistance);
    EXPECT_EQ(OverscrollState::STARTED_PULLING, controller.overscrollState);
    EXPECT_EQ(pull_origin_inset + kRetreatedPullDistance,
              scroll_view_proxy.contentInset.top);
    EXPECT_EQ(kHeaderHeight + kRetreatedPullDistance,
              action_view.frame.size.height);
    EXPECT_EQ(delegate.headerView, action_view.superview);
    EXPECT_EQ(1u, delegate.toolbarSnapshotRequestCount);

    // Becoming ready again must reuse the initialized view and snapshot.
    constexpr CGFloat kReadyPullDistance = 60;
    scroll_view_proxy.contentOffset =
        CGPointMake(0, -pull_origin_inset - kReadyPullDistance);
    EXPECT_EQ(OverscrollState::ACTION_READY, controller.overscrollState);
    EXPECT_EQ(pull_origin_inset + kRetreatedPullDistance,
              scroll_view_proxy.contentInset.top);
    EXPECT_EQ(kHeaderHeight + kReadyPullDistance,
              action_view.frame.size.height);
    EXPECT_EQ(delegate.headerView, action_view.superview);
    EXPECT_EQ(1u, delegate.toolbarSnapshotRequestCount);

    [controller clear];
    EXPECT_EQ(OverscrollState::NO_PULL_STARTED, controller.overscrollState);
    EXPECT_FALSE(action_view.superview);
    EXPECT_EQ(initial_content_inset, scroll_view_proxy.contentInset.top);
    EXPECT_EQ(1u, delegate.toolbarSnapshotRequestCount);
  }
}

INSTANTIATE_TEST_SUITE_P(FullscreenLayouts,
                         OverscrollActionsControllerInitializationTest,
                         testing::Bool());
