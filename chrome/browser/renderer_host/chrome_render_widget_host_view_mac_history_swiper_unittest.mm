// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/renderer_host/chrome_render_widget_host_view_mac_history_swiper.h"

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/renderer_host/chrome_render_widget_host_view_mac_history_swiping_control.h"
#import "chrome/browser/ui/cocoa/test/cocoa_test_helper.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_gesture_event.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/ocmock_extensions.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/blink/did_overscroll_params.h"

@interface HistorySwiper (MacHistorySwiperTest)
- (BOOL)browserCanNavigateInDirection:
            (history_swiper::NavigationDirection)forward
                                event:(NSEvent*)event;
- (void)removeHistoryOverlay;
- (void)showHistoryOverlay:(history_swiper::NavigationDirection)direction;
- (void)navigateBrowserInDirection:(history_swiper::NavigationDirection)forward;
- (void)initiateTouchlessHistorySwipe:(BOOL)isRightScroll event:(NSEvent*)event;
- (BOOL)isTouchSwipeNavigationEnabled;
@end

class MacHistorySwiperTest : public CocoaTest {
 public:
  void SetUp() override {
    CocoaTest::SetUp();

    view_ = [[NSView alloc] init];
    id mockDelegate =
        [OCMockObject mockForProtocol:@protocol(HistorySwiperDelegate)];
    [[[mockDelegate stub] andReturn:view_] viewThatWantsHistoryOverlay];
    [[[mockDelegate stub] andReturnBool:YES] shouldAllowHistorySwiping];
    [[[mockDelegate stub] andDo:^(NSInvocation* invocation) {
      got_backwards_hint_ = true;
    }] backwardsSwipeNavigationLikely];

    HistorySwiper* historySwiper =
        [[HistorySwiper alloc] initWithDelegate:mockDelegate];
    id mockHistorySwiper = [OCMockObject partialMockForObject:historySwiper];
    [[[mockHistorySwiper stub] andReturnBool:YES]
        browserCanNavigateInDirection:history_swiper::kForwards
                                event:[OCMArg any]];
    [[[mockHistorySwiper stub] andReturnBool:YES]
        browserCanNavigateInDirection:history_swiper::kBackwards
                                event:[OCMArg any]];
    [[[[mockHistorySwiper stub] andDo:^(NSInvocation* invocation) {
      ++begin_count_;
      // showHistoryOverlay: calls removeHistoryOverlay internally.
      --end_count_;
    }] andForwardToRealObject] showHistoryOverlay:history_swiper::kForwards];
    [[[[mockHistorySwiper stub] andDo:^(NSInvocation* invocation) {
      ++begin_count_;
      // showHistoryOverlay: calls removeHistoryOverlay internally.
      --end_count_;
    }] andForwardToRealObject] showHistoryOverlay:history_swiper::kBackwards];
    [[[[mockHistorySwiper stub] andDo:^(NSInvocation* invocation) {
      ++end_count_;
    }] andForwardToRealObject] removeHistoryOverlay];
    [[[mockHistorySwiper stub] andDo:^(NSInvocation* invocation) {
      navigated_right_ = true;
    }] navigateBrowserInDirection:history_swiper::kForwards];
    [[[mockHistorySwiper stub] andDo:^(NSInvocation* invocation) {
      navigated_left_ = true;
    }] navigateBrowserInDirection:history_swiper::kBackwards];

    [[[[mockHistorySwiper stub] andDo:^(NSInvocation* invocation) {
      magic_mouse_history_swipe_ = true;
    }] andForwardToRealObject] initiateTouchlessHistorySwipe:YES
                                                       event:[OCMArg any]];
    [[[[mockHistorySwiper stub] andDo:^(NSInvocation* invocation) {
      magic_mouse_history_swipe_ = true;
    }] andForwardToRealObject] initiateTouchlessHistorySwipe:NO
                                                       event:[OCMArg any]];

    historySwiper_ = mockHistorySwiper;

    begin_count_ = 0;
    end_count_ = 0;
    navigated_right_ = false;
    navigated_left_ = false;
    magic_mouse_history_swipe_ = false;
    got_backwards_hint_ = false;
  }

  // These methods send both types of events: scroll and touch.
  void startGestureInMiddle();
  void moveGestureInMiddle();
  void moveGestureAtPoint(NSPoint point);
  void momentumMoveGestureAtPoint(NSPoint point);
  void endGestureAtPoint(NSPoint point);
  void rendererACKForBeganEvent();
  void onOverscrolled(cc::OverscrollBehavior::Type);

  HistorySwiper* __strong historySwiper_;
  NSView* __strong view_;
  int begin_count_;
  int end_count_;
  bool navigated_right_;
  bool navigated_left_;
  bool magic_mouse_history_swipe_;
  bool got_backwards_hint_;
};

id mockEventWithPoint(NSPoint point, NSEventType event_type) {
  id mockEvent = [OCMockObject mockForClass:[NSEvent class]];
  id mockTouch = [OCMockObject mockForClass:[NSTouch class]];
  [[[mockTouch stub] andReturnNSPoint:point] normalizedPosition];
  NSArray* touches = @[ mockTouch ];
  [[[mockEvent stub] andReturn:touches] touchesMatchingPhase:NSTouchPhaseAny
                                                      inView:[OCMArg any]];
  [[[mockEvent stub] andReturnBool:NO] isDirectionInvertedFromDevice];
  [(NSEvent*)[[mockEvent stub] andReturnValue:OCMOCK_VALUE(event_type)] type];

  return mockEvent;
}

id scrollWheelEventWithPhase(NSEventPhase phase,
                             NSEventPhase momentumPhase,
                             CGFloat scrollingDeltaX,
                             CGFloat scrollingDeltaY) {
  // The point isn't used, so we pass in bogus data.
  id event = mockEventWithPoint(NSMakePoint(0, 0), NSEventTypeScrollWheel);
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(phase)] phase];
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(momentumPhase)]
      momentumPhase];
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(scrollingDeltaX)]
      scrollingDeltaX];
  [(NSEvent*)[[event stub] andReturnValue:OCMOCK_VALUE(scrollingDeltaY)]
      scrollingDeltaY];
  return event;
}

id scrollWheelEventWithPhase(NSEventPhase phase, NSEventPhase momentumPhase) {
  return scrollWheelEventWithPhase(phase, momentumPhase, 0, 0);
}

id scrollWheelEventWithPhase(NSEventPhase phase) {
  return scrollWheelEventWithPhase(phase, NSEventPhaseNone);
}

void MacHistorySwiperTest::startGestureInMiddle() {
  NSEvent* gestureEvent =
      mockEventWithPoint(NSMakePoint(0.5, 0.5), NSEventTypeGesture);
  [historySwiper_ touchesBeganWithEvent:gestureEvent];

  NSEvent* scrollEvent = scrollWheelEventWithPhase(NSEventPhaseBegan);
  [historySwiper_ handleEvent:scrollEvent];
}

void MacHistorySwiperTest::moveGestureInMiddle() {
  moveGestureAtPoint(NSMakePoint(0.5, 0.5));

  // Callbacks from Blink to set the relevant state for history swiping.
  rendererACKForBeganEvent();
}

void MacHistorySwiperTest::moveGestureAtPoint(NSPoint point) {
  NSEvent* gestureEvent = mockEventWithPoint(point, NSEventTypeGesture);
  [historySwiper_ touchesMovedWithEvent:gestureEvent];

  NSEvent* scrollEvent = scrollWheelEventWithPhase(NSEventPhaseChanged);
  [historySwiper_ handleEvent:scrollEvent];
}

void MacHistorySwiperTest::momentumMoveGestureAtPoint(NSPoint point) {
  NSEvent* gestureEvent = mockEventWithPoint(point, NSEventTypeGesture);
  [historySwiper_ touchesMovedWithEvent:gestureEvent];

  NSEvent* scrollEvent =
      scrollWheelEventWithPhase(NSEventPhaseNone, NSEventPhaseChanged);
  [historySwiper_ handleEvent:scrollEvent];
}

void MacHistorySwiperTest::endGestureAtPoint(NSPoint point) {
  NSEvent* gestureEvent = mockEventWithPoint(point, NSEventTypeGesture);
  [historySwiper_ touchesEndedWithEvent:gestureEvent];

  NSEvent* scrollEvent = scrollWheelEventWithPhase(NSEventPhaseEnded);
  [historySwiper_ handleEvent:scrollEvent];
}

void MacHistorySwiperTest::onOverscrolled(
    cc::OverscrollBehavior::Type behavior) {
  ui::DidOverscrollParams params;
  params.overscroll_behavior.x = behavior;
  [historySwiper_ onOverscrolled:params];
}

void MacHistorySwiperTest::rendererACKForBeganEvent() {
  blink::WebGestureEvent begin_event;
  begin_event.SetType(blink::WebInputEvent::Type::kGestureScrollBegin);
  begin_event.data.scroll_begin.synthetic = false;
  begin_event.data.scroll_begin.inertial_phase =
      blink::WebGestureEvent::InertialPhaseState::kNonMomentum;
  [historySwiper_ rendererHandledGestureScrollEvent:begin_event consumed:NO];

  blink::WebGestureEvent update_event;
  update_event.SetType(blink::WebInputEvent::Type::kGestureScrollUpdate);
  [historySwiper_ rendererHandledGestureScrollEvent:update_event consumed:NO];
}

// Test that a simple left-swipe causes navigation.
TEST_F(MacHistorySwiperTest, SwipeLeft) {
  startGestureInMiddle();
  moveGestureInMiddle();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);

  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);

  moveGestureAtPoint(NSMakePoint(0.2, 0.5));
  EXPECT_EQ(begin_count_, 1);
  EXPECT_EQ(end_count_, 0);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);

  endGestureAtPoint(NSMakePoint(0.2, 0.5));
  EXPECT_EQ(begin_count_, 1);
  EXPECT_EQ(end_count_, 1);
  EXPECT_FALSE(navigated_right_);
  EXPECT_TRUE(navigated_left_);
  EXPECT_TRUE(got_backwards_hint_);
}

// Test that a simple right-swipe causes navigation.
TEST_F(MacHistorySwiperTest, SwipeRight) {
  startGestureInMiddle();
  moveGestureInMiddle();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);

  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);

  moveGestureAtPoint(NSMakePoint(0.8, 0.5));
  EXPECT_EQ(begin_count_, 1);
  EXPECT_EQ(end_count_, 0);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);

  endGestureAtPoint(NSMakePoint(0.8, 0.5));
  EXPECT_EQ(begin_count_, 1);
  EXPECT_EQ(end_count_, 1);
  EXPECT_TRUE(navigated_right_);
  EXPECT_FALSE(navigated_left_);
  EXPECT_FALSE(got_backwards_hint_);
}

// If the user doesn't swipe enough, the history swiper should begin, but the
// browser should not navigate.
TEST_F(MacHistorySwiperTest, SwipeLeftSmallAmount) {
  startGestureInMiddle();
  moveGestureInMiddle();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  moveGestureAtPoint(NSMakePoint(0.45, 0.5));
  endGestureAtPoint(NSMakePoint(0.45, 0.5));
  EXPECT_EQ(begin_count_, 1);
  EXPECT_EQ(end_count_, 1);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);

  // Even though the gesture did not result in a navigation, it was far enough
  // along to produce a hint of a possible back navigation.
  EXPECT_TRUE(got_backwards_hint_);
}

// Diagonal swipes with a slight horizontal bias should not start the history
// swiper.
TEST_F(MacHistorySwiperTest, SwipeDiagonal) {
  startGestureInMiddle();
  moveGestureInMiddle();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  moveGestureInMiddle();
  moveGestureAtPoint(NSMakePoint(0.6, 0.59));
  endGestureAtPoint(NSMakePoint(0.6, 0.59));

  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 1);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);
}

// Swiping left and then down should cancel the history swiper without
// navigating.
TEST_F(MacHistorySwiperTest, SwipeLeftThenDown) {
  startGestureInMiddle();
  moveGestureInMiddle();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  moveGestureAtPoint(NSMakePoint(0.4, 0.5));
  moveGestureAtPoint(NSMakePoint(0.4, 0.3));
  endGestureAtPoint(NSMakePoint(0.2, 0.2));
  EXPECT_EQ(begin_count_, 1);
  EXPECT_EQ(end_count_, 1);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);
}

// Sometimes Cocoa gets confused and sends us a momentum swipe event instead of
// a swipe gesture event. Momentum events should not cause history swiping.
TEST_F(MacHistorySwiperTest, MomentumSwipeLeft) {
  startGestureInMiddle();

  // Send a momentum move gesture.
  momentumMoveGestureAtPoint(NSMakePoint(0.5, 0.5));
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);

  // Callbacks from Blink to set the relevant state for history swiping.
  rendererACKForBeganEvent();

  momentumMoveGestureAtPoint(NSMakePoint(0.2, 0.5));
  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);

  endGestureAtPoint(NSMakePoint(0.2, 0.5));
  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);
}

// Momentum scroll events for magic mouse should not attempt to trigger the
// `trackSwipeEventWithOptions:` api, as that throws an exception.
TEST_F(MacHistorySwiperTest, MagicMouseMomentumSwipe) {
  // Magic Mouse events don't generate 'touches*' callbacks.
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  NSEvent* scrollEvent = scrollWheelEventWithPhase(NSEventPhaseBegan);
  [historySwiper_ handleEvent:scrollEvent];

  // Callbacks from Blink to set the relevant state for history swiping.
  rendererACKForBeganEvent();

  // Send a momentum move gesture.
  scrollEvent =
      scrollWheelEventWithPhase(NSEventPhaseNone, NSEventPhaseChanged, 5.0, 0);
  [historySwiper_ handleEvent:scrollEvent];

  EXPECT_FALSE(magic_mouse_history_swipe_);
}

// User starts a swipe but doesn't move.
TEST_F(MacHistorySwiperTest, NoSwipe) {
  startGestureInMiddle();
  moveGestureInMiddle();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);

  // Starts the gesture.
  moveGestureAtPoint(NSMakePoint(0.44, 0.44));

  // No movement.
  endGestureAtPoint(NSMakePoint(0.44, 0.44));

  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 1);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);
}

// After a gesture is successfully recognized, momentum events should be
// swallowed, but new events should pass through.
TEST_F(MacHistorySwiperTest, TouchEventAfterGestureFinishes) {
  // Successfully pass through a gesture.
  startGestureInMiddle();
  moveGestureInMiddle();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  moveGestureAtPoint(NSMakePoint(0.8, 0.5));
  endGestureAtPoint(NSMakePoint(0.8, 0.5));
  EXPECT_TRUE(navigated_right_);

  // Momentum events should be swallowed.
  NSEvent* momentumEvent =
      scrollWheelEventWithPhase(NSEventPhaseNone, NSEventPhaseChanged);
  EXPECT_TRUE([historySwiper_ handleEvent:momentumEvent]);

  // New events should not be swallowed.
  NSEvent* beganEvent = scrollWheelEventWithPhase(NSEventPhaseBegan);
  EXPECT_FALSE([historySwiper_ handleEvent:beganEvent]);
}

// The history swipe logic should be resilient against the timing of the
// different callbacks that result from scrolling.
TEST_F(MacHistorySwiperTest, SwipeRightEventOrdering) {
  // Touches began.
  NSEvent* scrollEvent = scrollWheelEventWithPhase(NSEventPhaseBegan);
  NSEvent* event =
      mockEventWithPoint(NSMakePoint(0.5, 0.5), NSEventTypeGesture);
  [historySwiper_ touchesBeganWithEvent:event];
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  [historySwiper_ handleEvent:scrollEvent];
  rendererACKForBeganEvent();

  // Touches moved.
  moveGestureAtPoint(NSMakePoint(0.5, 0.5));
  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);

  // Touches moved.
  moveGestureAtPoint(NSMakePoint(0.52, 0.5));

  // Touches moved.
  moveGestureAtPoint(NSMakePoint(0.52, 0.5));

  // Complete the rest of the gesture.
  moveGestureAtPoint(NSMakePoint(0.60, 0.5));
  scrollEvent = scrollWheelEventWithPhase(NSEventPhaseChanged);
  [historySwiper_ handleEvent:scrollEvent];
  endGestureAtPoint(NSMakePoint(0.70, 0.5));

  EXPECT_EQ(begin_count_, 1);
  EXPECT_EQ(end_count_, 1);
  EXPECT_TRUE(navigated_right_);
  EXPECT_FALSE(navigated_left_);
}

// Substantial vertical scrolling followed by horizontal scrolling should not
// result in navigation.
TEST_F(MacHistorySwiperTest, SubstantialVerticalThenHorizontal) {
  startGestureInMiddle();
  moveGestureInMiddle();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);

  // Move up, then move down.
  for (CGFloat y = 0.51; y < 0.6; y += 0.01) {
    moveGestureAtPoint(NSMakePoint(0.5, y));
  }
  for (CGFloat y = 0.59; y > 0.5; y -= 0.01) {
    moveGestureAtPoint(NSMakePoint(0.5, y));
  }

  // Large movement to the right.
  moveGestureAtPoint(NSMakePoint(0.6, 0.51));
  endGestureAtPoint(NSMakePoint(0.6, 0.51));

  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 1);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);
}

// Touchless gestures (Magic Mouse and touchscreen Macs) don't send
// -touches*WithEvent: callbacks. The history swiper should still handle this
// gracefully. It should not turn vertical motion into history swipes.
TEST_F(MacHistorySwiperTest, MagicMouseStateResetsCorrectly) {
  // Magic mouse events don't generate '-touches*WithEvent:' callbacks.
  // Send the following events:
  //  - scrollWheel: (phase=Began)
  //  - scrollWheel: (phase=Changed), significant horizontal motion (greater
  //    than or equal to kTouchlessHistorySwipeThreshold in HistorySwiper).
  //  - scrollWheel: (phase=Ended)
  [historySwiper_ handleEvent:scrollWheelEventWithPhase(NSEventPhaseBegan)];
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);

  // Callback from Blink to set the relevant state for history swiping.
  rendererACKForBeganEvent();

  NSEvent* scrollEvent = scrollWheelEventWithPhase(NSEventPhaseChanged,
                                                   NSEventPhaseNone, 200.0, 0);
  [historySwiper_ handleEvent:scrollEvent];
  [historySwiper_ handleEvent:scrollWheelEventWithPhase(NSEventPhaseEnded)];

  // Expect this sequence of events to trigger a magic mouse history swipe.
  EXPECT_TRUE(magic_mouse_history_swipe_);

  // Reset state.
  magic_mouse_history_swipe_ = false;

  // Send the following events:
  //  - scrollWheel: (phase=Began)
  //  - scrollWheel: (phase=Changed), significant vertical motion.
  //  - scrollWheel: (phase=Ended)
  [historySwiper_ handleEvent:scrollWheelEventWithPhase(NSEventPhaseBegan)];

  // Callback from Blink to set the relevant state for history swiping.
  rendererACKForBeganEvent();

  scrollEvent =
      scrollWheelEventWithPhase(NSEventPhaseChanged, NSEventPhaseNone, 0, 20);
  [historySwiper_ handleEvent:scrollEvent];
  [historySwiper_ handleEvent:scrollWheelEventWithPhase(NSEventPhaseEnded)];

  // Vertical motion should never trigger a history swipe!
  EXPECT_FALSE(magic_mouse_history_swipe_);
}

// With overscroll-behavior value as contain, the page should not navigate,
// nor should the history overlay appear.
TEST_F(MacHistorySwiperTest, OverscrollBehaviorContainPreventsNavigation) {
  startGestureInMiddle();
  moveGestureInMiddle();

  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);

  onOverscrolled(cc::OverscrollBehavior::Type::kContain);
  moveGestureAtPoint(NSMakePoint(0.2, 0.5));
  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);

  endGestureAtPoint(NSMakePoint(0.2, 0.5));
  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);
}

// With overscroll-behavior value as none, the page should not navigate,
// nor should the history overlay appear.
TEST_F(MacHistorySwiperTest, OverscrollBehaviorNonePreventsNavigation) {
  startGestureInMiddle();
  moveGestureInMiddle();

  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);

  onOverscrolled(cc::OverscrollBehavior::Type::kNone);
  moveGestureAtPoint(NSMakePoint(0.2, 0.5));
  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);

  endGestureAtPoint(NSMakePoint(0.2, 0.5));
  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);
}

// Without overscroll msg from renderer, the page should not navigate, nor
// should the history overlay appear.
TEST_F(MacHistorySwiperTest, NoNavigationWithoutOverscrollMsg) {
  startGestureInMiddle();
  moveGestureInMiddle();

  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);

  moveGestureAtPoint(NSMakePoint(0.2, 0.5));
  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);

  endGestureAtPoint(NSMakePoint(0.2, 0.5));
  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);
}

// When the delegate returns NO for shouldAllowHistorySwiping, history swiping
// is entirely suppressed.
TEST_F(MacHistorySwiperTest, DelegateDisallowsSwipingPreventsNavigation) {
  id mockDelegate =
      [OCMockObject mockForProtocol:@protocol(HistorySwiperDelegate)];
  [[[mockDelegate stub] andReturn:view_] viewThatWantsHistoryOverlay];
  [[[mockDelegate stub] andReturnBool:NO] shouldAllowHistorySwiping];

  HistorySwiper* historySwiper =
      [[HistorySwiper alloc] initWithDelegate:mockDelegate];
  id mockHistorySwiper = [OCMockObject partialMockForObject:historySwiper];
  [[[mockHistorySwiper stub] andDo:^(NSInvocation* invocation) {
    navigated_right_ = true;
  }] navigateBrowserInDirection:history_swiper::kForwards];
  [[[mockHistorySwiper stub] andDo:^(NSInvocation* invocation) {
    navigated_left_ = true;
  }] navigateBrowserInDirection:history_swiper::kBackwards];
  historySwiper_ = mockHistorySwiper;

  startGestureInMiddle();
  moveGestureInMiddle();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);

  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);

  moveGestureAtPoint(NSMakePoint(0.2, 0.5));
  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);

  endGestureAtPoint(NSMakePoint(0.2, 0.5));
  EXPECT_EQ(begin_count_, 0);
  EXPECT_EQ(end_count_, 0);
  EXPECT_FALSE(navigated_right_);
  EXPECT_FALSE(navigated_left_);
}

// Tests history swiping with touchscreen scrolls whose touches web content gets
// directly. HistorySwiper sees such a scroll only as the ACKs of its gesture
// scroll events.
class MacHistorySwiperTouchscreenTest : public MacHistorySwiperTest {
 public:
  using InertialPhase = blink::WebGestureEvent::InertialPhaseState;

  void SetUp() override {
    MacHistorySwiperTest::SetUp();
    [[[(id)historySwiper_ stub] andDo:^(NSInvocation* invocation) {
      BOOL enabled = touch_swipe_navigation_enabled_;
      [invocation setReturnValue:&enabled];
    }] isTouchSwipeNavigationEnabled];
  }

  // These send the ACKs of a touchscreen scroll's events.
  void ScrollBegin(int pointer_count = 1) {
    blink::WebGestureEvent event =
        TouchscreenEvent(blink::WebInputEvent::Type::kGestureScrollBegin);
    event.data.scroll_begin.pointer_count = pointer_count;
    [historySwiper_ rendererHandledGestureScrollEvent:event consumed:NO];
  }

  void ScrollUpdate(
      float delta_x,
      float delta_y,
      bool consumed = false,
      InertialPhase inertial_phase = InertialPhase::kNonMomentum) {
    blink::WebGestureEvent event =
        TouchscreenEvent(blink::WebInputEvent::Type::kGestureScrollUpdate);
    event.data.scroll_update.delta_x = delta_x;
    event.data.scroll_update.delta_y = delta_y;
    event.data.scroll_update.inertial_phase = inertial_phase;
    [historySwiper_ rendererHandledGestureScrollEvent:event consumed:consumed];
  }

  void ScrollEnd() {
    [historySwiper_
        rendererHandledGestureScrollEvent:
            TouchscreenEvent(blink::WebInputEvent::Type::kGestureScrollEnd)
                                 consumed:NO];
  }

  bool touch_swipe_navigation_enabled_ = true;
  base::AutoReset<bool> ignore_macos_version_ =
      features::IgnoreMacOSVersionForMacDirectTouchEventsForTesting();
  base::test::ScopedFeatureList feature_list_{features::kMacDirectTouchEvents};

 private:
  static blink::WebGestureEvent TouchscreenEvent(
      blink::WebInputEvent::Type type) {
    return blink::WebGestureEvent(type, blink::WebInputEvent::kNoModifiers,
                                  base::TimeTicks(),
                                  blink::WebGestureDevice::kTouchscreen);
  }
};

// An unconsumed, overscrolling one-finger scroll to the right shows the history
// overlay, and navigates backwards if it has gone far enough when it ends.
TEST_F(MacHistorySwiperTouchscreenTest, SwipeRight) {
  ScrollBegin();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  ScrollUpdate(120, 0);
  EXPECT_EQ(begin_count_, 1);
  EXPECT_TRUE(got_backwards_hint_);

  ScrollUpdate(120, 0);
  EXPECT_FALSE(navigated_left_);

  ScrollEnd();
  EXPECT_EQ(end_count_, 1);
  EXPECT_TRUE(navigated_left_);
  EXPECT_FALSE(navigated_right_);
}

TEST_F(MacHistorySwiperTouchscreenTest, SwipeLeft) {
  ScrollBegin();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  ScrollUpdate(-120, 0);
  ScrollUpdate(-120, 0);
  ScrollEnd();
  EXPECT_EQ(begin_count_, 1);
  EXPECT_TRUE(navigated_right_);
  EXPECT_FALSE(navigated_left_);
  EXPECT_FALSE(got_backwards_hint_);
}

// A swipe that ends before it has gone far enough doesn't navigate.
TEST_F(MacHistorySwiperTouchscreenTest, ShortSwipe) {
  ScrollBegin();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  ScrollUpdate(120, 0);
  ScrollEnd();
  EXPECT_EQ(begin_count_, 1);
  EXPECT_EQ(end_count_, 1);
  EXPECT_FALSE(navigated_left_);
}

// A swipe that is being tracked follows the finger even if the renderer
// consumed some of the scroll, as it can with scroll updates that were sent to
// it before tracking began.
TEST_F(MacHistorySwiperTouchscreenTest, ConsumedScrollDuringSwipe) {
  ScrollBegin();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  ScrollUpdate(160, 0);
  ASSERT_EQ(begin_count_, 1);
  ScrollUpdate(-40, 0, /*consumed=*/true);
  ScrollUpdate(120, 0);
  ScrollEnd();
  EXPECT_EQ(begin_count_, 1);
  EXPECT_TRUE(navigated_left_);
}

// A scroll is handled in place of scrolling the page only while it is being
// tracked as a swipe.
TEST_F(MacHistorySwiperTouchscreenTest, HandlesScrollWhileTracking) {
  ScrollBegin();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  EXPECT_FALSE([historySwiper_ isHandlingTouchscreenScroll]);
  ScrollUpdate(120, 0);
  EXPECT_TRUE([historySwiper_ isHandlingTouchscreenScroll]);
  ScrollEnd();
  EXPECT_FALSE([historySwiper_ isHandlingTouchscreenScroll]);

  // A swipe that turns vertical is cancelled, so that the page scrolls again.
  ScrollBegin();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  ScrollUpdate(120, 0);
  ASSERT_TRUE([historySwiper_ isHandlingTouchscreenScroll]);
  ScrollUpdate(0, 240);
  EXPECT_FALSE([historySwiper_ isHandlingTouchscreenScroll]);
}

// A scroll that the renderer has consumed some of can't become a swipe.
TEST_F(MacHistorySwiperTouchscreenTest, ConsumedScrollDoesNotBecomeSwipe) {
  ScrollBegin();
  ScrollUpdate(10, 0, /*consumed=*/true);
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  ScrollUpdate(240, 0);
  ScrollEnd();
  EXPECT_EQ(begin_count_, 0);
  EXPECT_FALSE(navigated_left_);
}

// A scroll that starts with more than one finger, such as a pinch, can't become
// a swipe.
TEST_F(MacHistorySwiperTouchscreenTest, MultiFingerScroll) {
  ScrollBegin(/*pointer_count=*/2);
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  ScrollUpdate(240, 0);
  ScrollEnd();
  EXPECT_EQ(begin_count_, 0);
  EXPECT_FALSE(navigated_left_);
}

// Every scroll needs the renderer to report an overscroll that
// overscroll-behavior allows to propagate.
TEST_F(MacHistorySwiperTouchscreenTest, RequiresOverscroll) {
  ScrollBegin();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  ScrollUpdate(240, 0);
  ScrollEnd();
  ASSERT_TRUE(navigated_left_);
  navigated_left_ = false;

  // The previous scroll's overscroll doesn't count.
  ScrollBegin();
  ScrollUpdate(240, 0);
  ScrollEnd();

  ScrollBegin();
  onOverscrolled(cc::OverscrollBehavior::Type::kNone);
  ScrollUpdate(240, 0);
  ScrollEnd();

  EXPECT_EQ(begin_count_, 1);
  EXPECT_FALSE(navigated_left_);
}

// A mostly vertical scroll doesn't become a swipe.
TEST_F(MacHistorySwiperTouchscreenTest, VerticalScroll) {
  ScrollBegin();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  ScrollUpdate(0, 240);
  ScrollUpdate(120, 0);
  ScrollEnd();
  EXPECT_EQ(begin_count_, 0);
  EXPECT_FALSE(navigated_left_);
}

// A fling's momentum scroll can continue a swipe, but not start one.
TEST_F(MacHistorySwiperTouchscreenTest, MomentumScroll) {
  ScrollBegin();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  ScrollUpdate(240, 0, /*consumed=*/false, InertialPhase::kMomentum);
  EXPECT_EQ(begin_count_, 0);

  ScrollUpdate(120, 0);
  ScrollUpdate(120, 0, /*consumed=*/false, InertialPhase::kMomentum);
  ScrollEnd();
  EXPECT_EQ(begin_count_, 1);
  EXPECT_TRUE(navigated_left_);
}

TEST_F(MacHistorySwiperTouchscreenTest, DisabledInSystemSettings) {
  touch_swipe_navigation_enabled_ = false;
  ScrollBegin();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  ScrollUpdate(240, 0);
  ScrollEnd();
  EXPECT_EQ(begin_count_, 0);
  EXPECT_FALSE(navigated_left_);
}

// Without direct touch events, a touchscreen scroll reaches HistorySwiper as
// scroll wheel events instead, so its ACKs don't start a swipe.
TEST_F(MacHistorySwiperTouchscreenTest, RequiresDirectTouchEvents) {
  feature_list_.Reset();
  feature_list_.InitAndDisableFeature(features::kMacDirectTouchEvents);
  ScrollBegin();
  onOverscrolled(cc::OverscrollBehavior::Type::kAuto);
  ScrollUpdate(240, 0);
  ScrollEnd();
  EXPECT_EQ(begin_count_, 0);
  EXPECT_FALSE(navigated_left_);
}

class HistorySwipingControlTest : public ChromeRenderViewHostTestHarness {};

TEST_F(HistorySwipingControlTest, DynamicCallbackEvaluation) {
  bool allow = true;
  history_swiper::HistorySwipingControl::CreateForWebContents(
      web_contents(),
      base::BindRepeating([](bool* allow_ptr) { return *allow_ptr; }, &allow));
  auto* control =
      history_swiper::HistorySwipingControl::FromWebContents(web_contents());

  EXPECT_TRUE(control->ShouldAllowHistorySwiping());

  allow = false;
  EXPECT_FALSE(control->ShouldAllowHistorySwiping());
}
