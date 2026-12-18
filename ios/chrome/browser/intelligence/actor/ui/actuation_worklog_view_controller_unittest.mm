// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_controller.h"

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_consumer.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_item_view.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

using chrome_test_util::FindViewById;
using chrome_test_util::FindViewsByClass;

class ActuationWorklogViewControllerTest : public PlatformTest {
 protected:
  ActuationWorklogViewControllerTest() {
    view_controller_ = [[ActuationWorklogViewController alloc] init];
    [view_controller_ loadViewIfNeeded];
    UIView* view = view_controller_.view;
    view.frame = CGRectMake(0, 0, 300, 400);
    [view layoutIfNeeded];
  }

  // Returns the view controller through the interface used by the mediator.
  id<ActuationWorklogConsumer> consumer() { return view_controller_; }

  ActuationWorklogViewController* view_controller_;
};

// Tests that switching display modes updates compact view visibility and that
// non-compact modes report zero height.
TEST_F(ActuationWorklogViewControllerTest, TestSetDisplayMode) {
  UIView* compact_view = FindViewById(view_controller_.view,
                                      kCompactWorklogAccessibilityIdentifier);
  ASSERT_NE(compact_view, nil);
  [consumer()
      updateWorklogWithItem:[ActuationWorklogItem simpleItemWithTitle:@"Step 1"]
                       chip:nil
                   animated:NO];

  // Expanded mode hides the compact view, as the full worklog is shown inline
  // in Gemini responses.
  view_controller_.displayMode = ActuationWorklogDisplayModeExpanded;
  EXPECT_EQ(ActuationWorklogDisplayModeExpanded, view_controller_.displayMode);
  EXPECT_TRUE(compact_view.hidden);
  EXPECT_EQ([view_controller_
                heightForDisplayMode:ActuationWorklogDisplayModeExpanded],
            0.0);

  // Compact worklog.
  view_controller_.displayMode = ActuationWorklogDisplayModeCompact;
  EXPECT_EQ(ActuationWorklogDisplayModeCompact, view_controller_.displayMode);
  EXPECT_FALSE(compact_view.hidden);
  EXPECT_GT([view_controller_
                heightForDisplayMode:ActuationWorklogDisplayModeCompact],
            0.0);

  // Minimized mode hides the compact view.
  view_controller_.displayMode = ActuationWorklogDisplayModeMinimized;
  EXPECT_EQ(ActuationWorklogDisplayModeMinimized, view_controller_.displayMode);
  EXPECT_TRUE(compact_view.hidden);
  EXPECT_EQ([view_controller_
                heightForDisplayMode:ActuationWorklogDisplayModeMinimized],
            0.0);
}

// Tests that reset clears the worklog content and resets the compact height.
TEST_F(ActuationWorklogViewControllerTest, TestResetClearsContent) {
  UIView* compact_view = FindViewById(view_controller_.view,
                                      kCompactWorklogAccessibilityIdentifier);
  ASSERT_NE(compact_view, nil);
  ActuationWorklogItem* item =
      [ActuationWorklogItem simpleItemWithTitle:@"Step 1"];
  [consumer() updateWorklogWithItem:item chip:nil animated:NO];
  ASSERT_EQ(1u, FindViewsByClass<ActuationWorklogItemView>(compact_view).count);
  ASSERT_GT([view_controller_
                heightForDisplayMode:ActuationWorklogDisplayModeCompact],
            0.0);

  [consumer() reset];

  EXPECT_EQ(0u, FindViewsByClass<ActuationWorklogItemView>(compact_view).count);
  EXPECT_EQ([view_controller_
                heightForDisplayMode:ActuationWorklogDisplayModeCompact],
            0.0);
}

// Tests that the compact worklog displays the trailing item of an ongoing
// actuation as current.
TEST_F(ActuationWorklogViewControllerTest,
       TestCompactShowsLatestItemAsCurrent) {
  UIView* compact_view = FindViewById(view_controller_.view,
                                      kCompactWorklogAccessibilityIdentifier);
  ASSERT_NE(compact_view, nil);
  ActuationWorklogChip* chip =
      [[ActuationWorklogChip alloc] initWithText:@"Clicking" icon:nil];

  [consumer()
      updateWorklogWithItem:[ActuationWorklogItem simpleItemWithTitle:@"Step 1"]
                       chip:nil
                   animated:NO];
  [consumer()
      updateWorklogWithItem:[ActuationWorklogItem simpleItemWithTitle:@"Step 2"]
                       chip:chip
                   animated:NO];

  NSArray<ActuationWorklogItemView*>* compact_item_views =
      FindViewsByClass<ActuationWorklogItemView>(compact_view);
  ASSERT_EQ(compact_item_views.count, 1u);
  EXPECT_NSEQ(compact_item_views[0].item.title, @"Step 2");
  EXPECT_TRUE(compact_item_views[0].current);
}

}  // namespace
