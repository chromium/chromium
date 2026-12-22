// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/ui/toolbar_view_controller.h"

#import <vector>

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/shared/public/commands/popup_menu_commands.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/toolbar/tab_group/ui/tab_group_indicator_view.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_actions.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_constants.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_factory.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_height_delegate.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_mutator.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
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
// vertical sidebar, beside the tools menu.
constexpr CGFloat kMinimumExpandedLocationBarWidth = 250;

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

class ToolbarViewControllerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    layout_guide_center_ = [[LayoutGuideCenter alloc] init];
    button_actions_ = [[ToolbarButtonActions alloc] init];
    top_view_controller_ = CreateViewController(/*top_position=*/true);
    bottom_view_controller_ = CreateViewController(/*top_position=*/false);
    [top_view_controller_ setHasOmnibox:YES];
    [bottom_view_controller_ setHasOmnibox:NO];
  }

  void TearDown() override {
    for (UIView* view in [window_.subviews copy]) {
      [view removeFromSuperview];
    }
    window_ = nil;
    PlatformTest::TearDown();
  }

  // Attaches `views` to an unshown `UIWindow` of `size` and returns it.
  // Attached views are detached in `TearDown()`.
  UIWindow* AttachToWindow(CGSize size, NSArray<UIView*>* views) {
    window_ = [[UIWindow alloc]
        initWithFrame:CGRectMake(0, 0, size.width, size.height)];
    for (UIView* view in views) {
      [window_ addSubview:view];
    }
    return window_;
  }

  // Returns a loaded toolbar view controller with the size classes of the
  // iPhone Duo folded posture, the only one with a vertical sidebar.
  ToolbarViewController* CreateViewController(bool top_position,
                                              bool incognito = false) {
    ToolbarViewController* view_controller =
        [[ToolbarViewController alloc] initInIncognito:incognito
                                           topPosition:top_position];
    view_controller.buttonFactory =
        [[ToolbarButtonFactory alloc] initWithIncognito:incognito];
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

  // The view controllers have the iPhone Duo folded layout's size classes.
  ScopedDuoVerticalBarSupportedForTesting duo_supported_;
  LayoutGuideCenter* layout_guide_center_;
  ToolbarButtonActions* button_actions_;
  ToolbarViewController* top_view_controller_;
  ToolbarViewController* bottom_view_controller_;
  UIWindow* window_;
  // The control buttons that the vertical sidebar shows instead of the toolbar.
  NSArray<NSString*>* control_button_identifiers_ = @[
    kToolbarBackButtonIdentifier, kToolbarForwardButtonIdentifier,
    kToolbarTabGridButtonIdentifier
  ];
};

// Tests that the toolbar hides the control buttons that the vertical sidebar
// shows, keeping its tools menu next to the location bar, and that they're back
// in place, unchanged, once the sidebar goes.
// (The compact-width toolbar's back, forward and tab grid buttons are already
// hidden by their visibility mask.)
TEST_F(ToolbarViewControllerTest, HidesControlButtonsForVerticalSidebar) {
  [top_view_controller_ setCanGoForward:YES];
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
  UIView* tools_menu =
      Button(top_view_controller_, kToolbarToolsMenuButtonIdentifier);
  ASSERT_TRUE(tools_menu);
  EXPECT_TRUE(IsShownIn(tools_menu, top_view_controller_.view));
  // With its other stack buttons hidden, the location bar takes the rest of
  // the toolbar even when its content prefers a narrower width.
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

// Tests that the toolbar doesn't keep the actions alive, so that tapping its
// tools menu button once the actions' owner released them doesn't reach the
// popup menu handler, which may be gone by then.
TEST_F(ToolbarViewControllerTest,
       ToolsMenuButtonStopsActingOnceActionsReleased) {
  id mock_popup_menu_handler = OCMProtocolMock(@protocol(PopupMenuCommands));
  __weak ToolbarButtonActions* weak_actions;
  ToolbarViewController* view_controller;
  @autoreleasepool {
    button_actions_ = [[ToolbarButtonActions alloc] init];
    button_actions_.popupMenuHandler = mock_popup_menu_handler;
    weak_actions = button_actions_;
    view_controller = CreateViewController(/*top_position=*/true);
    button_actions_ = nil;
  }
  ASSERT_FALSE(weak_actions);
  UIView* tools_menu =
      Button(view_controller, kToolbarToolsMenuButtonIdentifier);
  ASSERT_TRUE(tools_menu);

  OCMReject([mock_popup_menu_handler showToolsMenuPopup]);
  [base::apple::ObjCCastStrict<UIControl>(tools_menu)
      sendActionsForControlEvents:UIControlEventTouchUpInside];
  EXPECT_OCMOCK_VERIFY(mock_popup_menu_handler);
}

// Tests that while control buttons are hidden for the vertical sidebar,
// `kToolsMenuGuide` follows the toolbar with the omnibox, and the toolbar
// keeps the back/forward guides released until shown again.
TEST_F(ToolbarViewControllerTest, KeepsGuidesReleasedWhenOmniboxMoves) {
  NSArray<GuideName*>* control_button_guides =
      @[ kBackButtonGuide, kForwardButtonGuide ];
  AttachToWindow(kPortraitScreenSize,
                 @[ top_view_controller_.view, bottom_view_controller_.view ]);
  [top_view_controller_ setCanGoForward:YES];
  [bottom_view_controller_ setCanGoForward:YES];
  UIView* top_tools_menu =
      Button(top_view_controller_, kToolbarToolsMenuButtonIdentifier);
  ASSERT_TRUE(top_tools_menu);
  UIView* bottom_tools_menu =
      Button(bottom_view_controller_, kToolbarToolsMenuButtonIdentifier);
  ASSERT_TRUE(bottom_tools_menu);
  ASSERT_EQ(top_tools_menu,
            [layout_guide_center_ referencedViewUnderName:kToolsMenuGuide]);

  // The coordinator hides both toolbars' buttons, then the sidebar takes the
  // guides.
  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:YES];
  [bottom_view_controller_ setControlButtonsHiddenForVerticalSidebar:YES];
  for (GuideName* guide in control_button_guides) {
    EXPECT_FALSE([layout_guide_center_ referencedViewUnderName:guide])
        << guide.UTF8String;
  }
  // The tools menu stays in the toolbar with the omnibox, with its guide.
  EXPECT_EQ(top_tools_menu,
            [layout_guide_center_ referencedViewUnderName:kToolsMenuGuide]);
  UIView* sidebar_button = [[UIView alloc] init];
  for (GuideName* guide in control_button_guides) {
    [layout_guide_center_ referenceView:sidebar_button underName:guide];
  }

  // Moving the omnibox keeps control buttons hidden and moves `kToolsMenuGuide`
  // to the toolbar with the omnibox.
  for (bool top_has_omnibox : {false, true}) {
    [bottom_view_controller_ setHasOmnibox:!top_has_omnibox];
    [top_view_controller_ setHasOmnibox:top_has_omnibox];
    ExpectControlButtonsHidden(top_view_controller_);
    ExpectControlButtonsHidden(bottom_view_controller_);
    EXPECT_EQ(top_has_omnibox ? top_tools_menu : bottom_tools_menu,
              [layout_guide_center_ referencedViewUnderName:kToolsMenuGuide]);
    for (GuideName* guide in control_button_guides) {
      EXPECT_EQ(sidebar_button,
                [layout_guide_center_ referencedViewUnderName:guide])
          << guide.UTF8String;
    }
  }

  // In Regular x Regular, where back and forward are normally visible, the
  // toolbar still leaves their guides to the sidebar until shown again.
  top_view_controller_.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassRegular;
  top_view_controller_.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;
  [top_view_controller_ updateTraitsIfNeeded];
  for (GuideName* guide in control_button_guides) {
    EXPECT_EQ(sidebar_button,
              [layout_guide_center_ referencedViewUnderName:guide])
        << guide.UTF8String;
  }

  // Once the sidebar releases them, the toolbar with the omnibox takes them
  // back.
  for (GuideName* guide in control_button_guides) {
    [layout_guide_center_ referenceView:nil underName:guide];
  }
  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:NO];
  [bottom_view_controller_ setControlButtonsHiddenForVerticalSidebar:NO];
  EXPECT_EQ(Button(top_view_controller_, kToolbarBackButtonIdentifier),
            [layout_guide_center_ referencedViewUnderName:kBackButtonGuide]);
  EXPECT_EQ(Button(top_view_controller_, kToolbarForwardButtonIdentifier),
            [layout_guide_center_ referencedViewUnderName:kForwardButtonGuide]);
}

// Tests that in folded landscape (compact height), where the toolbar would
// show the share and reload buttons next to the omnibox, the toolbar keeps
// just the omnibox while the control buttons are hidden, also across loading
// state changes, and shows them again afterwards. The omnibox has no share
// button, so the toolbar keeps its own.
TEST_F(ToolbarViewControllerTest, HidesShareAndReloadForSidebarInLandscape) {
  AttachToWindow(kLandscapeScreenSize, @[ top_view_controller_.view ]);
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
  ExpectShownShareButtonOwnsGuide(share_buttons);

  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:YES];
  // Updating the loading UI keeps the buttons hidden.
  ShowPageAfterNTP();
  for (NSUInteger i = 0; i < buttons.count; ++i) {
    bool expected_shown = [share_buttons containsObject:buttons[i]] && shown[i];
    EXPECT_EQ(expected_shown, IsShownIn(buttons[i], top_view_controller_.view))
        << buttons[i].accessibilityIdentifier.UTF8String;
  }
  ExpectShownShareButtonOwnsGuide(share_buttons);

  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:NO];
  for (NSUInteger i = 0; i < buttons.count; ++i) {
    EXPECT_EQ(shown[i], IsShownIn(buttons[i], top_view_controller_.view))
        << buttons[i].accessibilityIdentifier.UTF8String;
  }
}

// Tests that in folded portrait, the toolbar keeps its leading share button,
// and the share guide, while the control buttons are hidden, as the omnibox has
// no share button.
TEST_F(ToolbarViewControllerTest, KeepsLeadingShareButtonForVerticalSidebar) {
  AttachToWindow(kPortraitScreenSize, @[ top_view_controller_.view ]);
  [top_view_controller_.view layoutIfNeeded];
  NSArray<UIView*>* share_buttons = ShareButtons();
  ExpectShownShareButtonOwnsGuide(share_buttons);

  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:YES];
  ExpectShownShareButtonOwnsGuide(share_buttons);

  [top_view_controller_ setControlButtonsHiddenForVerticalSidebar:NO];
  ExpectShownShareButtonOwnsGuide(share_buttons);
}

// Tests that the assistant button updates its active highlight view and
// accessibility label without setting `selected` or
// `UIAccessibilityTraitSelected` when Gemini is opened and closed.
TEST_F(ToolbarViewControllerTest, AssistantButtonHighlightAndAccessibility) {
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

  EXPECT_EQ(highlight_view.superview, button);
  EXPECT_EQ(highlight_view.bounds.size.width, kToolbarButtonSize);
  EXPECT_EQ(highlight_view.bounds.size.height, kToolbarButtonSize);
  EXPECT_EQ(highlight_view.layer.cornerRadius, kToolbarButtonSize / 2.0);
  EXPECT_TRUE(highlight_view.clipsToBounds);

  button.hasBlueDot = YES;
  [button layoutIfNeeded];
  EXPECT_NE(highlight_view.layer.mask, nil);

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
TEST_F(ToolbarViewControllerTest,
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

// Tests that resetting NTP scroll progress before the NTP becomes visible
// still hides the toolbar once `-setNTPVisible:YES` arrives.
TEST_F(ToolbarViewControllerTest,
       HidesToolbarWhenNTPScrollResetsBeforeVisible) {
  [top_view_controller_ setNTPVisible:YES isLoading:NO loadingProgress:0.0];
  [top_view_controller_ setNTPScrollProgress:1.0];
  ASSERT_FALSE(top_view_controller_.view.hidden);
  ASSERT_EQ(top_view_controller_.view.alpha, 1.0);

  // Leaving the NTP resets visibility, then returning sends scroll progress 0.0
  // before `-setNTPVisible:YES`.
  [top_view_controller_ setNTPVisible:NO isLoading:NO loadingProgress:0.0];
  [top_view_controller_ setNTPScrollProgress:0.0];
  [top_view_controller_ setNTPVisible:YES isLoading:NO loadingProgress:0.0];

  EXPECT_TRUE(top_view_controller_.view.hidden);
  EXPECT_EQ(top_view_controller_.view.alpha, 0.0);
}

// Tests that NTP scroll progress recorded while the NTP is not visible is
// applied when the NTP becomes visible.
TEST_F(ToolbarViewControllerTest,
       AppliesNTPScrollProgressRecordedBeforeVisible) {
  [bottom_view_controller_ setNTPScrollProgress:1.0];
  [bottom_view_controller_ setNTPVisible:YES isLoading:NO loadingProgress:0.0];
  EXPECT_FALSE(bottom_view_controller_.view.hidden);
  EXPECT_EQ(bottom_view_controller_.view.alpha, 1.0);

  // Leaving and re-entering the NTP reapplies partial scroll progress.
  [bottom_view_controller_ setNTPScrollProgress:0.5];
  [bottom_view_controller_ setNTPVisible:NO isLoading:NO loadingProgress:0.0];
  EXPECT_EQ(bottom_view_controller_.view.alpha, 1.0);
  [bottom_view_controller_ setNTPVisible:YES isLoading:NO loadingProgress:0.0];
  EXPECT_FALSE(bottom_view_controller_.view.hidden);
  EXPECT_EQ(bottom_view_controller_.view.alpha, 0.5);
}

// Tests that scrolling to progress 1.0 unhides a toolbar that was hidden with
// alpha 1.0 after a compact size-class transition on the NTP.
TEST_F(ToolbarViewControllerTest,
       UnhidesToolbarWhenNTPScrollsAfterSizeClassChange) {
  [top_view_controller_ setNTPVisible:YES isLoading:NO loadingProgress:0.0];
  [top_view_controller_ setNTPScrollProgress:0.0];
  top_view_controller_.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassRegular;
  [top_view_controller_ updateTraitsIfNeeded];
  top_view_controller_.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassCompact;
  [top_view_controller_ updateTraitsIfNeeded];
  ASSERT_TRUE(top_view_controller_.view.hidden);
  ASSERT_EQ(top_view_controller_.view.alpha, 1.0);

  [top_view_controller_ setNTPScrollProgress:1.0];
  EXPECT_FALSE(top_view_controller_.view.hidden);
  EXPECT_EQ(top_view_controller_.view.alpha, 1.0);
}

// Tests that an incognito toolbar stays visible on the NTP regardless of scroll
// progress.
TEST_F(ToolbarViewControllerTest, IncognitoToolbarStaysVisibleOnNTP) {
  ToolbarViewController* incognito_view_controller =
      CreateViewController(/*top_position=*/true, /*incognito=*/true);
  [incognito_view_controller setHasOmnibox:YES];

  [incognito_view_controller setNTPVisible:YES
                                 isLoading:NO
                           loadingProgress:0.0];
  [incognito_view_controller setNTPScrollProgress:0.0];

  EXPECT_FALSE(incognito_view_controller.view.hidden);
  EXPECT_EQ(incognito_view_controller.view.alpha, 1.0);
}

// Tests that the promo banner keeps its minimum height at a small text size,
// and grows at an accessibility text size so that the two lines of its text
// fit, telling the toolbar height delegate and the mutator about it.
TEST_F(ToolbarViewControllerTest, BannerPromoFitsTextWithDynamicType) {
  id height_delegate = OCMProtocolMock(@protocol(ToolbarHeightDelegate));
  id mutator = OCMProtocolMock(@protocol(ToolbarMutator));
  top_view_controller_.toolbarHeightDelegate = height_delegate;
  top_view_controller_.mutator = mutator;
  UIView* view = top_view_controller_.view;
  UIWindow* window = AttachToWindow(kPortraitScreenSize, @[ view ]);
  AddSameConstraintsToSides(
      view, window,
      LayoutSides::kLeading | LayoutSides::kTrailing | LayoutSides::kTop);
  top_view_controller_.traitOverrides.preferredContentSizeCategory =
      UIContentSizeCategoryExtraSmall;
  [top_view_controller_ updateTraitsIfNeeded];
  [top_view_controller_ showBannerPromo];
  [window layoutIfNeeded];
  EXPECT_EQ(kToolbarPromoBannerHeight, top_view_controller_.bannerPromoHeight);

  OCMExpect([height_delegate toolbarsHeightChanged]);
  OCMExpect([mutator bannerPromoHeightDidChange]);
  top_view_controller_.traitOverrides.preferredContentSizeCategory =
      UIContentSizeCategoryAccessibilityExtraExtraExtraLarge;
  [top_view_controller_ updateTraitsIfNeeded];
  [window layoutIfNeeded];
  EXPECT_OCMOCK_VERIFY(height_delegate);
  EXPECT_OCMOCK_VERIFY(mutator);
  EXPECT_GT(top_view_controller_.bannerPromoHeight, kToolbarPromoBannerHeight);

  UILabel* text = chrome_test_util::FindLabelWithText(
      view, l10n_util::GetNSString(IDS_IOS_DEFAULT_BROWSER_BANNER_PROMO_TEXT));
  ASSERT_NE(text, nil);
  CGFloat text_height =
      [text sizeThatFits:CGSizeMake(CGRectGetWidth(text.bounds), CGFLOAT_MAX)]
          .height;
  EXPECT_GE(CGRectGetHeight(text.superview.bounds), text_height);
  EXPECT_GE(CGRectGetHeight(text.bounds), text_height);
}

// Tests that changing the preferred content size category while the promo
// banner is hidden updates `bannerPromoHeight` without notifying delegates, and
// that changing between two categories capped to the same height while visible
// also skips notifications.
TEST_F(ToolbarViewControllerTest,
       BannerPromoSkipsNotificationWhenHiddenOrHeightUnchanged) {
  id height_delegate = OCMProtocolMock(@protocol(ToolbarHeightDelegate));
  id mutator = OCMProtocolMock(@protocol(ToolbarMutator));
  top_view_controller_.toolbarHeightDelegate = height_delegate;
  top_view_controller_.mutator = mutator;

  top_view_controller_.traitOverrides.preferredContentSizeCategory =
      UIContentSizeCategoryExtraSmall;
  [top_view_controller_ updateTraitsIfNeeded];
  EXPECT_EQ(kToolbarPromoBannerHeight, top_view_controller_.bannerPromoHeight);

  OCMReject([height_delegate toolbarsHeightChanged]);
  OCMReject([mutator bannerPromoHeightDidChange]);
  top_view_controller_.traitOverrides.preferredContentSizeCategory =
      UIContentSizeCategoryExtraExtraExtraLarge;
  [top_view_controller_ updateTraitsIfNeeded];
  const CGFloat capped_height = top_view_controller_.bannerPromoHeight;
  EXPECT_GT(capped_height, kToolbarPromoBannerHeight);
  EXPECT_OCMOCK_VERIFY(height_delegate);
  EXPECT_OCMOCK_VERIFY(mutator);

  // Showing the banner notifies the height delegate, so reset the mocks before
  // checking the capped-category change.
  height_delegate = OCMProtocolMock(@protocol(ToolbarHeightDelegate));
  mutator = OCMProtocolMock(@protocol(ToolbarMutator));
  top_view_controller_.toolbarHeightDelegate = height_delegate;
  top_view_controller_.mutator = mutator;
  AttachToWindow(kPortraitScreenSize, @[ top_view_controller_.view ]);
  [top_view_controller_ showBannerPromo];

  OCMReject([height_delegate toolbarsHeightChanged]);
  OCMReject([mutator bannerPromoHeightDidChange]);
  top_view_controller_.traitOverrides.preferredContentSizeCategory =
      UIContentSizeCategoryAccessibilityExtraExtraExtraLarge;
  [top_view_controller_ updateTraitsIfNeeded];
  EXPECT_EQ(capped_height, top_view_controller_.bannerPromoHeight);
  EXPECT_OCMOCK_VERIFY(height_delegate);
  EXPECT_OCMOCK_VERIFY(mutator);
}
