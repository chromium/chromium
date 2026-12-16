// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/ui/popup/carousel/omnibox_popup_carousel_control.h"

#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/omnibox/public/omnibox_popup_accessibility_identifier_constants.h"
#import "ios/chrome/browser/omnibox/ui/popup/carousel/carousel_item.h"
#import "ios/chrome/browser/omnibox/ui/popup/carousel/carousel_item_menu_provider.h"
#import "ios/chrome/browser/omnibox/ui/popup/carousel/omnibox_popup_carousel_cell.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/favicon/favicon_view.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

class OmniboxPopupCarouselControlTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    delegate_ = [OCMockObject
        mockForProtocol:@protocol(OmniboxPopupCarouselControlDelegate)];
    menu_provider_ =
        [OCMockObject mockForProtocol:@protocol(CarouselItemMenuProvider)];

    carousel_item_ = [[CarouselItem alloc] init];
    carousel_item_.title = @"Some title";

    carousel_control_ = [[OmniboxPopupCarouselControl alloc] init];
    carousel_control_.delegate = delegate_;
    // Configure control with `carousel_item_`. This adds the subviews to the
    // control.
    carousel_control_.carouselItem = carousel_item_;
  }

  OCMockObject<OmniboxPopupCarouselControlDelegate>* delegate_;
  OCMockObject<CarouselItemMenuProvider>* menu_provider_;
  OmniboxPopupCarouselControl* carousel_control_;
  CarouselItem* carousel_item_;
};

// Tests that the control width is equal to the
// `kOmniboxPopupCarouselControlWidth`.
TEST_F(OmniboxPopupCarouselControlTest, WidthIsEqualToConstant) {
  // Compute the size of the control with unlimited space.
  CGSize sizeThatFits = [carousel_control_ sizeThatFits:CGSizeZero];
  EXPECT_EQ(sizeThatFits.width, kOmniboxPopupCarouselControlWidth);
}

// Tests that the accessibility label matches the displayed text.
TEST_F(OmniboxPopupCarouselControlTest, AccessibilityText) {
  EXPECT_NSEQ(carousel_item_.title, carousel_control_.accessibilityLabel);
}

// Tests that the label of CarouselItem is present and correct.
TEST_F(OmniboxPopupCarouselControlTest, LabelIsPresentAndCorrect) {
  UILabel* label = chrome_test_util::FindViewById<UILabel>(
      carousel_control_, kOmniboxCarouselControlLabelAccessibilityIdentifier);
  EXPECT_TRUE(label);
  EXPECT_EQ(label.text, carousel_item_.title);
}

// Tests that the delegate is called when selecting the control.
TEST_F(OmniboxPopupCarouselControlTest, DelegateCarouselControlSelection) {
  [[delegate_ expect] carouselControlDidBecomeFocused:carousel_control_];
  carousel_control_.selected = YES;
  EXPECT_OCMOCK_VERIFY(delegate_);
}

// Tests that OmniboxPopupCarouselCell updates its background color when size
// class traits change between compact and regular.
TEST_F(OmniboxPopupCarouselControlTest,
       CarouselCellUpdatesBackgroundColorOnTraitChange) {
  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 400, 800)];
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  window.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;

  OmniboxPopupCarouselCell* cell = [[OmniboxPopupCarouselCell alloc]
        initWithStyle:UITableViewCellStyleDefault
      reuseIdentifier:@"OmniboxPopupCarouselCell"];
  [window addSubview:cell];
  [window layoutIfNeeded];

  EXPECT_NSEQ([UIColor colorNamed:kGroupedSecondaryBackgroundColor],
              cell.backgroundColor);

  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
  window.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  [window layoutIfNeeded];

  EXPECT_NSEQ([UIColor colorNamed:kPrimaryBackgroundColor],
              cell.backgroundColor);
}

}  // namespace
