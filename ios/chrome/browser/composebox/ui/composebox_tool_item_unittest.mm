// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/ui/composebox_tool_item.h"

#import "ios/chrome/browser/composebox/shared/ui/composebox_ui_constants.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

using ComposeboxToolItemTest = PlatformTest;

// Creates a `ComposeboxToolItem` with test defaults.
ComposeboxToolItem* MakeToolItem(omnibox::ToolMode tool_mode,
                                 NSString* title,
                                 NSString* chip_label,
                                 bool selected = false) {
  return [[ComposeboxToolItem alloc] initWithToolMode:tool_mode
                                                title:title
                                             subtitle:@"Subtitle"
                                            chipLabel:chip_label
                                             hintText:@"Hint"
                             removeAccessibilityLabel:@"Remove"
                                                 icon:nil
                                             selected:selected
                                             disabled:NO
                                      primaryMenuTool:NO];
}

// Tests that `chipLabel` falls back to `title` when initialized with `nil` or
// an empty string.
TEST_F(ComposeboxToolItemTest, EmptyChipLabelFallsBackToTitle) {
  ComposeboxToolItem* nil_chip_item =
      MakeToolItem(omnibox::ToolMode::TOOL_MODE_CANVAS, @"Canvas", nil);
  ComposeboxToolItem* empty_chip_item =
      MakeToolItem(omnibox::ToolMode::TOOL_MODE_CANVAS, @"Canvas", @"");

  EXPECT_NSEQ(nil_chip_item.chipLabel, @"Canvas");
  EXPECT_NSEQ(empty_chip_item.chipLabel, @"Canvas");
}

// Tests that a server tool without a dedicated client identifier uses the
// tool mode integer suffix for its button and menu accessibility identifiers.
TEST_F(ComposeboxToolItemTest, ServerToolButtonIdentifierUsesToolModeSuffix) {
  ComposeboxToolItem* item = MakeToolItem(
      omnibox::ToolMode::TOOL_MODE_DEEP_BROWSE, @"Browse", @"Browse");

  EXPECT_NSEQ(item.buttonAccessibilityIdentifier,
              @"kComposeboxToolButtonAccessibilityIdentifier_5");
  EXPECT_NSEQ(item.menuAccessibilityIdentifier,
              @"kComposeboxToolActionAccessibilityIdentifier_5");
}

// Tests that `TOOL_MODE_AIM` uses the dedicated AI Mode accessibility
// identifiers.
TEST_F(ComposeboxToolItemTest, AIMToolUsesAIMButtonIdentifier) {
  ComposeboxToolItem* item =
      MakeToolItem(omnibox::ToolMode::TOOL_MODE_AIM, @"AI Mode", @"AI Mode");

  EXPECT_NSEQ(item.buttonAccessibilityIdentifier,
              kComposeboxAIMButtonAccessibilityIdentifier);
  EXPECT_NSEQ(item.menuAccessibilityIdentifier,
              kComposeboxAIMActionAccessibilityIdentifier);
}

// Tests that two items differing only in `selected` are not equal.
TEST_F(ComposeboxToolItemTest, ItemsDifferingOnlyInSelectionAreNotEqual) {
  ComposeboxToolItem* unselected_item =
      MakeToolItem(omnibox::ToolMode::TOOL_MODE_CANVAS, @"Canvas", @"Canvas",
                   /*selected=*/false);
  ComposeboxToolItem* selected_item =
      MakeToolItem(omnibox::ToolMode::TOOL_MODE_CANVAS, @"Canvas", @"Canvas",
                   /*selected=*/true);

  EXPECT_FALSE([unselected_item isEqual:selected_item]);
}

// Tests that two equal `ComposeboxToolItem` instances have equal hashes.
TEST_F(ComposeboxToolItemTest, EqualItemsHaveEqualHashes) {
  ComposeboxToolItem* first_item =
      MakeToolItem(omnibox::ToolMode::TOOL_MODE_CANVAS, @"Canvas", @"Canvas");
  ComposeboxToolItem* second_item =
      MakeToolItem(omnibox::ToolMode::TOOL_MODE_CANVAS, @"Canvas", @"Canvas");

  EXPECT_NSEQ(first_item, second_item);
  EXPECT_EQ(first_item.hash, second_item.hash);
}

}  // namespace
