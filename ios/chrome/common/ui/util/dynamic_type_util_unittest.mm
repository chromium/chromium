// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/ui/util/dynamic_type_util.h"

#import <UIKit/UIKit.h>

#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/gtest_support.h"

// Test fixture for DynamicTypeUtil class.
class CommonDynamicTypeUtilTest : public PlatformTest {
 protected:
  CommonDynamicTypeUtilTest() {}
  ~CommonDynamicTypeUtilTest() override {}

  UIFont* PreferredFontForTextStyleAndSizeCategory(
      UIFontTextStyle style,
      UIContentSizeCategory category) {
    return
        [UIFont preferredFontForTextStyle:style
            compatibleWithTraitCollection:
                [UITraitCollection
                    traitCollectionWithPreferredContentSizeCategory:category]];
  }
};

// Tests that `PreferredFontForTextStyleWithMaxCategory` works well with various
// input scenarios.
TEST_F(CommonDynamicTypeUtilTest, PreferredFontSize) {
  // Use normal category as maxmium category.
  EXPECT_NSEQ(PreferredFontForTextStyleAndSizeCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryExtraSmall),
              PreferredFontForTextStyleWithMaxCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryExtraSmall,
                  UIContentSizeCategoryMedium));

  EXPECT_NSEQ(PreferredFontForTextStyleAndSizeCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryMedium),
              PreferredFontForTextStyleWithMaxCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryMedium,
                  UIContentSizeCategoryMedium));

  EXPECT_NSEQ(PreferredFontForTextStyleAndSizeCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryMedium),
              PreferredFontForTextStyleWithMaxCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryExtraExtraLarge,
                  UIContentSizeCategoryMedium));

  EXPECT_NSEQ(PreferredFontForTextStyleAndSizeCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryMedium),
              PreferredFontForTextStyleWithMaxCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryAccessibilityLarge,
                  UIContentSizeCategoryMedium));

  // Use accessibility category as maxmium category.
  EXPECT_NSEQ(PreferredFontForTextStyleAndSizeCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryExtraSmall),
              PreferredFontForTextStyleWithMaxCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryExtraSmall,
                  UIContentSizeCategoryAccessibilityLarge));

  EXPECT_NSEQ(PreferredFontForTextStyleAndSizeCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryMedium),
              PreferredFontForTextStyleWithMaxCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryMedium,
                  UIContentSizeCategoryAccessibilityLarge));

  EXPECT_NSEQ(PreferredFontForTextStyleAndSizeCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryAccessibilityLarge),
              PreferredFontForTextStyleWithMaxCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryAccessibilityLarge,
                  UIContentSizeCategoryAccessibilityLarge));

  EXPECT_NSEQ(PreferredFontForTextStyleAndSizeCategory(
                  UIFontTextStyleBody, UIContentSizeCategoryAccessibilityLarge),
              PreferredFontForTextStyleWithMaxCategory(
                  UIFontTextStyleBody,
                  UIContentSizeCategoryAccessibilityExtraExtraLarge,
                  UIContentSizeCategoryAccessibilityLarge));
}

// Tests that the font returned by `PreferredFontForTextStyleWithWeight` has the
// requested weight and follows the content size category of the label that
// displays it.
TEST_F(CommonDynamicTypeUtilTest,
       PreferredFontForTextStyleWithWeightScalesWithDynamicType) {
  UIFont* font = PreferredFontForTextStyleWithWeight(UIFontTextStyleTitle2,
                                                     UIFontWeightBold);
  EXPECT_TRUE(font.fontDescriptor.symbolicTraits & UIFontDescriptorTraitBold);

  UILabel* label = [[UILabel alloc] init];
  label.adjustsFontForContentSizeCategory = YES;
  label.font = font;

  UITraitCollection* default_traits =
      [UITraitCollection traitCollectionWithPreferredContentSizeCategory:
                             UIContentSizeCategoryLarge];
  CGFloat default_point_size =
      [UIFontDescriptor
          preferredFontDescriptorWithTextStyle:UIFontTextStyleTitle2
                 compatibleWithTraitCollection:default_traits]
          .pointSize;
  UIFontMetrics* metrics =
      [UIFontMetrics metricsForTextStyle:UIFontTextStyleTitle2];
  for (UIContentSizeCategory category in @[
         UIContentSizeCategoryLarge,
         UIContentSizeCategoryAccessibilityExtraExtraExtraLarge
       ]) {
    label.traitOverrides.preferredContentSizeCategory = category;
    [label updateTraitsIfNeeded];
    CGFloat expected_point_size =
        [metrics scaledValueForValue:default_point_size
            compatibleWithTraitCollection:
                [UITraitCollection
                    traitCollectionWithPreferredContentSizeCategory:category]];
    EXPECT_NEAR(expected_point_size, label.font.pointSize, 0.5);
  }
}

// Tests that the font returned by `PreferredFontForTextStyleWithWeight` with a
// `max_size` keeps the requested weight and doesn't scale beyond `max_size`.
TEST_F(CommonDynamicTypeUtilTest,
       PreferredFontForTextStyleWithWeightStopsScalingAtMaxSize) {
  constexpr CGFloat kMaxSize = 24;
  UILabel* label = [[UILabel alloc] init];
  label.adjustsFontForContentSizeCategory = YES;
  label.font = PreferredFontForTextStyleWithWeight(UIFontTextStyleTitle2,
                                                   UIFontWeightBold, kMaxSize);

  label.traitOverrides.preferredContentSizeCategory =
      UIContentSizeCategoryAccessibilityExtraExtraExtraLarge;
  [label updateTraitsIfNeeded];

  EXPECT_TRUE(label.font.fontDescriptor.symbolicTraits &
              UIFontDescriptorTraitBold);
  EXPECT_NEAR(kMaxSize, label.font.pointSize, 0.5);
}
