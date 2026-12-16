// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_touch_down_gesture_recognizer.h"

#import <UIKit/UIKit.h>

#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "ios/chrome/browser/omnibox/public/omnibox_ui_features.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

constexpr CGFloat kRowHeight = 50.0;
constexpr NSInteger kRowCount = 5;

}  // namespace

/// `UIPanGestureRecognizer` subclass allowing unit tests to override state.
@interface TestTouchDownPanGestureRecognizer : UIPanGestureRecognizer
@property(nonatomic, assign) UIGestureRecognizerState testState;
@end

@implementation TestTouchDownPanGestureRecognizer

- (UIGestureRecognizerState)state {
  return self.testState;
}

@end

/// `UITableView` subclass allowing unit tests to override decelerating state
/// and pan gesture recognizer.
@interface TestTouchDownTableView : UITableView
@property(nonatomic, assign, getter=isTestDecelerating) BOOL testDecelerating;
@property(nonatomic, strong) UIPanGestureRecognizer* testPanGestureRecognizer;
@end

@implementation TestTouchDownTableView

- (BOOL)isDecelerating {
  return self.testDecelerating || [super isDecelerating];
}

- (UIPanGestureRecognizer*)panGestureRecognizer {
  return self.testPanGestureRecognizer ?: [super panGestureRecognizer];
}

@end

/// Minimal data source and delegate supplying fixed-height rows for testing.
@interface TestTouchDownTableViewDataSource
    : NSObject <UITableViewDataSource, UITableViewDelegate>
@end

@implementation TestTouchDownTableViewDataSource

- (NSInteger)tableView:(UITableView*)tableView
    numberOfRowsInSection:(NSInteger)section {
  return kRowCount;
}

- (CGFloat)tableView:(UITableView*)tableView
    heightForRowAtIndexPath:(NSIndexPath*)indexPath {
  return kRowHeight;
}

- (UITableViewCell*)tableView:(UITableView*)tableView
        cellForRowAtIndexPath:(NSIndexPath*)indexPath {
  return [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault
                                reuseIdentifier:@"cell"];
}

@end

/// Fake `UITouch` holding a mutable location in the container coordinate space.
@interface FakeTouchDownTouch : UITouch
@property(nonatomic, assign) CGPoint locationInContainer;
@property(nonatomic, assign) UITouchPhase testPhase;
@property(nonatomic, strong) UIView* hitView;
@property(nonatomic, weak) UITableView* tableView;
@end

@implementation FakeTouchDownTouch

- (UIView*)view {
  return self.hitView;
}

- (UITouchPhase)phase {
  return self.testPhase;
}

- (CGPoint)locationInView:(UIView*)view {
  CGPoint point = self.locationInContainer;
  UITableView* tableView = self.tableView;
  if (view && view == tableView) {
    point.x += tableView.contentOffset.x;
    point.y += tableView.contentOffset.y;
  }
  return point;
}

@end

namespace {

class OmniboxPopupTouchDownGestureRecognizerTest : public PlatformTest {
 protected:
  OmniboxPopupTouchDownGestureRecognizerTest() {
    feature_list_.InitAndEnableFeature(kOmniboxPrerenderOnTouchDown);
  }

  void SetUp() override {
    PlatformTest::SetUp();

    container_view_ = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 320, 300)];
    data_source_ = [[TestTouchDownTableViewDataSource alloc] init];
    table_view_ =
        [[TestTouchDownTableView alloc] initWithFrame:CGRectMake(0, 0, 320, 300)
                                                style:UITableViewStylePlain];
    table_view_.dataSource = data_source_;
    table_view_.delegate = data_source_;
    [container_view_ addSubview:table_view_];
    [table_view_ reloadData];
    [table_view_ layoutIfNeeded];

    delegate_ = OCMProtocolMock(
        @protocol(OmniboxPopupTouchDownGestureRecognizerDelegate));
    recognizer_ = [[OmniboxPopupTouchDownGestureRecognizer alloc] init];
    recognizer_.prerenderDelegate = delegate_;
    [table_view_ addGestureRecognizer:recognizer_];
    event_ = [[UIEvent alloc] init];
  }

  void TearDown() override {
    [recognizer_ cancelPendingPrerender];
    EXPECT_OCMOCK_VERIFY(delegate_);
    PlatformTest::TearDown();
  }

  FakeTouchDownTouch* CreateTouch(CGPoint location, UIView* hit_view) {
    FakeTouchDownTouch* touch = [[FakeTouchDownTouch alloc] init];
    touch.locationInContainer = location;
    touch.testPhase = UITouchPhaseBegan;
    touch.hitView = hit_view;
    touch.tableView = table_view_;
    return touch;
  }

  CGPoint CenterOfRow(NSInteger row) {
    CGRect rect = [table_view_
        rectForRowAtIndexPath:[NSIndexPath indexPathForRow:row inSection:0]];
    return CGPointMake(CGRectGetMidX(rect), CGRectGetMidY(rect));
  }

  // Declared before `task_environment_` so feature overrides outlive tasks.
  base::test::ScopedFeatureList feature_list_;
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  UIView* container_view_;
  TestTouchDownTableViewDataSource* data_source_;
  TestTouchDownTableView* table_view_;
  OCMockObject<OmniboxPopupTouchDownGestureRecognizerDelegate>* delegate_;
  OmniboxPopupTouchDownGestureRecognizer* recognizer_;
  UIEvent* event_;
};

// Tests that a stationary touch-down (including small jitter within the
// movement threshold) triggers prerendering after the 80ms delay.
TEST_F(OmniboxPopupTouchDownGestureRecognizerTest,
       TriggersAfterStationaryDelay) {
  CGPoint location = CenterOfRow(1);
  FakeTouchDownTouch* touch = CreateTouch(location, nil);

  [recognizer_ touchesBegan:[NSSet setWithObject:touch] withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(20));

  // Small jitter (~4.2pt <= 8pt) must not cancel the pending trigger.
  location.x += 3.0;
  location.y += 3.0;
  touch.locationInContainer = location;
  [recognizer_ touchesMoved:[NSSet setWithObject:touch] withEvent:event_];

  // Must not fire before 80ms.
  task_environment_.FastForwardBy(base::Milliseconds(59));

  OCMExpect([delegate_
               touchDownGestureRecognizer:recognizer_
      detectedPrerenderGestureAtIndexPath:[NSIndexPath indexPathForRow:1
                                                             inSection:0]]);
  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_OCMOCK_VERIFY(delegate_);
}

// Tests that scroll movement (>8pt), quick taps (<80ms), and explicit pending
// cancellation do not trigger prerendering.
TEST_F(OmniboxPopupTouchDownGestureRecognizerTest,
       DoesNotTriggerOnScrollMovementQuickTapOrPendingCancel) {
  [[delegate_ reject] touchDownGestureRecognizer:recognizer_
             detectedPrerenderGestureAtIndexPath:OCMOCK_ANY];

  // Scroll movement exceeding the 8pt threshold before the delay expires.
  CGPoint location = CenterOfRow(1);
  FakeTouchDownTouch* scroll_touch = CreateTouch(location, nil);
  [recognizer_ touchesBegan:[NSSet setWithObject:scroll_touch]
                  withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(20));
  location.y += 12.0;
  scroll_touch.locationInContainer = location;
  [recognizer_ touchesMoved:[NSSet setWithObject:scroll_touch]
                  withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(100));
  [recognizer_ touchesEnded:[NSSet setWithObject:scroll_touch]
                  withEvent:event_];
  [recognizer_ reset];

  // Quick tap shorter than the 80ms delay.
  FakeTouchDownTouch* quick_touch = CreateTouch(CenterOfRow(0), nil);
  [recognizer_ touchesBegan:[NSSet setWithObject:quick_touch] withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(25));
  [recognizer_ touchesEnded:[NSSet setWithObject:quick_touch] withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(100));
  [recognizer_ reset];

  // Pending timer cancelled explicitly (e.g. on table reload).
  FakeTouchDownTouch* reload_touch = CreateTouch(CenterOfRow(1), nil);
  [recognizer_ touchesBegan:[NSSet setWithObject:reload_touch]
                  withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(25));
  [recognizer_ cancelPendingPrerender];
  task_environment_.FastForwardBy(base::Milliseconds(100));
  [recognizer_ reset];

  // Finger moved beyond 8pt within the same row without `touchesMoved:`.
  CGPoint moved_location = CenterOfRow(1);
  FakeTouchDownTouch* missed_move_touch = CreateTouch(moved_location, nil);
  [recognizer_ touchesBegan:[NSSet setWithObject:missed_move_touch]
                  withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(25));
  moved_location.y += 12.0;
  missed_move_touch.locationInContainer = moved_location;
  task_environment_.FastForwardBy(base::Milliseconds(100));
  [recognizer_ reset];

  // Table view content offset changed without `touchesMoved:`.
  FakeTouchDownTouch* offset_touch = CreateTouch(CenterOfRow(1), nil);
  [recognizer_ touchesBegan:[NSSet setWithObject:offset_touch]
                  withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(25));
  table_view_.contentOffset = CGPointMake(0, 5.0);
  task_environment_.FastForwardBy(base::Milliseconds(100));
  table_view_.contentOffset = CGPointZero;
  [recognizer_ reset];

  // Touch ended without `touchesEnded:` being delivered before timer fire.
  FakeTouchDownTouch* ended_touch = CreateTouch(CenterOfRow(1), nil);
  [recognizer_ touchesBegan:[NSSet setWithObject:ended_touch] withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(25));
  ended_touch.testPhase = UITouchPhaseEnded;
  task_environment_.FastForwardBy(base::Milliseconds(100));
  [recognizer_ reset];

  // Table view pan gesture recognizer begins scrolling before timer fire.
  TestTouchDownPanGestureRecognizer* active_pan =
      [[TestTouchDownPanGestureRecognizer alloc] init];
  active_pan.testState = UIGestureRecognizerStatePossible;
  table_view_.testPanGestureRecognizer = active_pan;
  FakeTouchDownTouch* pan_touch = CreateTouch(CenterOfRow(1), nil);
  [recognizer_ touchesBegan:[NSSet setWithObject:pan_touch] withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(25));
  active_pan.testState = UIGestureRecognizerStateBegan;
  task_environment_.FastForwardBy(base::Milliseconds(100));
  table_view_.testPanGestureRecognizer = nil;
  [recognizer_ reset];

  // Touch deallocated before the delay expires (`_trackedTouch` is weak).
  @autoreleasepool {
    FakeTouchDownTouch* ephemeral_touch = CreateTouch(CenterOfRow(1), nil);
    [recognizer_ touchesBegan:[NSSet setWithObject:ephemeral_touch]
                    withEvent:event_];
  }
  task_environment_.FastForwardBy(base::Milliseconds(100));
  [recognizer_ reset];

  // Never prevents other recognizers, and can be prevented (e.g. by scroll
  // pan).
  EXPECT_FALSE([recognizer_
      canPreventGestureRecognizer:table_view_.panGestureRecognizer]);
  EXPECT_TRUE([recognizer_
      canBePreventedByGestureRecognizer:table_view_.panGestureRecognizer]);
}

// Tests that touches on interactive subviews (`UIControl` or nested
// `UIScrollView`), while scrolling/editing, or with multiple fingers are
// ignored.
TEST_F(OmniboxPopupTouchDownGestureRecognizerTest,
       IgnoresInteractiveSubviewsTableStateAndMultiTouch) {
  [[delegate_ reject] touchDownGestureRecognizer:recognizer_
             detectedPrerenderGestureAtIndexPath:OCMOCK_ANY];

  UITableViewCell* cell = [table_view_
      cellForRowAtIndexPath:[NSIndexPath indexPathForRow:0 inSection:0]];

  // Touch on a `UIControl` subview (e.g. trailing button).
  UIButton* trailing_button = [[UIButton alloc] init];
  [cell.contentView addSubview:trailing_button];
  FakeTouchDownTouch* button_touch =
      CreateTouch(CenterOfRow(0), trailing_button);
  [recognizer_ touchesBegan:[NSSet setWithObject:button_touch]
                  withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(100));
  [recognizer_ reset];

  // Touch inside a nested `UIScrollView` (e.g. actions strip or carousel).
  UIScrollView* nested_scroll_view = [[UIScrollView alloc] init];
  UIView* child_view = [[UIView alloc] init];
  [nested_scroll_view addSubview:child_view];
  [cell.contentView addSubview:nested_scroll_view];
  FakeTouchDownTouch* nested_touch = CreateTouch(CenterOfRow(0), child_view);
  [recognizer_ touchesBegan:[NSSet setWithObject:nested_touch]
                  withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(100));
  [recognizer_ reset];

  // Touch while the table view is decelerating.
  table_view_.testDecelerating = YES;
  FakeTouchDownTouch* decel_touch = CreateTouch(CenterOfRow(1), nil);
  [recognizer_ touchesBegan:[NSSet setWithObject:decel_touch] withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(100));
  table_view_.testDecelerating = NO;
  [recognizer_ reset];

  // Touch while the table view is editing.
  [table_view_ setEditing:YES animated:NO];
  FakeTouchDownTouch* edit_touch = CreateTouch(CenterOfRow(1), nil);
  [recognizer_ touchesBegan:[NSSet setWithObject:edit_touch] withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(100));
  [table_view_ setEditing:NO animated:NO];
  [recognizer_ reset];

  // Simultaneous multi-touch.
  FakeTouchDownTouch* first_touch = CreateTouch(CenterOfRow(1), nil);
  FakeTouchDownTouch* second_touch = CreateTouch(CenterOfRow(2), nil);
  [recognizer_
      touchesBegan:[NSSet setWithObjects:first_touch, second_touch, nil]
         withEvent:event_];
  task_environment_.FastForwardBy(base::Milliseconds(100));
}

// Tests that configuring `touch_down_delay` to `0ms` triggers prerendering
// immediately on `touchesBegan:withEvent:`.
TEST_F(OmniboxPopupTouchDownGestureRecognizerTest,
       ZeroDelayTriggersImmediatelyOnTouchesBegan) {
  base::test::ScopedFeatureList zero_delay_features;
  zero_delay_features.InitAndEnableFeatureWithParameters(
      kOmniboxPrerenderOnTouchDown,
      {{kOmniboxPrerenderOnTouchDownDelayParam, "0ms"}});

  FakeTouchDownTouch* touch = CreateTouch(CenterOfRow(2), nil);
  OCMExpect([delegate_
               touchDownGestureRecognizer:recognizer_
      detectedPrerenderGestureAtIndexPath:[NSIndexPath indexPathForRow:2
                                                             inSection:0]]);
  [recognizer_ touchesBegan:[NSSet setWithObject:touch] withEvent:event_];
  EXPECT_OCMOCK_VERIFY(delegate_);
}

}  // namespace
