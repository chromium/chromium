// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actuation_task_card_view.h"

#import <UIKit/UIKit.h>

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

}  // namespace
