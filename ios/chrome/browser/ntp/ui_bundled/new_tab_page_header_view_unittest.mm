// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_header_view.h"

#import <UIKit/UIKit.h>

#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/ntp/search_engine_logo/ui/search_engine_logo_state.h"
#import "ios/chrome/browser/ntp/ui_bundled/fake_location_bar_view.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_feature.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_header_commands.h"
#import "ios/chrome/browser/ntp/ui_bundled/ntp_tools_menu_button.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

// Exposes the header's fakebox buttons, and its toolbar setup, which
// `NewTabPageViewController` and `setupSubviews` otherwise do along with the
// rest of the header.
@interface NewTabPageHeaderView (Testing)
@property(nonatomic, readonly) UIButton* voiceSearchButton;
@property(nonatomic, readonly) UIButton* plusButton;
@property(nonatomic, strong) NTPToolsMenuButton* toolsMenuButton;
- (void)addToolbarView:(UIView*)toolbarView;
- (void)addCustomizationMenu;
- (void)addToolsMenu;
@end

namespace {

constexpr CGFloat kHeaderWidth = 800.0;
constexpr CGFloat kHeaderHeight = 300.0;
constexpr CGFloat kExpectedIconContainerSize = 24.0;
constexpr CGFloat kExpectedLogoSize = 22.0;
constexpr CGFloat kExpectedFakeboxHorizontalMargin = 20.0;
constexpr CGFloat kExpectedFakeboxVerticalMargin = 24.0;
constexpr CGFloat kExpectedButtonTopContentInset = 2.0;
constexpr CGFloat kExpectedLogoCenterX = 32.0;
constexpr CGFloat kExpectedLogoCenterY = 36.0;

class NewTabPageHeaderViewTest : public PlatformTest {
 protected:
  // Creates, configures, and lays out a `NewTabPageHeaderView` at scroll
  // offset 0.
  NewTabPageHeaderView* CreateHeaderView() {
    layout_guide_center_ = [[LayoutGuideCenter alloc] init];
    NewTabPageHeaderView* header_view =
        [[NewTabPageHeaderView alloc] initWithUseNewBadgeForLensButton:NO
                                       useNewBadgeForCustomizationMenu:NO];
    header_view.layoutGuideCenter = layout_guide_center_;
    command_handler_ = OCMProtocolMock(@protocol(NewTabPageHeaderCommands));
    header_view.commandHandler = command_handler_;
    [header_view setupSubviews];
    header_view.isGoogleDefaultSearchEngine = YES;
    search_engine_logo_view_ = [[UIView alloc] init];
    header_view.searchEngineLogoView = search_engine_logo_view_;
    [header_view searchEngineLogoStateDidChange:SearchEngineLogoState::kLogo];

    header_view.translatesAutoresizingMaskIntoConstraints = YES;
    header_view.frame = CGRectMake(0, 0, kHeaderWidth, kHeaderHeight);
    [header_view updateFakeOmniboxForOffset:0
                                screenWidth:kHeaderWidth
                             safeAreaInsets:UIEdgeInsetsZero];
    [header_view layoutIfNeeded];
    return header_view;
  }

  // Creates a visible `NewTabPageHeaderView` configured with portrait
  // (Compact x Regular) traits.
  NewTabPageHeaderView* CreatePortraitHeaderView() {
    NewTabPageHeaderView* header_view = CreateHeaderView();
    header_view.showing = YES;
    id<UITraitOverrides> trait_overrides = header_view.traitOverrides;
    trait_overrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
    trait_overrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
    [header_view updateTraitsIfNeeded];
    return header_view;
  }

 private:
  LayoutGuideCenter* layout_guide_center_;
  id<NewTabPageHeaderCommands> command_handler_;
  UIView* search_engine_logo_view_;
};

// Tests that when `kNewTabPageUICleanup` is enabled, the fakebox leading logo
// view (22x22) is centered inside a non-interactive 24x24 container at 20pt
// from the leading edge, and the trailing voice search button is sized to
// 24x24 with 20pt trailing margin, 24pt vertical margins, and a 2pt top content
// inset.
TEST_F(NewTabPageHeaderViewTest, FakeboxIconSizingUICleanup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kNewTabPageUICleanup}, {kPlusButtonInFakebox});

  NewTabPageHeaderView* header_view = CreateHeaderView();

  UIView* fakebox = [header_view fakeOmniboxView];
  ASSERT_NE(nil, fakebox);

  ASSERT_NE(nil, header_view.voiceSearchButton);
  CGRect voice_frame_in_fakebox =
      [fakebox convertRect:header_view.voiceSearchButton.bounds
                  fromView:header_view.voiceSearchButton];
  EXPECT_FLOAT_EQ(kExpectedIconContainerSize,
                  voice_frame_in_fakebox.size.width);
  EXPECT_FLOAT_EQ(kExpectedIconContainerSize,
                  voice_frame_in_fakebox.size.height);
  EXPECT_FLOAT_EQ(kExpectedFakeboxVerticalMargin,
                  voice_frame_in_fakebox.origin.y);
  EXPECT_FLOAT_EQ(fakebox.bounds.size.width - kExpectedFakeboxHorizontalMargin,
                  CGRectGetMaxX(voice_frame_in_fakebox));
  EXPECT_FLOAT_EQ(
      kExpectedButtonTopContentInset,
      header_view.voiceSearchButton.configuration.contentInsets.top);

  UIImageView* logo_image_view =
      chrome_test_util::FindViewWithPredicate<UIImageView>(
          fakebox, ^BOOL(UIView* view) {
            return [view isKindOfClass:[UIImageView class]] &&
                   view.superview.superview == fakebox &&
                   [view.superview isMemberOfClass:[UIView class]];
          });
  ASSERT_NE(nil, logo_image_view);
  EXPECT_FLOAT_EQ(kExpectedLogoSize, logo_image_view.bounds.size.width);
  EXPECT_FLOAT_EQ(kExpectedLogoSize, logo_image_view.bounds.size.height);

  UIView* logo_container = logo_image_view.superview;
  EXPECT_FLOAT_EQ(kExpectedIconContainerSize, logo_container.frame.size.width);
  EXPECT_FLOAT_EQ(kExpectedIconContainerSize, logo_container.frame.size.height);
  EXPECT_FLOAT_EQ(kExpectedFakeboxHorizontalMargin,
                  logo_container.frame.origin.x);
  EXPECT_FLOAT_EQ(kExpectedFakeboxVerticalMargin,
                  logo_container.frame.origin.y);
  CGPoint logo_center_in_fakebox =
      [fakebox convertPoint:logo_image_view.center
                   fromView:logo_image_view.superview];
  EXPECT_FLOAT_EQ(kExpectedLogoCenterX, logo_center_in_fakebox.x);
  EXPECT_FLOAT_EQ(kExpectedLogoCenterY, logo_center_in_fakebox.y);

  // Taps on the 24x24 logo container should pass through to `fakeLocationBar`.
  FakeLocationBarView* fake_location_bar =
      chrome_test_util::FindViewByClass<FakeLocationBarView>(fakebox);
  ASSERT_NE(nil, fake_location_bar);
  EXPECT_EQ(fake_location_bar, [fakebox hitTest:logo_center_in_fakebox
                                      withEvent:nil]);
}

// Tests that when `kNewTabPageUICleanup` and `kPlusButtonInFakebox` are
// enabled, the plus button is sized to 24x24 with 20pt leading margin and 24pt
// vertical margins.
TEST_F(NewTabPageHeaderViewTest, FakeboxPlusButtonSizingUICleanup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kNewTabPageUICleanup, kPlusButtonInFakebox},
                                {});

  NewTabPageHeaderView* header_view = CreateHeaderView();
  [header_view setAIMAllowed:YES];
  [header_view setFuseboxEligible:YES];
  [header_view layoutIfNeeded];

  ASSERT_NE(nil, header_view.plusButton);
  EXPECT_FLOAT_EQ(kExpectedIconContainerSize,
                  header_view.plusButton.frame.size.width);
  EXPECT_FLOAT_EQ(kExpectedIconContainerSize,
                  header_view.plusButton.frame.size.height);
  EXPECT_FLOAT_EQ(kExpectedFakeboxHorizontalMargin,
                  header_view.plusButton.frame.origin.x);
  EXPECT_FLOAT_EQ(kExpectedFakeboxVerticalMargin,
                  header_view.plusButton.frame.origin.y);
}

// Tests the header's Tools menu button through size class changes, with only
// its toolbar set up.
class NewTabPageHeaderViewToolsMenuTest : public PlatformTest {
 protected:
  NewTabPageHeaderViewToolsMenuTest() {
    layout_guide_center_ = [[LayoutGuideCenter alloc] init];
    header_ =
        [[NewTabPageHeaderView alloc] initWithUseNewBadgeForLensButton:NO
                                       useNewBadgeForCustomizationMenu:NO];
    header_.layoutGuideCenter = layout_guide_center_;
    // The Tools menu button is laid out in the toolbar, next to the
    // customization menu, so they must exist before any size class change adds
    // it.
    [header_ addToolbarView:[[UIView alloc] init]];
    [header_ addCustomizationMenu];
    // Regular-Compact (e.g. iPhone landscape) shows the Tools menu button in
    // the header and isn't the iPhone Duo folded layout.
    header_.traitOverrides.horizontalSizeClass =
        UIUserInterfaceSizeClassRegular;
    header_.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassCompact;
    [scoped_window_.Get() addSubview:header_];
    [header_ updateTraitsIfNeeded];
    [header_ addToolsMenu];
  }

  // Sets the header's horizontal size class and sends the trait change.
  void SetHorizontalSizeClass(UIUserInterfaceSizeClass size_class) {
    header_.traitOverrides.horizontalSizeClass = size_class;
    [header_ updateTraitsIfNeeded];
  }

  ScopedKeyWindow scoped_window_;
  LayoutGuideCenter* layout_guide_center_;
  NewTabPageHeaderView* header_;
};

// Tests that the Tools menu button stays visible and keeps its guide through
// size class changes outside of the iPhone Duo folded layout.
TEST_F(NewTabPageHeaderViewToolsMenuTest,
       ToolsMenuButtonShownOutsideFoldedLayout) {
  if (IsDuoVerticalBarSupported()) {
    GTEST_SKIP() << "Requires a device without the iPhone Duo folded layout.";
  }
  NTPToolsMenuButton* button = header_.toolsMenuButton;
  ASSERT_NE(button, nil);
  EXPECT_FALSE(button.hidden);
  [layout_guide_center_ referenceView:button underName:kToolsMenuGuide];

  SetHorizontalSizeClass(UIUserInterfaceSizeClassCompact);
  EXPECT_EQ(button, header_.toolsMenuButton);
  EXPECT_FALSE(button.hidden);
  EXPECT_EQ(button,
            [layout_guide_center_ referencedViewUnderName:kToolsMenuGuide]);
}

// Tests that in the iPhone Duo folded layout, the hidden Tools menu button
// releases the Tools menu guide without taking it from the vertical sidebar,
// and takes it back once unfolded.
TEST_F(NewTabPageHeaderViewToolsMenuTest, HiddenToolsMenuButtonReleasesGuide) {
  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  NTPToolsMenuButton* button = header_.toolsMenuButton;
  ASSERT_NE(button, nil);
  EXPECT_FALSE(button.hidden);
  [layout_guide_center_ referenceView:button underName:kToolsMenuGuide];

  SetHorizontalSizeClass(UIUserInterfaceSizeClassCompact);
  EXPECT_TRUE(button.hidden);
  EXPECT_EQ(nil,
            [layout_guide_center_ referencedViewUnderName:kToolsMenuGuide]);

  // The vertical sidebar's button takes the guide while folded.
  UIView* sidebar_button = [[UIView alloc] init];
  [scoped_window_.Get() addSubview:sidebar_button];
  [layout_guide_center_ referenceView:sidebar_button underName:kToolsMenuGuide];
  [header_ setNeedsLayout];
  [header_ layoutIfNeeded];
  EXPECT_EQ(sidebar_button,
            [layout_guide_center_ referencedViewUnderName:kToolsMenuGuide]);

  // Leaving the folded layout at the top of the NTP gives the guide back to the
  // header.
  SetHorizontalSizeClass(UIUserInterfaceSizeClassRegular);
  EXPECT_FALSE(button.hidden);
  EXPECT_EQ(button,
            [layout_guide_center_ referencedViewUnderName:kToolsMenuGuide]);

  // Hiding the button doesn't clear the guide if the sidebar already took it.
  [layout_guide_center_ referenceView:sidebar_button underName:kToolsMenuGuide];
  SetHorizontalSizeClass(UIUserInterfaceSizeClassCompact);
  EXPECT_TRUE(button.hidden);
  EXPECT_EQ(sidebar_button,
            [layout_guide_center_ referencedViewUnderName:kToolsMenuGuide]);
}

// Tests that in split toolbar mode (portrait), the NTP logo fade-out offset
// shifts earlier by the extra top toolbar height in the iPhone Duo folded
// layout so it stays aligned with the full-height top toolbar.
TEST_F(NewTabPageHeaderViewTest, FakeOmniboxFadeShiftsInDuoFoldedPortrait) {
  if (IsDuoVerticalBarSupported()) {
    GTEST_SKIP() << "Requires a device without the iPhone Duo folded layout.";
  }

  NewTabPageHeaderView* header_view = CreatePortraitHeaderView();
  ASSERT_TRUE(IsSplitToolbarMode(header_view));
  ASSERT_FALSE(CanShowTabStrip(header_view));

  constexpr CGFloat kMidFadeOffset = 210.0;
  const CGFloat kToolbarHeightDelta =
      kToolbarHeight - kTopToolbarIPhonePortraitHeight;
  UIView* logo_view = header_view.searchEngineLogoView;

  [header_view updateFakeOmniboxForOffset:kMidFadeOffset
                              screenWidth:kHeaderWidth
                           safeAreaInsets:UIEdgeInsetsZero];
  const CGFloat baseline_alpha = logo_view.alpha;
  ASSERT_GT(baseline_alpha, 0.0);
  ASSERT_LT(baseline_alpha, 1.0);

  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  [header_view updateFakeOmniboxForOffset:kMidFadeOffset - kToolbarHeightDelta
                              screenWidth:kHeaderWidth
                           safeAreaInsets:UIEdgeInsetsZero];
  EXPECT_FLOAT_EQ(baseline_alpha, logo_view.alpha);

  [header_view updateFakeOmniboxForOffset:kMidFadeOffset
                              screenWidth:kHeaderWidth
                           safeAreaInsets:UIEdgeInsetsZero];
  EXPECT_LT(logo_view.alpha, baseline_alpha);
}

// Tests that in bottom-omnibox mode, the NTP logo fade-out offset is unchanged
// in the iPhone Duo folded layout.
TEST_F(NewTabPageHeaderViewTest,
       FakeOmniboxFadeUnchangedForBottomOmniboxOnDuo) {
  if (IsDuoVerticalBarSupported()) {
    GTEST_SKIP() << "Requires a device without the iPhone Duo folded layout.";
  }
  if (!IsBottomOmniboxAvailable()) {
    GTEST_SKIP() << "Requires bottom omnibox availability.";
  }

  NewTabPageHeaderView* header_view = CreatePortraitHeaderView();
  [header_view setOmniboxInBottomPosition:YES];
  ASSERT_TRUE(IsSplitToolbarMode(header_view));

  constexpr CGFloat kMidFadeOffset = 264.0;
  UIView* logo_view = header_view.searchEngineLogoView;
  [header_view updateFakeOmniboxForOffset:kMidFadeOffset
                              screenWidth:kHeaderWidth
                           safeAreaInsets:UIEdgeInsetsZero];
  const CGFloat baseline_alpha = logo_view.alpha;
  ASSERT_GT(baseline_alpha, 0.0);
  ASSERT_LT(baseline_alpha, 1.0);

  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  [header_view updateFakeOmniboxForOffset:kMidFadeOffset
                              screenWidth:kHeaderWidth
                           safeAreaInsets:UIEdgeInsetsZero];
  EXPECT_FLOAT_EQ(baseline_alpha, logo_view.alpha);
}

}  // namespace
