// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>

#import "base/i18n/message_formatter.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/activity_label_data.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_cell.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/group_grid_cell.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/tab_actuation_overlay_view.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

constexpr CGRect kCellFrame = {{0, 0}, {200, 200}};

using TabActuationTest = PlatformTest;

// Formats the expected VoiceOver accessibility label for an actuating
// `GroupGridCell`.
NSString* FormatGroupActuatingAccessibilityLabel(NSString* title,
                                                 int tabs_count) {
  return base::SysUTF16ToNSString(
      base::i18n::MessageFormatter::FormatWithNamedArgs(
          l10n_util::GetStringUTF16(
              IDS_IOS_TAB_GROUP_CELL_ACTUATING_ACCESSIBILITY_TITLE),
          "count", tabs_count, "title", base::SysNSStringToUTF16(title)));
}

// Tests that `GridCell` displays a non-interactive, accessibility-hidden
// overlay inside `containerView`, updates its accessibility label, and resets
// on `prepareForReuse`.
TEST_F(TabActuationTest, GridCellOverlayPlacementAndAccessibility) {
  GridCell* cell = [[GridCell alloc] initWithFrame:kCellFrame];
  cell.title = @"Search Results";
  ASSERT_EQ(nil, chrome_test_util::FindViewById<UIView>(
                     cell, kGridCellActorOverlayIdentifier));
  ASSERT_NSEQ(@"Search Results", cell.accessibilityLabel);

  cell.underActorControl = YES;
  UIView* overlay = chrome_test_util::FindViewById<UIView>(
      cell, kGridCellActorOverlayIdentifier);
  ASSERT_NE(nil, overlay);
  EXPECT_EQ(cell.contentView, overlay.superview.superview);
  EXPECT_FALSE(overlay.hidden);
  EXPECT_FALSE(overlay.userInteractionEnabled);
  EXPECT_TRUE(overlay.accessibilityElementsHidden);
  EXPECT_EQ(2u, overlay.subviews.count);
  for (UIView* subview in overlay.subviews) {
    EXPECT_EQ(nil, subview.accessibilityIdentifier);
  }
  EXPECT_NSEQ(l10n_util::GetNSStringF(IDS_IOS_TAB_GRID_CELL_ACTUATING,
                                      u"Search Results"),
              cell.accessibilityLabel);

  cell.underActorControl = NO;
  EXPECT_TRUE(overlay.hidden);
  EXPECT_NSEQ(@"Search Results", cell.accessibilityLabel);

  cell.underActorControl = YES;
  ASSERT_FALSE(overlay.hidden);
  [cell prepareForReuse];
  EXPECT_FALSE(cell.underActorControl);
  EXPECT_TRUE(overlay.hidden);
  EXPECT_EQ(nil, cell.accessibilityLabel);
}

// Tests that `GridCell` selection state remains independent of
// `underActorControl`.
TEST_F(TabActuationTest, GridCellSelectionRemainsIndependent) {
  GridCell* cell = [[GridCell alloc] initWithFrame:kCellFrame];
  cell.selected = YES;
  cell.underActorControl = YES;

  UIView* overlay = chrome_test_util::FindViewById<UIView>(
      cell, kGridCellActorOverlayIdentifier);
  ASSERT_NE(nil, overlay);
  EXPECT_TRUE(cell.selected);
  EXPECT_NE(nil, cell.selectedBackgroundView);
  EXPECT_FALSE(overlay.hidden);

  cell.underActorControl = NO;
  EXPECT_TRUE(cell.selected);
  EXPECT_TRUE(overlay.hidden);

  cell.underActorControl = YES;
  cell.selected = NO;
  EXPECT_FALSE(cell.selected);
  EXPECT_TRUE(cell.underActorControl);
  EXPECT_FALSE(overlay.hidden);
}

// Tests that `GridCell` keeps `TabActuationOverlayView.cornerRadius` synced
// with `containerView` when drag-to-group highlighting toggles.
TEST_F(TabActuationTest,
       GridCellHighlightForGroupingUpdatesOverlayCornerRadius) {
  GridCell* cell = [[GridCell alloc] initWithFrame:kCellFrame];
  cell.underActorControl = YES;

  TabActuationOverlayView* overlay =
      chrome_test_util::FindViewById<TabActuationOverlayView>(
          cell, kGridCellActorOverlayIdentifier);
  ASSERT_NE(nil, overlay);
  ASSERT_NE(nil, overlay.superview);
  ASSERT_DOUBLE_EQ(kGridCellCornerRadius, overlay.cornerRadius);
  ASSERT_DOUBLE_EQ(kGridCellCornerRadius, overlay.layer.cornerRadius);
  ASSERT_DOUBLE_EQ(kGridCellCornerRadius, overlay.superview.layer.cornerRadius);

  [cell setHighlightForGrouping:YES];
  const CGFloat highlighted_radius = overlay.superview.layer.cornerRadius;
  EXPECT_LT(highlighted_radius, kGridCellCornerRadius);
  EXPECT_DOUBLE_EQ(highlighted_radius, overlay.cornerRadius);
  EXPECT_DOUBLE_EQ(highlighted_radius, overlay.layer.cornerRadius);

  [cell setHighlightForGrouping:NO];
  EXPECT_DOUBLE_EQ(kGridCellCornerRadius, overlay.superview.layer.cornerRadius);
  EXPECT_DOUBLE_EQ(kGridCellCornerRadius, overlay.cornerRadius);
  EXPECT_DOUBLE_EQ(kGridCellCornerRadius, overlay.layer.cornerRadius);

  GridCell* pre_highlighted_cell = [[GridCell alloc] initWithFrame:kCellFrame];
  [pre_highlighted_cell setHighlightForGrouping:YES];
  pre_highlighted_cell.underActorControl = YES;

  TabActuationOverlayView* pre_highlighted_overlay =
      chrome_test_util::FindViewById<TabActuationOverlayView>(
          pre_highlighted_cell, kGridCellActorOverlayIdentifier);
  ASSERT_NE(nil, pre_highlighted_overlay);
  ASSERT_NE(nil, pre_highlighted_overlay.superview);
  const CGFloat pre_highlighted_radius =
      pre_highlighted_overlay.superview.layer.cornerRadius;
  EXPECT_LT(pre_highlighted_radius, kGridCellCornerRadius);
  EXPECT_DOUBLE_EQ(pre_highlighted_radius,
                   pre_highlighted_overlay.cornerRadius);
  EXPECT_DOUBLE_EQ(pre_highlighted_radius,
                   pre_highlighted_overlay.layer.cornerRadius);
}

// Tests that `GroupGridCell` displays the overlay inside `containerView`,
// updates `accessibilityLabel`, and resets on `prepareForReuse`.
TEST_F(TabActuationTest, GroupGridCellOverlayPrepareForReuseAndAccessibility) {
  GroupGridCell* cell = [[GroupGridCell alloc] initWithFrame:kCellFrame];
  cell.tabsCount = 4;
  cell.title = @"Trip";
  NSString* default_label = l10n_util::GetNSStringF(
      IDS_IOS_TAB_GROUP_CELL_ACCESSIBILITY_TITLE, u"Trip", u"4");
  ASSERT_EQ(nil, chrome_test_util::FindViewById<UIView>(
                     cell, kGridCellActorOverlayIdentifier));
  ASSERT_NSEQ(default_label, cell.accessibilityLabel);

  cell.underActorControl = YES;
  [cell layoutIfNeeded];
  UIView* overlay = chrome_test_util::FindViewById<UIView>(
      cell, kGridCellActorOverlayIdentifier);
  ASSERT_NE(nil, overlay);
  EXPECT_EQ(cell.contentView, overlay.superview.superview);
  EXPECT_FALSE(CGRectIsEmpty(overlay.frame));
  EXPECT_TRUE(CGRectEqualToRect(overlay.superview.bounds, overlay.frame));
  EXPECT_FALSE(overlay.hidden);
  EXPECT_FALSE(overlay.userInteractionEnabled);
  EXPECT_TRUE(overlay.accessibilityElementsHidden);
  chrome_test_util::ExpectUniqueSubview<TabActuationOverlayView>(cell);

  // Verify the overlay sits above the close button and directly below
  // `dimmingView` (`lastObject` of `containerView`).
  NSArray<UIView*>* container_subviews = overlay.superview.subviews;
  const NSUInteger overlay_index =
      [container_subviews indexOfObjectIdenticalTo:overlay];
  UIView* close_button = chrome_test_util::FindViewById<UIView>(
      cell, kGridCellCloseButtonIdentifier);
  ASSERT_NE(nil, close_button);
  EXPECT_GT(overlay_index,
            [container_subviews indexOfObjectIdenticalTo:close_button]);
  ASSERT_GT(container_subviews.count, 1u);
  EXPECT_EQ(container_subviews.count - 2, overlay_index);

  EXPECT_NSEQ(FormatGroupActuatingAccessibilityLabel(@"Trip", 4),
              cell.accessibilityLabel);

  cell.underActorControl = NO;
  EXPECT_TRUE(overlay.hidden);
  EXPECT_NSEQ(default_label, cell.accessibilityLabel);

  cell.underActorControl = YES;
  ASSERT_FALSE(overlay.hidden);
  chrome_test_util::ExpectUniqueSubview<TabActuationOverlayView>(cell);
  [cell prepareForReuse];
  EXPECT_FALSE(cell.underActorControl);
  EXPECT_TRUE(overlay.hidden);
  EXPECT_NSEQ(l10n_util::GetNSStringF(
                  IDS_IOS_TAB_GROUP_CELL_ACCESSIBILITY_TITLE, u"", u"4"),
              cell.accessibilityLabel);
}

// Tests that `underActorControl` takes precedence over `activityLabelData`
// when formatting `GroupGridCell.accessibilityLabel` and restores the activity
// label once actuation ends.
TEST_F(TabActuationTest,
       GroupGridCellActuationTakesPrecedenceOverActivityLabel) {
  GroupGridCell* cell = [[GroupGridCell alloc] initWithFrame:kCellFrame];
  cell.tabsCount = 1;
  cell.title = @"Trip";
  ActivityLabelData* activity_data = [[ActivityLabelData alloc] init];
  activity_data.labelString = @"Updated";
  cell.activityLabelData = activity_data;

  NSString* updated_label = l10n_util::GetNSStringF(
      IDS_IOS_TAB_GROUP_CELL_UPDATED_ACCESSIBILITY_TITLE, u"Trip", u"1");
  ASSERT_NSEQ(updated_label, cell.accessibilityLabel);

  cell.underActorControl = YES;
  EXPECT_NSEQ(FormatGroupActuatingAccessibilityLabel(@"Trip", 1),
              cell.accessibilityLabel);

  cell.underActorControl = NO;
  EXPECT_NSEQ(updated_label, cell.accessibilityLabel);
}

// Tests that `GroupGridCell` keeps `TabActuationOverlayView.cornerRadius`
// synced with `containerView` when drag-to-group highlighting toggles.
TEST_F(TabActuationTest,
       GroupGridCellHighlightForGroupingUpdatesOverlayCornerRadius) {
  GroupGridCell* cell = [[GroupGridCell alloc] initWithFrame:kCellFrame];
  cell.underActorControl = YES;

  TabActuationOverlayView* overlay =
      chrome_test_util::FindViewById<TabActuationOverlayView>(
          cell, kGridCellActorOverlayIdentifier);
  ASSERT_NE(nil, overlay);
  ASSERT_NE(nil, overlay.superview);
  ASSERT_DOUBLE_EQ(kGridCellCornerRadius, overlay.cornerRadius);
  ASSERT_DOUBLE_EQ(kGridCellCornerRadius, overlay.layer.cornerRadius);
  ASSERT_DOUBLE_EQ(kGridCellCornerRadius, overlay.superview.layer.cornerRadius);

  [cell setHighlightForGrouping:YES];
  const CGFloat highlighted_radius = overlay.superview.layer.cornerRadius;
  EXPECT_LT(highlighted_radius, kGridCellCornerRadius);
  EXPECT_DOUBLE_EQ(highlighted_radius, overlay.cornerRadius);
  EXPECT_DOUBLE_EQ(highlighted_radius, overlay.layer.cornerRadius);

  [cell setHighlightForGrouping:NO];
  EXPECT_DOUBLE_EQ(kGridCellCornerRadius, overlay.superview.layer.cornerRadius);
  EXPECT_DOUBLE_EQ(kGridCellCornerRadius, overlay.cornerRadius);
  EXPECT_DOUBLE_EQ(kGridCellCornerRadius, overlay.layer.cornerRadius);

  GroupGridCell* pre_highlighted_cell =
      [[GroupGridCell alloc] initWithFrame:kCellFrame];
  [pre_highlighted_cell setHighlightForGrouping:YES];
  pre_highlighted_cell.underActorControl = YES;

  TabActuationOverlayView* pre_highlighted_overlay =
      chrome_test_util::FindViewById<TabActuationOverlayView>(
          pre_highlighted_cell, kGridCellActorOverlayIdentifier);
  ASSERT_NE(nil, pre_highlighted_overlay);
  ASSERT_NE(nil, pre_highlighted_overlay.superview);
  const CGFloat pre_highlighted_radius =
      pre_highlighted_overlay.superview.layer.cornerRadius;
  EXPECT_LT(pre_highlighted_radius, kGridCellCornerRadius);
  EXPECT_DOUBLE_EQ(pre_highlighted_radius,
                   pre_highlighted_overlay.cornerRadius);
  EXPECT_DOUBLE_EQ(pre_highlighted_radius,
                   pre_highlighted_overlay.layer.cornerRadius);
}
}  // namespace
