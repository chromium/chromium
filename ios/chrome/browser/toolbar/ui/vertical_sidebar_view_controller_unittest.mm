// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/ui/vertical_sidebar_view_controller.h"

#import "base/apple/foundation_util.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_button_style.h"
#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_view.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/disabled_buttons_tap_gesture_recognizer.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_actions.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_factory.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_visibility.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_tab_grid_badge_button.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_buttons_mutator.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Size of the system vertical bar column on the iPhone Duo cover display in
// landscape.
constexpr CGFloat kColumnWidth = 84;
constexpr CGFloat kLandscapeColumnHeight = 466;

}  // namespace

// Fixture for testing `VerticalSidebarViewController`.
class VerticalSidebarViewControllerTest : public PlatformTest {
 protected:
  VerticalSidebarViewControllerTest() {
    mutator_ = OCMProtocolMock(@protocol(ToolbarButtonsMutator));
    actions_ = [[ToolbarButtonActions alloc] init];
    actions_.mutator = mutator_;
    layout_guide_center_ = [[LayoutGuideCenter alloc] init];
    // As MainToolbarCoordinator does, the sidebar gets its own factory, making
    // buttons with the system vertical bar's symbol size.
    ToolbarButtonFactory* factory = [[ToolbarButtonFactory alloc]
        initWithIncognito:NO
          symbolPointSize:kVerticalSidebarSymbolPointSize];
    view_controller_ = [[VerticalSidebarViewController alloc]
        initWithButtonFactory:factory
                      actions:actions_
            layoutGuideCenter:layout_guide_center_];
  }

  ~VerticalSidebarViewControllerTest() override {
    window_.hidden = YES;
    window_.rootViewController = nil;
  }

  // Shows the sidebar in a window with compact width and height (iPhone Duo
  // folded in landscape), where the toolbar hides most of its buttons.
  void ShowInCompactHeightWindow() {
    window_ = [[UIWindow alloc]
        initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
    window_.traitOverrides.horizontalSizeClass =
        UIUserInterfaceSizeClassCompact;
    window_.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassCompact;
    window_.rootViewController = view_controller_;
    window_.hidden = NO;
    view_controller_.view.frame =
        CGRectMake(0, 0, kColumnWidth, kLandscapeColumnHeight);
    [window_ layoutIfNeeded];
  }

  // Returns the sidebar's button with `identifier`.
  ToolbarButton* Button(NSString* identifier) {
    return chrome_test_util::FindViewById<ToolbarButton>(view_controller_.view,
                                                         identifier);
  }

  // Creates a visible standalone back button from a default toolbar factory and
  // adds it to `window_` so its image loads.
  ToolbarButton* AddStandaloneToolbarBackButton() {
    ToolbarButton* button =
        [[[ToolbarButtonFactory alloc] initWithIncognito:NO] makeBackButton];
    button.hidden = NO;
    button.visibilityMask = ToolbarButtonVisibility::kAlways;
    [window_ addSubview:button];
    return button;
  }

  // Returns the sidebar's recognizer of taps on disabled navigation buttons, or
  // nil if it has none.
  DisabledButtonsTapGestureRecognizer* DisabledNavigationTapRecognizer() {
    for (UIGestureRecognizer* recognizer in view_controller_.view
             .gestureRecognizers) {
      if (DisabledButtonsTapGestureRecognizer* disabled_buttons_recognizer =
              base::apple::ObjCCast<DisabledButtonsTapGestureRecognizer>(
                  recognizer)) {
        return disabled_buttons_recognizer;
      }
    }
    return nil;
  }

  // Sets a dark content background color, then verifies that applying
  // `fallback_color` resets `overrideUserInterfaceStyle` back to
  // `UIUserInterfaceStyleUnspecified`.
  void ExpectResetsToUnspecified(UIColor* fallback_color) {
    UIColor* dark_color = [UIColor colorWithRed:0.1 green:0.1 blue:0.2 alpha:1];
    [view_controller_ setContentBackgroundColor:dark_color];
    ASSERT_EQ(UIUserInterfaceStyleDark,
              view_controller_.overrideUserInterfaceStyle);
    [view_controller_ setContentBackgroundColor:fallback_color];
    EXPECT_EQ(UIUserInterfaceStyleUnspecified,
              view_controller_.overrideUserInterfaceStyle);
  }

  id mutator_;
  ToolbarButtonActions* actions_;
  LayoutGuideCenter* layout_guide_center_;
  VerticalSidebarViewController* view_controller_;
  UIWindow* window_;
};

// Tests that the sidebar shows its four buttons, visible whatever the size
// class, but not the tools menu, which stays in the toolbar.
TEST_F(VerticalSidebarViewControllerTest, ShowsButtons) {
  ShowInCompactHeightWindow();
  EXPECT_NSEQ(kVerticalSidebarIdentifier,
              view_controller_.view.accessibilityIdentifier);
  for (NSString* identifier in @[
         kToolbarBackButtonIdentifier, kToolbarForwardButtonIdentifier,
         kToolbarOpenNewTabButtonIdentifier, kToolbarTabGridButtonIdentifier
       ]) {
    ToolbarButton* button = Button(identifier);
    ASSERT_TRUE(button) << identifier.UTF8String;
    EXPECT_FALSE(button.hidden) << identifier.UTF8String;
  }
  EXPECT_FALSE(Button(kToolbarToolsMenuButtonIdentifier));
}

// Tests that the consumer updates go to the sidebar's buttons.
TEST_F(VerticalSidebarViewControllerTest, AppliesConsumerUpdates) {
  [view_controller_ loadViewIfNeeded];
  ToolbarButton* back = Button(kToolbarBackButtonIdentifier);
  ToolbarButton* forward = Button(kToolbarForwardButtonIdentifier);
  ToolbarButton* new_tab = Button(kToolbarOpenNewTabButtonIdentifier);
  ToolbarTabGridBadgeButton* tab_grid =
      base::apple::ObjCCastStrict<ToolbarTabGridBadgeButton>(
          Button(kToolbarTabGridButtonIdentifier));
  UIMenu* back_menu = [UIMenu menuWithChildren:@[]];
  UIMenu* new_tab_menu = [UIMenu menuWithChildren:@[]];

  // Buttons start enabled, so the back button is disabled first to check that
  // `-setCanGoBack:` changes its state both ways.
  [view_controller_ setCanGoBack:NO];
  EXPECT_FALSE(back.enabled);

  [view_controller_ setCanGoBack:YES];
  [view_controller_ setCanGoForward:NO];
  [view_controller_ setNewTabEnabled:NO];
  [view_controller_ updateTabCount:4];
  [view_controller_ setInTabGroup:YES];
  [view_controller_ setMenu:back_menu forButtonType:ToolbarButtonTypeBack];
  [view_controller_ setMenu:new_tab_menu forButtonType:ToolbarButtonTypeNewTab];

  EXPECT_TRUE(back.enabled);
  EXPECT_FALSE(forward.enabled);
  // A disabled forward button is still shown.
  EXPECT_FALSE(forward.hidden);
  EXPECT_FALSE(new_tab.enabled);
  EXPECT_EQ(4u, tab_grid.tabCount);
  EXPECT_TRUE(tab_grid.inTabGroup);
  // Buttons keep copies of their menus.
  EXPECT_NSEQ(back_menu.identifier, back.menu.identifier);
  EXPECT_NSEQ(new_tab_menu.identifier, new_tab.menu.identifier);
}

// Tests that the buttons' taps go through the actions, which have the mutator
// record their metrics.
TEST_F(VerticalSidebarViewControllerTest, TapsGoThroughActions) {
  [view_controller_ loadViewIfNeeded];

  OCMExpect([mutator_ recordUserActionsForButtonTapped:ToolbarButtonTypeBack]);
  OCMExpect([mutator_ goBack]);
  [Button(kToolbarBackButtonIdentifier)
      sendActionsForControlEvents:UIControlEventTouchUpInside];
  EXPECT_OCMOCK_VERIFY(mutator_);

  OCMExpect(
      [mutator_ recordUserActionsForButtonTapped:ToolbarButtonTypeNewTab]);
  OCMExpect([mutator_ openNewTabFromPoint:CGPointZero]).ignoringNonObjectArgs();
  [Button(kToolbarOpenNewTabButtonIdentifier)
      sendActionsForControlEvents:UIControlEventTouchUpInside];
  EXPECT_OCMOCK_VERIFY(mutator_);
}

// Tests that the sidebar doesn't keep the actions alive, so that its buttons
// stop acting once the actions' owner releases them.
TEST_F(VerticalSidebarViewControllerTest,
       ButtonsStopActingOnceActionsReleased) {
  __weak ToolbarButtonActions* weak_actions = actions_;
  @autoreleasepool {
    [view_controller_ loadViewIfNeeded];
    actions_ = nil;
  }
  ASSERT_FALSE(weak_actions);

  OCMReject([mutator_ recordUserActionsForButtonTapped:ToolbarButtonTypeBack]);
  OCMReject([mutator_ goBack]);
  [Button(kToolbarBackButtonIdentifier)
      sendActionsForControlEvents:UIControlEventTouchUpInside];
  EXPECT_OCMOCK_VERIFY(mutator_);
}

// Tests that the buttons own the named layout guides while the sidebar is
// active, and release only the ones they own once it isn't.
TEST_F(VerticalSidebarViewControllerTest, ActiveSidebarOwnsGuides) {
  view_controller_.active = YES;
  EXPECT_EQ(Button(kToolbarBackButtonIdentifier),
            [layout_guide_center_ referencedViewUnderName:kBackButtonGuide]);
  EXPECT_EQ(Button(kToolbarForwardButtonIdentifier),
            [layout_guide_center_ referencedViewUnderName:kForwardButtonGuide]);
  EXPECT_EQ(Button(kToolbarTabGridButtonIdentifier),
            [layout_guide_center_ referencedViewUnderName:kTabSwitcherGuide]);
  // The tools menu stays in the toolbar, which keeps its guide.
  EXPECT_FALSE([layout_guide_center_ referencedViewUnderName:kToolsMenuGuide]);

  // Another view took a guide meanwhile.
  UIView* other_view = [[UIView alloc] init];
  [layout_guide_center_ referenceView:other_view underName:kTabSwitcherGuide];

  view_controller_.active = NO;
  EXPECT_FALSE([layout_guide_center_ referencedViewUnderName:kBackButtonGuide]);
  EXPECT_FALSE(
      [layout_guide_center_ referencedViewUnderName:kForwardButtonGuide]);
  EXPECT_EQ(other_view,
            [layout_guide_center_ referencedViewUnderName:kTabSwitcherGuide]);
}

// Tests that, as in the toolbar, the sidebar recognizes taps on its disabled
// navigation buttons only while the active tab is actor-controlled.
TEST_F(VerticalSidebarViewControllerTest, DisabledNavigationTapsWhileActor) {
  base::test::ScopedFeatureList feature_list(kActorTools);
  [view_controller_ loadViewIfNeeded];
  DisabledButtonsTapGestureRecognizer* recognizer =
      DisabledNavigationTapRecognizer();
  ASSERT_TRUE(recognizer);
  EXPECT_FALSE(recognizer.enabled);

  [view_controller_ setActorControlled:YES];
  EXPECT_TRUE(recognizer.enabled);

  [view_controller_ setActorControlled:NO];
  EXPECT_FALSE(recognizer.enabled);
}

// Tests that, while the active tab is actor-controlled, the sidebar recognizes
// taps anywhere in a disabled navigation button's cell, which takes the
// button's touches, not only inside the button's bounds.
TEST_F(VerticalSidebarViewControllerTest,
       DisabledNavigationTapsInButtonCellMargin) {
  base::test::ScopedFeatureList feature_list(kActorTools);
  ShowInCompactHeightWindow();
  [view_controller_ setCanGoBack:NO];
  [view_controller_ setActorControlled:YES];
  DisabledButtonsTapGestureRecognizer* recognizer =
      DisabledNavigationTapRecognizer();
  ASSERT_TRUE(recognizer);

  // Just outside the back button, on the pill's side of its cell.
  UIView* sidebar_view = view_controller_.view;
  ToolbarButton* back = Button(kToolbarBackButtonIdentifier);
  const CGRect back_frame = [back convertRect:back.bounds toView:sidebar_view];
  const CGPoint cell_margin =
      CGPointMake(CGRectGetMinX(back_frame) - 2, CGRectGetMidY(back_frame));
  ASSERT_FALSE(CGRectContainsPoint(back_frame, cell_margin));

  id<UIGestureRecognizerDelegate> delegate = recognizer.delegate;
  UIView* hit_view = [sidebar_view hitTest:cell_margin withEvent:nil];
  id mock_touch = OCMClassMock([UITouch class]);
  OCMStub([mock_touch view]).andReturn(hit_view);
  [[[mock_touch stub] andReturnValue:OCMOCK_VALUE(cell_margin)]
      locationInView:sidebar_view];
  EXPECT_TRUE([delegate gestureRecognizer:recognizer
                       shouldReceiveTouch:mock_touch]);

  id partial_recognizer = OCMPartialMock(recognizer);
  [[[partial_recognizer stub] andReturnValue:OCMOCK_VALUE(cell_margin)]
      locationInView:[OCMArg any]];
  EXPECT_TRUE([delegate gestureRecognizerShouldBegin:recognizer]);
  [partial_recognizer stopMocking];
}

// Tests that without the actor, the sidebar has no recognizer of taps on its
// disabled navigation buttons, and ignores the actor control state.
TEST_F(VerticalSidebarViewControllerTest,
       NoDisabledNavigationTapsWithoutActor) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kActorTools);
  [view_controller_ loadViewIfNeeded];
  EXPECT_FALSE(DisabledNavigationTapRecognizer());

  [view_controller_ setActorControlled:YES];
  EXPECT_FALSE(DisabledNavigationTapRecognizer());
}

// Tests that with `kGlassToolbar` disabled, the sidebar's buttons have the
// sidebar's symbol colors, size and tab count font instead of the toolbar's,
// while other toolbar buttons keep the toolbar's colors.
TEST_F(VerticalSidebarViewControllerTest, ButtonsHaveSidebarSymbolStyle) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kGlassToolbar);
  ShowInCompactHeightWindow();
  ToolbarButton* back = Button(kToolbarBackButtonIdentifier);
  ASSERT_TRUE(back);
  [view_controller_ setCanGoBack:YES];
  EXPECT_TRUE(chrome_test_util::IsSameDynamicColor(
      back.tintColor, VerticalSidebarSymbolColor()));
  [view_controller_ setCanGoBack:NO];
  EXPECT_TRUE(chrome_test_util::IsSameDynamicColor(
      back.tintColor, VerticalSidebarDisabledSymbolColor()));

  // A toolbar button, not set up by the sidebar, shown in the same window.
  ToolbarButton* toolbar_back = AddStandaloneToolbarBackButton();
  EXPECT_TRUE(chrome_test_util::IsSameDynamicColor(
      toolbar_back.tintColor, [UIColor colorNamed:kToolbarButtonColor]));
  ASSERT_TRUE(back.currentImage);
  EXPECT_TRUE(CGSizeEqualToSize(
      SymbolWithPointSize(SymbolBack, kVerticalSidebarSymbolPointSize).size,
      back.currentImage.size));

  // The tab count, in the sidebar's font and symbol color.
  [view_controller_ updateTabCount:3];
  UILabel* tab_count = chrome_test_util::FindViewByClass<UILabel>(
      Button(kToolbarTabGridButtonIdentifier));
  ASSERT_TRUE(tab_count);
  EXPECT_NSEQ(@"3", tab_count.text);
  ASSERT_GT(tab_count.attributedText.length, 0u);
  UIFont* font = [tab_count.attributedText attribute:NSFontAttributeName
                                             atIndex:0
                                      effectiveRange:nullptr];
  EXPECT_EQ(kVerticalSidebarTabCountFontSize, font.pointSize);
  EXPECT_TRUE(chrome_test_util::IsSameDynamicColor(
      tab_count.textColor, VerticalSidebarSymbolColor()));
}

// Tests that with `kGlassToolbar` enabled, the sidebar still applies its symbol
// colors, size, and 14pt tab count font, and bounds/fits the tab count label so
// multi-digit counts don't overflow the badge square.
TEST_F(VerticalSidebarViewControllerTest,
       ButtonsHaveSidebarSymbolStyleWithGlassToolbar) {
  base::test::ScopedFeatureList feature_list(kGlassToolbar);
  ShowInCompactHeightWindow();
  ToolbarButton* back = Button(kToolbarBackButtonIdentifier);
  ASSERT_TRUE(back);
  [view_controller_ setCanGoBack:YES];
  EXPECT_TRUE(chrome_test_util::IsSameDynamicColor(
      back.tintColor, VerticalSidebarSymbolColor()));
  [view_controller_ setCanGoBack:NO];
  EXPECT_TRUE(chrome_test_util::IsSameDynamicColor(
      back.tintColor, VerticalSidebarDisabledSymbolColor()));
  UIImage* back_image = back.currentImage;
  ASSERT_TRUE(back_image);
  EXPECT_TRUE(CGSizeEqualToSize(
      SymbolWithPointSize(SymbolBack, kVerticalSidebarSymbolPointSize).size,
      back_image.size));

  [view_controller_ updateTabCount:12];
  [window_ layoutIfNeeded];
  UILabel* tab_count = chrome_test_util::FindViewByClass<UILabel>(
      Button(kToolbarTabGridButtonIdentifier));
  ASSERT_TRUE(tab_count);
  EXPECT_NSEQ(@"12", tab_count.text);
  NSAttributedString* attributed_text = tab_count.attributedText;
  ASSERT_EQ(2u, attributed_text.length);
  UIFont* font = [attributed_text attribute:NSFontAttributeName
                                    atIndex:0
                             effectiveRange:nullptr];
  EXPECT_EQ(kVerticalSidebarTabCountFontSize, font.pointSize);
  EXPECT_TRUE(chrome_test_util::IsSameDynamicColor(
      tab_count.textColor, VerticalSidebarSymbolColor()));
  EXPECT_TRUE(tab_count.adjustsFontSizeToFitWidth);
  EXPECT_EQ(NSTextAlignmentCenter, tab_count.textAlignment);
  EXPECT_EQ(UIBaselineAdjustmentAlignCenters, tab_count.baselineAdjustment);
  EXPECT_TRUE(CGSizeEqualToSize(CGSizeMake(14, 14), tab_count.bounds.size));
}

// Tests that the sidebar's buttons don't fade while pressed, as the sidebar's
// interactive glass pills show the press feedback, while other toolbar buttons
// still do.
TEST_F(VerticalSidebarViewControllerTest, ButtonsLeavePressFeedbackToSidebar) {
  [view_controller_ setAssistantButtonVisible:YES enabled:YES invoked:NO];
  ShowInCompactHeightWindow();
  // `-imageForState:UIControlStateHighlighted` falls back to the normal image
  // when unset, so swap in a sentinel normal image to distinguish an explicit
  // highlighted image from the fallback.
  UIImage* sentinel = [[UIImage alloc] init];
  for (NSString* identifier in @[
         kToolbarBackButtonIdentifier, kToolbarForwardButtonIdentifier,
         kToolbarAssistantButtonIdentifier, kToolbarOpenNewTabButtonIdentifier
       ]) {
    ToolbarButton* button = Button(identifier);
    ASSERT_TRUE(button) << identifier.UTF8String;
    EXPECT_TRUE(button.pressFeedbackDisabled) << identifier.UTF8String;
    EXPECT_NSEQ(@[], button.highlightableViews) << identifier.UTF8String;
    UIImage* normal_image = [button imageForState:UIControlStateNormal];
    ASSERT_TRUE(normal_image) << identifier.UTF8String;
    [button setImage:sentinel forState:UIControlStateNormal];
    EXPECT_EQ(normal_image, [button imageForState:UIControlStateHighlighted])
        << identifier.UTF8String;
  }
  ToolbarButton* tab_grid = Button(kToolbarTabGridButtonIdentifier);
  ASSERT_TRUE(tab_grid);
  EXPECT_TRUE(tab_grid.pressFeedbackDisabled);
  EXPECT_NSEQ(@[], tab_grid.highlightableViews);

  ToolbarButton* toolbar_back = AddStandaloneToolbarBackButton();
  EXPECT_FALSE(toolbar_back.pressFeedbackDisabled);
  EXPECT_EQ(1u, toolbar_back.highlightableViews.count);
  ASSERT_TRUE([toolbar_back imageForState:UIControlStateNormal]);
  [toolbar_back setImage:sentinel forState:UIControlStateNormal];
  EXPECT_EQ(sentinel, [toolbar_back imageForState:UIControlStateHighlighted]);
}

// Tests that the buttons keep no shadow, the pills being their background, even
// in the non-glass design after a style change.
TEST_F(VerticalSidebarViewControllerTest, ButtonsHaveNoShadowAfterStyleChange) {
  [view_controller_ setAssistantButtonVisible:YES enabled:YES invoked:NO];
  ShowInCompactHeightWindow();
  for (NSString* identifier in @[
         kToolbarBackButtonIdentifier, kToolbarForwardButtonIdentifier,
         kToolbarAssistantButtonIdentifier, kToolbarOpenNewTabButtonIdentifier,
         kToolbarTabGridButtonIdentifier
       ]) {
    ToolbarButton* button = Button(identifier);
    ASSERT_TRUE(button) << identifier.UTF8String;
    // The buttons only re-apply their shadow from their style change callback.
    // A style change on the window doesn't reliably reach them synchronously,
    // so the style is changed on each button itself.
    button.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
    [button updateTraitsIfNeeded];
    button.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    [button updateTraitsIfNeeded];
    EXPECT_EQ(UIUserInterfaceStyleDark,
              button.traitCollection.userInterfaceStyle)
        << identifier.UTF8String;
    EXPECT_EQ(0, button.layer.shadowOpacity) << identifier.UTF8String;
  }
}

// Tests that the assistant button is only in the sidebar while it's visible,
// above the new tab button in the same pill, and that it leaves no gap when
// it isn't.
TEST_F(VerticalSidebarViewControllerTest, ShowsAssistantButtonWhileVisible) {
  ShowInCompactHeightWindow();
  ToolbarButton* new_tab = Button(kToolbarOpenNewTabButtonIdentifier);
  ASSERT_TRUE(new_tab);
  const CGRect new_tab_frame = [new_tab convertRect:new_tab.bounds
                                             toView:view_controller_.view];
  EXPECT_FALSE(Button(kToolbarAssistantButtonIdentifier));

  [view_controller_ setAssistantButtonVisible:YES enabled:NO invoked:NO];
  [window_ layoutIfNeeded];
  ToolbarButton* assistant = Button(kToolbarAssistantButtonIdentifier);
  ASSERT_TRUE(assistant);
  EXPECT_FALSE(assistant.hidden);
  EXPECT_FALSE(assistant.enabled);
  EXPECT_FALSE(assistant.showsActiveHighlight);
  EXPECT_NSEQ(assistant.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GEMINI));
  EXPECT_LT(CGRectGetMaxY([assistant convertRect:assistant.bounds
                                          toView:view_controller_.view]),
            CGRectGetMinY([new_tab convertRect:new_tab.bounds
                                        toView:view_controller_.view]));

  [view_controller_ setAssistantButtonVisible:YES enabled:YES invoked:YES];
  EXPECT_TRUE(assistant.enabled);
  EXPECT_TRUE(assistant.showsActiveHighlight);
  EXPECT_NSEQ(assistant.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_CLOSE_GEMINI));

  [view_controller_ setAssistantButtonVisible:NO enabled:NO invoked:NO];
  [window_ layoutIfNeeded];
  EXPECT_FALSE(assistant.showsActiveHighlight);
  EXPECT_NSEQ(assistant.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GEMINI));
  EXPECT_FALSE(Button(kToolbarAssistantButtonIdentifier));
  EXPECT_TRUE(CGRectEqualToRect(new_tab_frame,
                                [new_tab convertRect:new_tab.bounds
                                              toView:view_controller_.view]));
}

// Tests that the assistant button state set before the view is loaded applies
// once it is.
TEST_F(VerticalSidebarViewControllerTest, AppliesAssistantButtonStateOnLoad) {
  [view_controller_ setAssistantButtonVisible:YES enabled:NO invoked:YES];
  [view_controller_ loadViewIfNeeded];
  ToolbarButton* assistant = Button(kToolbarAssistantButtonIdentifier);
  ASSERT_TRUE(assistant);
  EXPECT_FALSE(assistant.enabled);
  EXPECT_TRUE(assistant.showsActiveHighlight);
  EXPECT_NSEQ(assistant.accessibilityLabel,
              l10n_util::GetNSString(IDS_IOS_APP_BAR_CLOSE_GEMINI));
}

// Tests that the assistant button's taps go through the actions.
TEST_F(VerticalSidebarViewControllerTest,
       AssistantButtonTapGoesThroughActions) {
  [view_controller_ setAssistantButtonVisible:YES enabled:YES invoked:NO];
  [view_controller_ loadViewIfNeeded];

  OCMExpect(
      [mutator_ recordUserActionsForButtonTapped:ToolbarButtonTypeAssistant]);
  OCMExpect([mutator_ assistantButtonTapped]);
  [Button(kToolbarAssistantButtonIdentifier)
      sendActionsForControlEvents:UIControlEventTouchUpInside];
  EXPECT_OCMOCK_VERIFY(mutator_);
}

// Tests that the assistant button owns its guide only while the sidebar is
// active and the button is shown, and releases it only if it owns it.
TEST_F(VerticalSidebarViewControllerTest, AssistantButtonOwnsGuideWhileShown) {
  view_controller_.active = YES;
  EXPECT_FALSE([layout_guide_center_
      referencedViewUnderName:kAppBarAssistantButtonGuide]);

  [view_controller_ setAssistantButtonVisible:YES enabled:YES invoked:NO];
  ToolbarButton* assistant = Button(kToolbarAssistantButtonIdentifier);
  ASSERT_TRUE(assistant);
  EXPECT_EQ(assistant,
            [layout_guide_center_
                referencedViewUnderName:kAppBarAssistantButtonGuide]);

  [view_controller_ setAssistantButtonVisible:NO enabled:NO invoked:NO];
  EXPECT_FALSE([layout_guide_center_
      referencedViewUnderName:kAppBarAssistantButtonGuide]);

  [view_controller_ setAssistantButtonVisible:YES enabled:YES invoked:NO];
  EXPECT_EQ(assistant,
            [layout_guide_center_
                referencedViewUnderName:kAppBarAssistantButtonGuide]);

  // Another view took the guide meanwhile.
  UIView* other_view = [[UIView alloc] init];
  [layout_guide_center_ referenceView:other_view
                            underName:kAppBarAssistantButtonGuide];
  view_controller_.active = NO;
  EXPECT_EQ(other_view,
            [layout_guide_center_
                referencedViewUnderName:kAppBarAssistantButtonGuide]);
}

// Tests that with `kDuoVerticalSidebarPageColor`, the column is clear, hides
// its separator, only takes touches on its pills, and updates its style from
// the content's background color: dark on a dark color, light on a light one,
// and the inherited style on a color that adapts to the style.
TEST_F(VerticalSidebarViewControllerTest, StyleFollowsContentBackgroundColor) {
  base::test::ScopedFeatureList feature_list(kDuoVerticalSidebarPageColor);
  ShowInCompactHeightWindow();
  VerticalSidebarView* sidebar =
      base::apple::ObjCCastStrict<VerticalSidebarView>(view_controller_.view);
  EXPECT_NSEQ(UIColor.clearColor, sidebar.backgroundColor);
  EXPECT_TRUE(sidebar.separatorHidden);
  EXPECT_EQ(VerticalSidebarTouchMode::kPillsOnly, sidebar.touchMode);

  UIColor* dark_color = [UIColor colorWithRed:0.1 green:0.1 blue:0.2 alpha:1];
  UIColor* light_color = [UIColor colorWithRed:0.91 green:0.96 blue:1 alpha:1];
  [view_controller_ setContentBackgroundColor:dark_color];
  EXPECT_NSEQ(UIColor.clearColor, sidebar.backgroundColor);
  EXPECT_EQ(UIUserInterfaceStyleDark,
            view_controller_.overrideUserInterfaceStyle);

  [view_controller_ setContentBackgroundColor:light_color];
  EXPECT_EQ(UIUserInterfaceStyleLight,
            view_controller_.overrideUserInterfaceStyle);

  // Wide-gamut Display P3 colors return extended sRGB components outside
  // [0, 1] and must be clamped cleanly rather than overflowing.
  [view_controller_
      setContentBackgroundColor:[UIColor colorWithDisplayP3Red:0
                                                         green:1
                                                          blue:0
                                                         alpha:1]];
  EXPECT_EQ(UIUserInterfaceStyleLight,
            view_controller_.overrideUserInterfaceStyle);
  [view_controller_
      setContentBackgroundColor:[UIColor colorWithDisplayP3Red:0.05
                                                         green:0
                                                          blue:0.1
                                                         alpha:1]];
  EXPECT_EQ(UIUserInterfaceStyleDark,
            view_controller_.overrideUserInterfaceStyle);

  // Non-opaque, nil, non-RGB, and dynamic colors reset the override back to
  // `UIUserInterfaceStyleUnspecified` so the sidebar inherits the ancestor
  // style.
  ExpectResetsToUnspecified(UIColor.clearColor);
  ExpectResetsToUnspecified([UIColor colorWithRed:0 green:0 blue:0 alpha:0.5]);
  ExpectResetsToUnspecified(nil);
  UIImage* pattern_image =
      [[[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(1, 1)]
          imageWithActions:^(UIGraphicsImageRendererContext* context) {
            [dark_color setFill];
            UIRectFill(CGRectMake(0, 0, 1, 1));
          }];
  ExpectResetsToUnspecified([UIColor colorWithPatternImage:pattern_image]);

  // Reset from a light override while the window is dark to verify inheritance.
  window_.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  [window_ updateTraitsIfNeeded];
  [view_controller_ setContentBackgroundColor:light_color];
  ASSERT_EQ(UIUserInterfaceStyleLight,
            view_controller_.overrideUserInterfaceStyle);
  [view_controller_
      setContentBackgroundColor:[UIColor colorNamed:kBackgroundColor]];
  EXPECT_EQ(UIUserInterfaceStyleUnspecified,
            view_controller_.overrideUserInterfaceStyle);
  [view_controller_ updateTraitsIfNeeded];
  EXPECT_EQ(UIUserInterfaceStyleDark,
            view_controller_.traitCollection.userInterfaceStyle);
}

// Tests that a content background color set before the view loads sets the
// sidebar's style when it loads.
TEST_F(VerticalSidebarViewControllerTest, AppliesContentBackgroundColorOnLoad) {
  base::test::ScopedFeatureList feature_list(kDuoVerticalSidebarPageColor);
  [view_controller_ setContentBackgroundColor:[UIColor colorWithRed:0.1
                                                              green:0.1
                                                               blue:0.2
                                                              alpha:1]];
  [view_controller_ loadViewIfNeeded];
  EXPECT_NSEQ(UIColor.clearColor, view_controller_.view.backgroundColor);
  EXPECT_EQ(UIUserInterfaceStyleDark,
            view_controller_.overrideUserInterfaceStyle);
}

// Tests that without `kDuoVerticalSidebarPageColor`, the column keeps its
// default opaque background, separator and outer-edge touch mode.
TEST_F(VerticalSidebarViewControllerTest, OpaqueBarWithoutPageColor) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDuoVerticalSidebarPageColor);
  [view_controller_ loadViewIfNeeded];
  VerticalSidebarView* sidebar =
      base::apple::ObjCCastStrict<VerticalSidebarView>(view_controller_.view);
  EXPECT_NSEQ([UIColor colorNamed:kBackgroundColor], sidebar.backgroundColor);
  EXPECT_FALSE(sidebar.separatorHidden);
  EXPECT_EQ(VerticalSidebarTouchMode::kAllButOuterEdge, sidebar.touchMode);
}
