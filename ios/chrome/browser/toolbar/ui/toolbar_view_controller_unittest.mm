// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/ui/toolbar_view_controller.h"

#import <vector>

#import "base/apple/foundation_util.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/toolbar/tab_group/ui/tab_group_indicator_view.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_actions.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_constants.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_factory.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Size of the iPhone Duo cover display in portrait.
constexpr CGSize kPortraitScreenSize = {466, 678};

// Size of the iPhone Duo cover display in landscape.
constexpr CGSize kLandscapeScreenSize = {678, 466};

// Width of the toolbar next to the vertical sidebar in portrait.
constexpr CGFloat kToolbarWidthNextToSidebar = 382;

// Width that the location bar's content prefers, narrower than the toolbar.
constexpr CGFloat kNarrowLocationBarWidth = 200;

// Minimum width of the location bar when it fills the toolbar next to the
// vertical sidebar.
constexpr CGFloat kMinimumExpandedLocationBarWidth = 300;

// The toolbar designs under test.
enum class ToolbarDesign {
  kDefault,
  kOldDesign,
  kFiveButtonLayout,
};

// Returns the index of `view` in its superview's arranged subviews, or
// `NSNotFound` if its superview isn't a stack view.
NSUInteger ArrangedIndex(UIView* view) {
  UIStackView* stack = base::apple::ObjCCast<UIStackView>(view.superview);
  return stack ? [stack.arrangedSubviews indexOfObject:view] : NSNotFound;
}

// Returns whether `view` and its ancestors up to `root` are all shown.
bool IsShownIn(UIView* view, UIView* root) {
  for (UIView* ancestor = view; ancestor && ancestor != root;
       ancestor = ancestor.superview) {
    if (ancestor.hidden) {
      return false;
    }
  }
  return true;
}

}  // namespace

class ToolbarViewControllerTest
    : public PlatformTest,
      public testing::WithParamInterface<ToolbarDesign> {
 protected:
  ToolbarViewControllerTest() {
    std::vector<base::test::FeatureRef> enabled = {kChromeNextIa};
    std::vector<base::test::FeatureRef> disabled;
    switch (GetParam()) {
      case ToolbarDesign::kDefault:
        disabled = {kNextOldDesign, kFiveButtonAppBarLayout};
        break;
      case ToolbarDesign::kOldDesign:
        enabled.push_back(kNextOldDesign);
        disabled = {kFiveButtonAppBarLayout};
        break;
      case ToolbarDesign::kFiveButtonLayout:
        enabled.push_back(kNextOldDesign);
        enabled.push_back(kFiveButtonAppBarLayout);
        break;
    }
    feature_list_.InitWithFeatures(enabled, disabled);
  }

  void SetUp() override {
    PlatformTest::SetUp();
    layout_guide_center_ = [[LayoutGuideCenter alloc] init];
    button_actions_ = [[ToolbarButtonActions alloc] init];
    top_view_controller_ = CreateViewController(/*top_position=*/true);
    bottom_view_controller_ = CreateViewController(/*top_position=*/false);
    [top_view_controller_ setHasOmnibox:YES];
    [bottom_view_controller_ setHasOmnibox:NO];
  }

  // Returns a loaded toolbar view controller with the size classes of the
  // iPhone Duo folded posture, the only one with a vertical sidebar.
  ToolbarViewController* CreateViewController(bool top_position) {
    ToolbarViewController* view_controller =
        [[ToolbarViewController alloc] initInIncognito:NO
                                           topPosition:top_position];
    view_controller.buttonFactory =
        [[ToolbarButtonFactory alloc] initWithIncognito:NO];
    view_controller.buttonActions = button_actions_;
    view_controller.layoutGuideCenter = layout_guide_center_;
    view_controller.traitOverrides.horizontalSizeClass =
        UIUserInterfaceSizeClassCompact;
    view_controller.traitOverrides.verticalSizeClass =
        UIUserInterfaceSizeClassRegular;
    [view_controller loadViewIfNeeded];
    return view_controller;
  }

  // Returns `view_controller`'s button with `identifier`.
  UIView* Button(ToolbarViewController* view_controller, NSString* identifier) {
    return chrome_test_util::FindViewById(view_controller.view, identifier,
                                          /*expect_uniqueness=*/false);
  }

  // Shows the NTP, then a loaded page, which updates the loading UI.
  void ShowPageAfterNTP() {
    for (bool ntp_visible : {true, false}) {
      [top_view_controller_ setNTPVisible:ntp_visible
                                isLoading:NO
                          loadingProgress:0];
    }
  }

  // Expects that none of `view_controller`'s control buttons is shown in it.
  void ExpectControlButtonsHidden(ToolbarViewController* view_controller) {
    for (NSString* identifier in control_button_identifiers_) {
      UIView* button = Button(view_controller, identifier);
      ASSERT_TRUE(button) << identifier.UTF8String;
      EXPECT_FALSE(IsShownIn(button, view_controller.view))
          << identifier.UTF8String;
    }
  }

  // Expects that the shown button of `share_buttons` owns the share guide.
  void ExpectShownShareButtonOwnsGuide(NSArray<UIView*>* share_buttons) {
    UIView* owner =
        [layout_guide_center_ referencedViewUnderName:kShareButtonGuide];
    ASSERT_TRUE([share_buttons containsObject:owner]);
    EXPECT_TRUE(IsShownIn(owner, top_view_controller_.view));
  }

  // Returns the top toolbar's share buttons.
  NSArray<UIView*>* ShareButtons() {
    return chrome_test_util::FindViewsWithPredicate(
        top_view_controller_.view, ^BOOL(UIView* view) {
          return [view.accessibilityIdentifier
              isEqualToString:kToolbarShareButtonIdentifier];
        });
  }

  base::test::ScopedFeatureList feature_list_;
  // The view controllers have the iPhone Duo folded layout's size classes.
  ScopedDuoVerticalBarSupportedForTesting duo_supported_;
  LayoutGuideCenter* layout_guide_center_;
  ToolbarButtonActions* button_actions_;
  ToolbarViewController* top_view_controller_;
  ToolbarViewController* bottom_view_controller_;
  NSArray<NSString*>* control_button_identifiers_ = @[
    kToolbarBackButtonIdentifier, kToolbarForwardButtonIdentifier,
    kToolbarTabGridButtonIdentifier, kToolbarToolsMenuButtonIdentifier
  ];
};

INSTANTIATE_TEST_SUITE_P(,
                         ToolbarViewControllerTest,
                         testing::Values(ToolbarDesign::kDefault,
                                         ToolbarDesign::kOldDesign,
                                         ToolbarDesign::kFiveButtonLayout));

// Tests that the toolbar hides its control buttons while the vertical sidebar
// shows them, letting the location bar fill the toolbar, and that they're back
// in place, unchanged, once the sidebar goes.
// (In the five button layout, the compact-width toolbar's back, forward and
// tab grid buttons are already hidden by their visibility mask.)
TEST_P(ToolbarViewControllerTest, HidesControlButtonsForVerticalSidebar) {
  [top_view_controller_ setCanGoForward:YES animated:NO];
  NSMutableArray<UIView*>* buttons = [NSMutableArray array];
  NSMutableArray<UIView*>* superviews = [NSMutableArray array];
  std::vector<NSUInteger> indexes;
  std::vector<bool> shown;
  for (NSString* identifier in control_button_identifiers_) {
    UIView* button = Button(top_view_controller_, identifier);
    ASSERT_TRUE(button) << identifier.UTF8String;
    const NSUInteger arranged_index = ArrangedIndex(button);
    ASSERT_NE(static_cast<NSUInteger>(NSNotFound), arranged_index)
        << identifier.UTF8String;
    [buttons addObject:button];
    [superviews addObject:button.superview];
    indexes.push_back(arranged_index);
    shown.push_back(IsShownIn(button, top_view_controller_.view));
  }

  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:YES];
  ExpectControlButtonsHidden(top_view_controller_);
  // With its stack buttons hidden, the trailing stack collapses to zero width,
  // and the location bar fills the toolbar even when its content prefers a
  // narrower width.
  UIView* assistant =
      Button(top_view_controller_, kToolbarAssistantButtonIdentifier);
  ASSERT_TRUE(assistant);
  EXPECT_TRUE(assistant.hidden);
  UIViewController* location_bar = [[UIViewController alloc] init];
  NSLayoutConstraint* narrow_content = [location_bar.view.widthAnchor
      constraintEqualToConstant:kNarrowLocationBarWidth];
  narrow_content.priority = UILayoutPriorityDefaultHigh;
  narrow_content.active = YES;
  [top_view_controller_
      setLocationBarViewController:location_bar
          andSteadyViewLayoutGuide:[[UILayoutGuide alloc] init]];
  [top_view_controller_.view.widthAnchor
      constraintEqualToConstant:kToolbarWidthNextToSidebar]
      .active = YES;
  [top_view_controller_.view layoutIfNeeded];
  EXPECT_EQ(0.0, assistant.superview.bounds.size.width);
  EXPECT_GT(location_bar.view.bounds.size.width,
            kMinimumExpandedLocationBarWidth);

  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:NO];
  for (NSUInteger i = 0; i < buttons.count; ++i) {
    UIView* button = buttons[i];
    NSString* identifier = control_button_identifiers_[i];
    EXPECT_EQ(superviews[i], button.superview) << identifier.UTF8String;
    EXPECT_EQ(indexes[i], ArrangedIndex(button)) << identifier.UTF8String;
    EXPECT_EQ(shown[i], IsShownIn(button, top_view_controller_.view))
        << identifier.UTF8String;
  }
}

// Tests that the forward button stays hidden while the control buttons are
// hidden, whatever the navigation state, and follows its own rules again
// afterwards.
TEST_P(ToolbarViewControllerTest, KeepsForwardButtonHiddenForVerticalSidebar) {
  [top_view_controller_ setCanGoForward:NO animated:NO];
  UIView* forward =
      Button(top_view_controller_, kToolbarForwardButtonIdentifier);
  ASSERT_TRUE(forward);
  bool shown = IsShownIn(forward, top_view_controller_.view);

  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:YES];
  [top_view_controller_ setCanGoForward:YES animated:NO];
  EXPECT_FALSE(IsShownIn(forward, top_view_controller_.view));
  [top_view_controller_ setCanGoForward:NO animated:NO];
  EXPECT_FALSE(IsShownIn(forward, top_view_controller_.view));

  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:NO];
  EXPECT_EQ(shown, IsShownIn(forward, top_view_controller_.view));
}

// Tests that the toolbar with the omnibox doesn't take the control buttons'
// guides back while they're hidden, whichever toolbar gets the omnibox, so the
// vertical sidebar's buttons keep them.
TEST_P(ToolbarViewControllerTest, KeepsGuidesReleasedWhenOmniboxMoves) {
  // The guides of the control buttons that a compact-width toolbar can own,
  // which the vertical sidebar's buttons own while it's shown.
  NSArray<GuideName*>* control_button_guides =
      @[ kBackButtonGuide, kForwardButtonGuide, kToolsMenuGuide ];
  UIWindow* window = [[UIWindow alloc]
      initWithFrame:CGRectMake(0, 0, kPortraitScreenSize.width,
                               kPortraitScreenSize.height)];
  [window addSubview:top_view_controller_.view];
  [window addSubview:bottom_view_controller_.view];
  [top_view_controller_ setCanGoForward:YES animated:NO];
  [bottom_view_controller_ setCanGoForward:YES animated:NO];
  EXPECT_EQ(Button(top_view_controller_, kToolbarToolsMenuButtonIdentifier),
            [layout_guide_center_ referencedViewUnderName:kToolsMenuGuide]);

  // The coordinator hides both toolbars' buttons, then the sidebar takes the
  // guides.
  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:YES];
  [bottom_view_controller_ setControlButtonsHiddenForVerticalSidebar:YES];
  for (GuideName* guide in control_button_guides) {
    EXPECT_FALSE([layout_guide_center_ referencedViewUnderName:guide])
        << guide.UTF8String;
  }
  UIView* sidebar_button = [[UIView alloc] init];
  for (GuideName* guide in control_button_guides) {
    [layout_guide_center_ referenceView:sidebar_button underName:guide];
  }

  // Moving the omnibox makes the toolbars update their guides.
  for (bool top_has_omnibox : {false, true}) {
    [bottom_view_controller_ setHasOmnibox:!top_has_omnibox];
    [top_view_controller_ setHasOmnibox:top_has_omnibox];
    ExpectControlButtonsHidden(top_view_controller_);
    ExpectControlButtonsHidden(bottom_view_controller_);
    for (GuideName* guide in control_button_guides) {
      EXPECT_EQ(sidebar_button,
                [layout_guide_center_ referencedViewUnderName:guide])
          << guide.UTF8String;
    }
  }

  // Once the sidebar released them, the toolbar with the omnibox takes them
  // back.
  for (GuideName* guide in control_button_guides) {
    [layout_guide_center_ referenceView:nil underName:guide];
  }
  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:NO];
  [bottom_view_controller_ setControlButtonsHiddenForVerticalSidebar:NO];
  EXPECT_EQ(Button(top_view_controller_, kToolbarToolsMenuButtonIdentifier),
            [layout_guide_center_ referencedViewUnderName:kToolsMenuGuide]);
  [top_view_controller_.view removeFromSuperview];
  [bottom_view_controller_.view removeFromSuperview];
}

// Tests that in folded landscape (compact height), where the toolbar would
// show the share and reload buttons next to the omnibox, the toolbar keeps
// just the omnibox while the control buttons are hidden, also across loading
// state changes, and shows them again afterwards. The omnibox shows the share
// button in the folded layout, so the toolbar never shows its own, even before
// the vertical sidebar shows up. The five button layout's omnibox has no share
// button, so its toolbar keeps its own.
TEST_P(ToolbarViewControllerTest, HidesShareAndReloadForSidebarInLandscape) {
  // The window lets the toolbar update its layout guides; it isn't shown.
  UIWindow* window = [[UIWindow alloc]
      initWithFrame:CGRectMake(0, 0, kLandscapeScreenSize.width,
                               kLandscapeScreenSize.height)];
  [window addSubview:top_view_controller_.view];
  top_view_controller_.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassCompact;
  [top_view_controller_.view layoutIfNeeded];
  // Leaving the NTP for a loaded page shows the reload button instead of stop.
  // (A page load would animate the progress bar past the end of the test.)
  ShowPageAfterNTP();
  NSArray<UIView*>* share_buttons = ShareButtons();
  UIView* reload = Button(top_view_controller_, kToolbarReloadButtonIdentifier);
  UIView* stop = Button(top_view_controller_, kToolbarStopButtonIdentifier);
  ASSERT_TRUE(reload);
  ASSERT_TRUE(stop);
  NSArray<UIView*>* buttons =
      [share_buttons arrayByAddingObjectsFromArray:@[ reload, stop ]];
  std::vector<bool> shown;
  for (UIView* button in buttons) {
    shown.push_back(IsShownIn(button, top_view_controller_.view));
  }
  ASSERT_TRUE(IsShownIn(reload, top_view_controller_.view));
  const bool keeps_share = GetParam() == ToolbarDesign::kFiveButtonLayout;
  if (keeps_share) {
    ExpectShownShareButtonOwnsGuide(share_buttons);
  } else {
    for (UIView* share_button in share_buttons) {
      EXPECT_FALSE(IsShownIn(share_button, top_view_controller_.view));
    }
    EXPECT_FALSE([share_buttons
        containsObject:[layout_guide_center_
                           referencedViewUnderName:kShareButtonGuide]]);
  }

  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:YES];
  // Updating the loading UI keeps the buttons hidden.
  ShowPageAfterNTP();
  for (NSUInteger i = 0; i < buttons.count; ++i) {
    bool expected_shown =
        keeps_share && [share_buttons containsObject:buttons[i]] && shown[i];
    EXPECT_EQ(expected_shown, IsShownIn(buttons[i], top_view_controller_.view))
        << buttons[i].accessibilityIdentifier.UTF8String;
  }
  if (keeps_share) {
    ExpectShownShareButtonOwnsGuide(share_buttons);
  } else {
    // No hidden toolbar button owns the share guide.
    EXPECT_FALSE([share_buttons
        containsObject:[layout_guide_center_
                           referencedViewUnderName:kShareButtonGuide]]);
  }

  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:NO];
  for (NSUInteger i = 0; i < buttons.count; ++i) {
    EXPECT_EQ(shown[i], IsShownIn(buttons[i], top_view_controller_.view))
        << buttons[i].accessibilityIdentifier.UTF8String;
  }
  [top_view_controller_.view removeFromSuperview];
}

// Tests that in folded portrait, the five button layout's toolbar keeps its
// leading share button, and the share guide, while the control buttons are
// hidden, as its omnibox has no share button.
TEST_P(ToolbarViewControllerTest, KeepsLeadingShareButtonForVerticalSidebar) {
  if (GetParam() != ToolbarDesign::kFiveButtonLayout) {
    GTEST_SKIP() << "Only the five button layout has a leading share button.";
  }
  // The window lets the toolbar update its layout guides; it isn't shown.
  UIWindow* window = [[UIWindow alloc]
      initWithFrame:CGRectMake(0, 0, kPortraitScreenSize.width,
                               kPortraitScreenSize.height)];
  [window addSubview:top_view_controller_.view];
  [top_view_controller_.view layoutIfNeeded];
  NSArray<UIView*>* share_buttons = ShareButtons();
  ExpectShownShareButtonOwnsGuide(share_buttons);

  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:YES];
  ExpectShownShareButtonOwnsGuide(share_buttons);

  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:NO];
  ExpectShownShareButtonOwnsGuide(share_buttons);
  [top_view_controller_.view removeFromSuperview];
}

// Tests that the assistant button updates its active highlight view and
// accessibility label without setting `selected` or
// `UIAccessibilityTraitSelected` when Gemini is opened and closed.
TEST_P(ToolbarViewControllerTest, AssistantButtonHighlightAndAccessibility) {
  ToolbarButton* button = base::apple::ObjCCastStrict<ToolbarButton>(
      Button(top_view_controller_, kToolbarAssistantButtonIdentifier));
  ASSERT_NE(button, nil);

  EXPECT_FALSE(button.showsActiveHighlight);
  EXPECT_FALSE(button.selected);
  EXPECT_EQ(chrome_test_util::FindViewById(
                button, kToolbarButtonActiveHighlightIdentifier),
            nil);
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GEMINI));
  EXPECT_EQ(button.accessibilityTraits & UIAccessibilityTraitSelected, 0ULL);

  [top_view_controller_ setAssistantButtonVisible:YES enabled:YES invoked:YES];
  [button layoutIfNeeded];
  EXPECT_TRUE(button.showsActiveHighlight);
  EXPECT_FALSE(button.selected);
  UIView* highlight_view = chrome_test_util::FindViewById(
      button, kToolbarButtonActiveHighlightIdentifier);
  ASSERT_NE(highlight_view, nil);
  EXPECT_EQ(highlight_view.alpha, 1.0);
  UITraitCollection* light_traits = [UITraitCollection
      traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleLight];
  UITraitCollection* dark_traits = [UITraitCollection
      traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleDark];
  EXPECT_NSEQ([highlight_view.backgroundColor
                  resolvedColorWithTraitCollection:light_traits],
              [UIColor.blackColor colorWithAlphaComponent:0.07]);
  EXPECT_NSEQ([highlight_view.backgroundColor
                  resolvedColorWithTraitCollection:dark_traits],
              [UIColor.blackColor colorWithAlphaComponent:0.25]);
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_CLOSE_GEMINI));
  EXPECT_EQ(button.accessibilityTraits & UIAccessibilityTraitSelected, 0ULL);

  if (GetParam() == ToolbarDesign::kDefault) {
    EXPECT_NE(highlight_view.superview, button);
    EXPECT_EQ(highlight_view.superview.superview, button);
  } else {
    EXPECT_EQ(highlight_view.superview, button);
    EXPECT_EQ(highlight_view.bounds.size.width, kToolbarButtonSize);
    EXPECT_EQ(highlight_view.bounds.size.height, kToolbarButtonSize);
    EXPECT_EQ(highlight_view.layer.cornerRadius, kToolbarButtonSize / 2.0);
    EXPECT_TRUE(highlight_view.clipsToBounds);

    button.hasBlueDot = YES;
    [button layoutIfNeeded];
    EXPECT_NE(highlight_view.layer.mask, nil);
  }

  [top_view_controller_ setAssistantButtonVisible:NO enabled:NO invoked:NO];
  EXPECT_TRUE(button.forceHidden);
  EXPECT_FALSE(button.enabled);
  EXPECT_FALSE(button.showsActiveHighlight);
  EXPECT_FALSE(button.selected);
  EXPECT_EQ(highlight_view.alpha, 0.0);
  EXPECT_NSEQ(button.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GEMINI));
  EXPECT_EQ(button.accessibilityTraits & UIAccessibilityTraitSelected, 0ULL);
}

// Tests that a toolbar without the omnibox skips omnibox/button fullscreen
// updates while still updating the tab group indicator, and catches up when
// `-setHasOmnibox:YES` is called.
TEST_P(ToolbarViewControllerTest,
       SkipsOmniboxFullscreenUpdatesWhenInactiveAndSyncsWhenActivated) {
  UIView* bottom_tools_button =
      Button(bottom_view_controller_, kToolbarToolsMenuButtonIdentifier);
  ASSERT_NE(bottom_tools_button, nil);
  NSString* collapsed_label =
      l10n_util::GetNSString(IDS_IOS_COLLAPSED_PRIMARY_TOOLBAR_BUTTON);
  UIView* collapsed_button = chrome_test_util::FindViewWithPredicate(
      bottom_view_controller_.view, ^BOOL(UIView* view) {
        return [view.accessibilityLabel isEqualToString:collapsed_label];
      });
  ASSERT_NE(collapsed_button, nil);

  // With `hasOmnibox == NO`, collapsing does not update button alpha or reveal
  // the collapsed tap target.
  ASSERT_EQ(bottom_tools_button.alpha, 1.0);
  ASSERT_TRUE(collapsed_button.hidden);
  [bottom_view_controller_ updateForFullscreenProgress:0.0];
  EXPECT_EQ(bottom_tools_button.alpha, 1.0);
  EXPECT_TRUE(collapsed_button.hidden);

  // Activating the omnibox syncs the toolbar to the recorded progress, and
  // deactivating hides the collapsed tap target again.
  [bottom_view_controller_ setHasOmnibox:YES];
  EXPECT_EQ(bottom_tools_button.alpha, 0.0);
  EXPECT_FALSE(collapsed_button.hidden);

  [bottom_view_controller_ setHasOmnibox:NO];
  EXPECT_TRUE(collapsed_button.hidden);

  // An inactive top toolbar still updates its tab group indicator alpha while
  // skipping its hidden buttons.
  TabGroupIndicatorView* tab_group_indicator =
      [[TabGroupIndicatorView alloc] init];
  [top_view_controller_ setTabGroupIndicatorView:tab_group_indicator];
  [top_view_controller_ setHasOmnibox:NO];
  UIView* top_tools_button =
      Button(top_view_controller_, kToolbarToolsMenuButtonIdentifier);
  ASSERT_NE(top_tools_button, nil);
  ASSERT_EQ(top_tools_button.alpha, 1.0);

  [top_view_controller_ updateForFullscreenProgress:0.0];
  EXPECT_EQ(tab_group_indicator.alpha, 0.0);
  EXPECT_EQ(top_tools_button.alpha, 1.0);

  [top_view_controller_ updateForFullscreenProgress:1.0];
  EXPECT_EQ(tab_group_indicator.alpha, 1.0);
}
