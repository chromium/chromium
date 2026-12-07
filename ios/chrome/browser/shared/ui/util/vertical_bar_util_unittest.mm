// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"

#import "ios/chrome/browser/shared/public/features/features.h"
#import "testing/platform_test.h"

namespace {

// Bounds of a view filling a folded iPhone Duo's screen in portrait.
constexpr CGRect kFoldedViewBounds = {{0, 0}, {466, 678}};

// Width of the vertical bar column on a folded iPhone Duo.
constexpr CGFloat kColumnWidth = 84;

// Frames of the vertical bar column on the right and left edges of
// `kFoldedViewBounds`.
constexpr CGRect kRightColumnFrame = {{466 - kColumnWidth, 0},
                                      {kColumnWidth, 678}};
constexpr CGRect kLeftColumnFrame = {{0, 0}, {kColumnWidth, 678}};

// Returns a trait collection with `size_class` as its horizontal size class.
UITraitCollection* TraitsWithHorizontalSizeClass(
    UIUserInterfaceSizeClass size_class) {
  return [UITraitCollection
      traitCollectionWithTraits:^(id<UIMutableTraits> mutable_traits) {
        mutable_traits.horizontalSizeClass = size_class;
      }];
}

}  // namespace

using VerticalBarUtilTest = PlatformTest;

#if defined(__IPHONE_27_1) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_1

// Tests that on iPhone Duo the bar is kept for compact and unspecified widths
// and disabled for regular widths.
TEST_F(VerticalBarUtilTest, DuoBehaviorFollowsHorizontalSizeClass) {
  if (!IsDuoDevice()) {
    GTEST_SKIP() << "Requires an iPhone Duo simulator.";
  }
  if (@available(iOS 27.1, *)) {
    EXPECT_EQ(UIVerticalBarBehaviorAutomatic,
              PreferredVerticalBarBehavior(TraitsWithHorizontalSizeClass(
                  UIUserInterfaceSizeClassCompact)));
    EXPECT_EQ(UIVerticalBarBehaviorAutomatic,
              PreferredVerticalBarBehavior(TraitsWithHorizontalSizeClass(
                  UIUserInterfaceSizeClassUnspecified)));
    EXPECT_EQ(UIVerticalBarBehaviorDisabled,
              PreferredVerticalBarBehavior(TraitsWithHorizontalSizeClass(
                  UIUserInterfaceSizeClassRegular)));
  } else {
    GTEST_SKIP() << "Requires iOS 27.1.";
  }
}

// Tests that the vertical bar is supported on iPhone Duo, and that its folded
// layout is used outside of regular widths.
TEST_F(VerticalBarUtilTest, SupportedOnDuo) {
  if (!IsDuoDevice()) {
    GTEST_SKIP() << "Requires an iPhone Duo simulator.";
  }
  if (@available(iOS 27.1, *)) {
    EXPECT_TRUE(IsDuoVerticalBarSupported());
    EXPECT_TRUE(IsDuoFoldedLayout(
        TraitsWithHorizontalSizeClass(UIUserInterfaceSizeClassCompact)));
    EXPECT_FALSE(IsDuoFoldedLayout(
        TraitsWithHorizontalSizeClass(UIUserInterfaceSizeClassRegular)));
  } else {
    GTEST_SKIP() << "Requires iOS 27.1.";
  }
}

// Tests that other devices keep the system default for every width.
TEST_F(VerticalBarUtilTest, NonDuoKeepsSystemDefault) {
  if (IsDuoDevice()) {
    GTEST_SKIP() << "Requires a non-Duo simulator.";
  }
  if (@available(iOS 27.1, *)) {
    EXPECT_EQ(UIVerticalBarBehaviorAutomatic,
              PreferredVerticalBarBehavior(TraitsWithHorizontalSizeClass(
                  UIUserInterfaceSizeClassRegular)));
  } else {
    GTEST_SKIP() << "Requires iOS 27.1.";
  }
}

#endif

// Tests that the vertical bar and its folded layout aren't supported on other
// devices.
TEST_F(VerticalBarUtilTest, NotSupportedOnNonDuo) {
  if (IsDuoDevice()) {
    GTEST_SKIP() << "Requires a non-Duo simulator.";
  }
  EXPECT_FALSE(IsDuoVerticalBarSupported());
  EXPECT_FALSE(IsDuoFoldedLayout(
      TraitsWithHorizontalSizeClass(UIUserInterfaceSizeClassCompact)));
}

// Tests that, wherever the vertical bar is supported, its folded layout is
// used for compact and unspecified widths and not for regular ones, where the
// bar is disabled, and that the support set for testing is restored after.
TEST_F(VerticalBarUtilTest, FoldedLayoutFollowsHorizontalSizeClass) {
  const bool supported = IsDuoVerticalBarSupported();
  {
    ScopedDuoVerticalBarSupportedForTesting scoped_supported;
    EXPECT_TRUE(IsDuoVerticalBarSupported());
    EXPECT_TRUE(IsDuoFoldedLayout(
        TraitsWithHorizontalSizeClass(UIUserInterfaceSizeClassCompact)));
    EXPECT_TRUE(IsDuoFoldedLayout(
        TraitsWithHorizontalSizeClass(UIUserInterfaceSizeClassUnspecified)));
    EXPECT_FALSE(IsDuoFoldedLayout(
        TraitsWithHorizontalSizeClass(UIUserInterfaceSizeClassRegular)));
#if defined(__IPHONE_27_1) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_1
    if (@available(iOS 27.1, *)) {
      EXPECT_EQ(UIVerticalBarBehaviorAutomatic,
                PreferredVerticalBarBehavior(TraitsWithHorizontalSizeClass(
                    UIUserInterfaceSizeClassCompact)));
      EXPECT_EQ(UIVerticalBarBehaviorDisabled,
                PreferredVerticalBarBehavior(TraitsWithHorizontalSizeClass(
                    UIUserInterfaceSizeClassRegular)));
    }
#endif
  }
  EXPECT_EQ(supported, IsDuoVerticalBarSupported());
}

// Tests that the bar is inactive when the system reports no bar edge, as for
// standalone trait collections and non-Duo devices. The active case needs a
// window where the system reserved the column, so it isn't covered here.
TEST_F(VerticalBarUtilTest, InactiveWithoutSystemBarEdge) {
  EXPECT_FALSE(IsVerticalBarActive(
      TraitsWithHorizontalSizeClass(UIUserInterfaceSizeClassCompact)));
}

// Tests that the frame set for testing replaces the column's, including no
// column, and that the system's applies again after.
TEST_F(VerticalBarUtilTest, ColumnFrameForTesting) {
  UIView* view = [[UIView alloc] initWithFrame:kFoldedViewBounds];
  const CGRect column = CGRectMake(382, 0, 84, 678);
  {
    ScopedVerticalBarColumnFrameForTesting column_frame(column);
    EXPECT_TRUE(CGRectEqualToRect(column, VerticalBarColumnFrame(view)));
    column_frame.SetFrame(CGRectNull);
    EXPECT_TRUE(CGRectIsNull(VerticalBarColumnFrame(view)));
  }
  EXPECT_TRUE(CGRectIsNull(VerticalBarColumnFrame(view)));
}

// Tests that there's no column frame when the bar is inactive.
TEST_F(VerticalBarUtilTest, NoColumnFrameWhenInactive) {
  UIView* view = [[UIView alloc] initWithFrame:kFoldedViewBounds];
  EXPECT_TRUE(CGRectIsNull(VerticalBarColumnFrame(view)));
}

// Tests that the column insets keep content out of a column on either edge,
// and that there are none without a column.
TEST_F(VerticalBarUtilTest, ColumnInsetsForFrame) {
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      UIEdgeInsetsMake(0, 0, 0, kColumnWidth),
      VerticalBarColumnInsetsForFrame(kFoldedViewBounds, kRightColumnFrame)));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      UIEdgeInsetsMake(0, kColumnWidth, 0, 0),
      VerticalBarColumnInsetsForFrame(kFoldedViewBounds, kLeftColumnFrame)));
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      UIEdgeInsetsZero,
      VerticalBarColumnInsetsForFrame(kFoldedViewBounds, CGRectNull)));
}

// Tests that the column is the full-height strip under the larger side inset,
// the right one when equal, and that there's none without side insets or
// before the view is laid out.
TEST_F(VerticalBarUtilTest, ColumnFrameForSafeArea) {
  CGRect bounds = kFoldedViewBounds;
  EXPECT_TRUE(CGRectEqualToRect(CGRectMake(382, 0, 84, 678),
                                VerticalBarColumnFrameForSafeArea(
                                    bounds, UIEdgeInsetsMake(0, 0, 34, 84))));
  EXPECT_TRUE(CGRectEqualToRect(CGRectMake(0, 0, 84, 678),
                                VerticalBarColumnFrameForSafeArea(
                                    bounds, UIEdgeInsetsMake(0, 84, 34, 0))));
  EXPECT_TRUE(CGRectEqualToRect(CGRectMake(426, 0, 40, 678),
                                VerticalBarColumnFrameForSafeArea(
                                    bounds, UIEdgeInsetsMake(0, 40, 0, 40))));
  EXPECT_TRUE(CGRectIsNull(VerticalBarColumnFrameForSafeArea(
      bounds, UIEdgeInsetsMake(82, 0, 34, 0))));
  EXPECT_TRUE(CGRectIsNull(VerticalBarColumnFrameForSafeArea(
      CGRectZero, UIEdgeInsetsMake(0, 0, 34, 84))));
}
