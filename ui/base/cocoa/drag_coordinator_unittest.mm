// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/cocoa/drag_coordinator.h"

#import <Cocoa/Cocoa.h>

#include <cstdint>
#include <optional>
#include <utility>

#include "testing/gtest/include/gtest/gtest.h"
#import "ui/base/test/cocoa_helper.h"
#import "ui/events/test/cocoa_test_event_utils.h"

namespace ui {
namespace {

class DragCoordinatorLeftMousePressTest : public CocoaTest {
 public:
  void SetUp() override {
    CocoaTest::SetUp();
    parent_ = MakeView(test_window().contentView, /*size=*/100);
    child_ = MakeView(parent_, /*size=*/50);
    sibling_ = MakeView(test_window().contentView, /*size=*/50);
    SetPressedMouseButtonsForTesting(/*buttons=*/1u << 0);
    SetMouseEventCountersForTesting(std::pair{1u, 1u});
  }

  void TearDown() override {
    SetMouseEventCountersForTesting(/*counters=*/std::nullopt);
    SetPressedMouseButtonsForTesting(/*buttons=*/std::nullopt);
    ClearLeftMousePressForDrag();
    CocoaTest::TearDown();
  }

 protected:
  NSView* MakeView(NSView* superview, CGFloat size) {
    NSView* view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, size, size)];
    [superview addSubview:view];
    return view;
  }

  bool RecordAndConsume(NSView* target, NSView* consumer) {
    RecordLeftMousePressForDrag(target);
    return ConsumeLeftMousePressForDrag(consumer);
  }

  NSView* __strong parent_;
  NSView* __strong child_;
  NSView* __strong sibling_;
};

TEST_F(DragCoordinatorLeftMousePressTest, ConsumedOncePerPress) {
  EXPECT_FALSE(ConsumeLeftMousePressForDrag(parent_));
  EXPECT_TRUE(RecordAndConsume(child_, parent_));
  EXPECT_FALSE(ConsumeLeftMousePressForDrag(parent_));
  EXPECT_TRUE(RecordAndConsume(child_, child_));
}

TEST_F(DragCoordinatorLeftMousePressTest, RequiresLeftMouseButton) {
  for (uint32_t buttons : {0u, 1u << 1}) {
    SetPressedMouseButtonsForTesting(buttons);
    EXPECT_FALSE(RecordAndConsume(child_, parent_));
  }
  SetPressedMouseButtonsForTesting(/*buttons=*/(1u << 0) | (1u << 1));
  EXPECT_TRUE(RecordAndConsume(child_, parent_));
}

TEST_F(DragCoordinatorLeftMousePressTest, RejectsChangedMouseEventCounters) {
  for (std::pair<uint32_t, uint32_t> bumped :
       {std::pair{1u, 2u}, {2u, 1u}, {2u, 2u}}) {
    RecordLeftMousePressForDrag(child_);
    SetMouseEventCountersForTesting(bumped);
    EXPECT_FALSE(ConsumeLeftMousePressForDrag(parent_));
  }
}

TEST_F(DragCoordinatorLeftMousePressTest, UnrelatedConsumerLeavesPressIntact) {
  RecordLeftMousePressForDrag(child_);
  EXPECT_FALSE(ConsumeLeftMousePressForDrag(nil));
  EXPECT_FALSE(ConsumeLeftMousePressForDrag(sibling_));
  EXPECT_TRUE(ConsumeLeftMousePressForDrag(parent_));
}

TEST_F(DragCoordinatorLeftMousePressTest, RejectsHiddenTarget) {
  child_.hidden = YES;
  EXPECT_FALSE(RecordAndConsume(child_, parent_));
}

TEST_F(DragCoordinatorLeftMousePressTest, RejectsNonVisibleWindow) {
  [test_window() orderOut:nil];
  EXPECT_FALSE(RecordAndConsume(child_, parent_));
}

TEST_F(DragCoordinatorLeftMousePressTest, RejectsTargetMovedToOtherWindow) {
  CocoaTestHelperWindow* other = [[CocoaTestHelperWindow alloc] init];
  [other orderBack:nil];
  RecordLeftMousePressForDrag(child_);
  [other.contentView addSubview:parent_];
  EXPECT_FALSE(ConsumeLeftMousePressForDrag(parent_));
  [other close];
}

TEST_F(DragCoordinatorLeftMousePressTest, ClearApis) {
  RecordLeftMousePressForDrag(child_);
  ClearLeftMousePressForDragForView(nil);
  ClearLeftMousePressForDragForView(sibling_);
  EXPECT_TRUE(ConsumeLeftMousePressForDrag(parent_));
  RecordLeftMousePressForDrag(child_);
  ClearLeftMousePressForDragForView(parent_);
  EXPECT_FALSE(ConsumeLeftMousePressForDrag(parent_));
  EXPECT_FALSE(RecordAndConsume(nil, parent_));
}

TEST_F(DragCoordinatorLeftMousePressTest,
       LocalEventMonitorPreservesDragAndClearsOtherEvents) {
  RecordLeftMousePressForDrag(child_);
  [NSApp sendEvent:cocoa_test_event_utils::MouseEventAtPointInWindow(
                       NSMakePoint(10, 10), NSEventTypeLeftMouseDragged,
                       test_window(), /*clickCount=*/1)];
  EXPECT_TRUE(ConsumeLeftMousePressForDrag(parent_));

  for (NSEventType type : {NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp,
                           NSEventTypeMouseMoved}) {
    RecordLeftMousePressForDrag(child_);
    [NSApp sendEvent:cocoa_test_event_utils::MouseEventAtPointInWindow(
                         NSMakePoint(10, 10), type, test_window(),
                         /*clickCount=*/type == NSEventTypeMouseMoved ? 0 : 1)];
    EXPECT_FALSE(ConsumeLeftMousePressForDrag(parent_));
  }
}

TEST_F(DragCoordinatorLeftMousePressTest, NotificationsClearPress) {
  for (NSNotificationName name : {NSMenuDidBeginTrackingNotification,
                                  NSApplicationDidResignActiveNotification}) {
    RecordLeftMousePressForDrag(child_);
    [NSNotificationCenter.defaultCenter postNotificationName:name object:nil];
    EXPECT_FALSE(ConsumeLeftMousePressForDrag(parent_));
  }
}

}  // namespace
}  // namespace ui
