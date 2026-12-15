// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_cell.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_constants.h"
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
}

}  // namespace
