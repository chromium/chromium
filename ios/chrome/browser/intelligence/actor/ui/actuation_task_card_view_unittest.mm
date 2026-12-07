// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actuation_task_card_view.h"

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/common/ui/util/chrome_button.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

using ActuationTaskCardViewTest = PlatformTest;

// Tests that an attributed subtitle is shown, and hidden once empty.
TEST_F(ActuationTaskCardViewTest, ShowsAttributedSubtitle) {
  ActuationTaskCardView* card_view =
      [[ActuationTaskCardView alloc] initWithTitle:@"title"
                                       buttonTitle:@"button_title"
                                       collapsible:NO];
  NSAttributedString* subtitle = [[NSAttributedString alloc]
      initWithString:@"subtitle_text"
          attributes:@{NSFontAttributeName : [UIFont boldSystemFontOfSize:20]}];

  card_view.attributedSubtitle = subtitle;

  EXPECT_NSEQ(subtitle, card_view.attributedSubtitle);
  UILabel* label =
      chrome_test_util::FindLabelWithText(card_view, @"subtitle_text");
  ASSERT_TRUE(label);
  EXPECT_FALSE(label.hidden);

  card_view.attributedSubtitle =
      [[NSAttributedString alloc] initWithString:@""];
  EXPECT_TRUE(label.hidden);
}

// Tests that the button icon is displayed by the action button, and removed
// once cleared.
TEST_F(ActuationTaskCardViewTest, ShowsButtonIcon) {
  ActuationTaskCardView* card_view =
      [[ActuationTaskCardView alloc] initWithTitle:@"title"
                                       buttonTitle:@"button_title"
                                       collapsible:NO];
  ChromeButton* button = chrome_test_util::FindViewById<ChromeButton>(
      card_view, kActuationTaskCardActionButtonAccessibilityIdentifier);
  ASSERT_TRUE(button);
  UIImage* icon =
      SymbolWithPointSize(SymbolSquareAndPencil, kSymbolActionPointSize);

  card_view.buttonIcon = icon;

  EXPECT_NSEQ(icon, card_view.buttonIcon);
  EXPECT_NE(button.configuration.image, nil);
  EXPECT_EQ(button.primaryButtonImage, PrimaryButtonImageCustom);

  card_view.buttonIcon = nil;

  EXPECT_EQ(card_view.buttonIcon, nil);
  EXPECT_EQ(button.configuration.image, nil);
  EXPECT_EQ(button.primaryButtonImage, PrimaryButtonImageNone);
}

}  // namespace
