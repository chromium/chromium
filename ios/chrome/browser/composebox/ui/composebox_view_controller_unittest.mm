// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/ui/composebox_view_controller.h"

#import <UIKit/UIKit.h>

#import <optional>

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "ios/chrome/browser/composebox/public/composebox_input_plate_position.h"
#import "ios/chrome/browser/composebox/public/composebox_theme.h"
#import "ios/chrome/browser/composebox/shared/ui/composebox_ui_constants.h"
#import "ios/chrome/browser/composebox/ui/composebox_input_plate_view_controller.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_config.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_input_state.h"
#import "ios/chrome/browser/omnibox/public/omnibox_constants.h"
#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_view.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

constexpr CGFloat kWindowWidth = 375.0f;
constexpr CGFloat kWindowHeight = 800.0f;
constexpr CGFloat kExpectedIpadWindowControlsOffset = 70.0f;
constexpr CGFloat kExpectedCloseButtonDefaultPadding = 10.0f;
constexpr CGFloat kExpectedInputPlateTrailingPadding = 8.0f;
// Width of the system vertical bar column in the tests, on the right edge.
constexpr CGFloat kColumnWidth = 84.0f;

// Returns whether `view` and its ancestors up to `root` are all visible.
bool IsVisibleInView(UIView* view, UIView* root) {
  for (; view && view != root; view = view.superview) {
    if (view.hidden) {
      return false;
    }
  }
  return view == root;
}

class ComposeboxViewControllerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    SetUpWithTheme([[ComposeboxTheme alloc]
        initWithInputPlatePosition:ComposeboxInputPlatePosition::kTop
                         incognito:NO
                             isNTP:NO]);
  }

  // Creates `view_controller_` and `input_view_controller_` with `theme`.
  void SetUpWithTheme(ComposeboxTheme* theme) {
    theme_ = theme;
    view_controller_ = [[ComposeboxViewController alloc] initWithTheme:theme_];
    input_view_controller_ = [[ComposeboxInputPlateViewController alloc]
        initWithTheme:theme_
           entrypoint:ComposeboxEntrypoint::kOther];
    ComposeboxUIInputState* input_state = [[ComposeboxUIInputState alloc] init];
    input_state.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
    [input_view_controller_ setUIInputState:input_state];
  }

  void TearDown() override {
    if (scoped_window_) {
      scoped_window_->Get().rootViewController = nil;
      scoped_window_.reset();
    }
    input_view_controller_ = nil;
    view_controller_ = nil;
    theme_ = nil;
    PlatformTest::TearDown();
  }

  // Configures `view_controller_` with `idiom`, horizontal `size_class`, and
  // `layout_direction`, adds `input_view_controller_`, and triggers layout.
  void SetUpViewWithTraits(UIUserInterfaceIdiom idiom,
                           UIUserInterfaceSizeClass size_class,
                           UITraitEnvironmentLayoutDirection layout_direction) {
    view_controller_.traitOverrides.userInterfaceIdiom = idiom;
    view_controller_.traitOverrides.horizontalSizeClass = size_class;
    view_controller_.traitOverrides.verticalSizeClass =
        UIUserInterfaceSizeClassRegular;
    view_controller_.traitOverrides.layoutDirection = layout_direction;
    view_controller_.view.frame = CGRectMake(0, 0, kWindowWidth, kWindowHeight);
    view_controller_.view.semanticContentAttribute =
        layout_direction == UITraitEnvironmentLayoutDirectionRightToLeft
            ? UISemanticContentAttributeForceRightToLeft
            : UISemanticContentAttributeForceLeftToRight;

    [view_controller_ addInputViewController:input_view_controller_];
    [view_controller_.view setNeedsLayout];
    [view_controller_.view layoutIfNeeded];
  }

  // Lays `view_controller_` out on iPhone in a window, with the system vertical
  // bar column on the right edge: the safe area inset UIKit reserves for the
  // column, and the column's frame over it. Stores the frame in `column_`.
  void SetUpWithVerticalBarColumn() {
    scoped_window_.emplace();
    scoped_window_->Get().rootViewController = view_controller_;
    view_controller_.additionalSafeAreaInsets =
        UIEdgeInsetsMake(0, 0, 0, kColumnWidth);
    SetUpViewWithTraits(UIUserInterfaceIdiomPhone,
                        UIUserInterfaceSizeClassCompact,
                        UITraitEnvironmentLayoutDirectionLeftToRight);
    // The window may add its own inset, e.g. on an iPhone Duo simulator.
    UIView* view = view_controller_.view;
    CGFloat column_width = view.safeAreaInsets.right;
    ASSERT_GE(column_width, kColumnWidth);
    column_ = CGRectMake(CGRectGetMaxX(view.bounds) - column_width, 0,
                         column_width, CGRectGetHeight(view.bounds));
    column_frame_.SetFrame(column_);
    [view setNeedsLayout];
    [view layoutIfNeeded];
  }

  // Lays `view_controller_` out again after the vertical bar column went away.
  void RemoveVerticalBarColumn() {
    column_frame_.SetFrame(CGRectNull);
    view_controller_.additionalSafeAreaInsets = UIEdgeInsetsZero;
    [view_controller_.view setNeedsLayout];
    [view_controller_.view layoutIfNeeded];
  }

  // Expects the default layout, with the close button next to the input plate
  // and no vertical bar close button.
  void ExpectCloseButtonLayout() {
    VerticalSidebarView* sidebar =
        chrome_test_util::FindViewByClass<VerticalSidebarView>(
            view_controller_.view);
    EXPECT_TRUE(!sidebar || sidebar.hidden);
    EXPECT_FALSE(view_controller_.closeButton.hidden);
    EXPECT_EQ(view_controller_.visibleCloseButton,
              view_controller_.closeButton);
    EXPECT_EQ(CGRectGetMinX(view_controller_.closeButton.frame) -
                  CGRectGetMaxX(input_view_controller_.view.frame),
              kExpectedInputPlateTrailingPadding);
  }

  // Returns the close button in `view_controller_.view`.
  UIButton* CloseButton() {
    return chrome_test_util::FindViewById<UIButton>(
        view_controller_.view, kOmniboxCancelButtonAccessibilityIdentifier);
  }

  // Makes the layout deterministic on any device: an iPhone Duo without a
  // vertical bar column, unless a test sets one.
  std::optional<ScopedDuoVerticalBarSupportedForTesting> duo_supported_{
      std::in_place};
  ScopedVerticalBarColumnFrameForTesting column_frame_;
  std::optional<ScopedKeyWindow> scoped_window_;
  CGRect column_ = CGRectNull;
  ComposeboxTheme* theme_;
  ComposeboxViewController* view_controller_;
  ComposeboxInputPlateViewController* input_view_controller_;
};

// Test that on iPad in compact horizontal size class (LTR), the input plate
// leading edge is offset to avoid the top-left window controls (traffic
// lights).
TEST_F(ComposeboxViewControllerTest,
       TopPositionOnIPadCompactLTRAppliesWindowControlsOffset) {
  SetUpViewWithTraits(UIUserInterfaceIdiomPad, UIUserInterfaceSizeClassCompact,
                      UITraitEnvironmentLayoutDirectionLeftToRight);

  UIButton* close_button = CloseButton();
  ASSERT_TRUE(close_button);
  EXPECT_EQ(CGRectGetMinX(input_view_controller_.view.frame),
            kExpectedIpadWindowControlsOffset);
  EXPECT_EQ(kWindowWidth - CGRectGetMaxX(close_button.frame),
            kExpectedCloseButtonDefaultPadding);
}

// Test that on iPad in compact horizontal size class (RTL), the close button
// trailing edge (top-left corner in RTL) is offset to avoid the window
// controls, while the input plate leading edge (top-right in RTL) uses the
// standard margin.
TEST_F(ComposeboxViewControllerTest,
       TopPositionOnIPadCompactRTLAppliesWindowControlsOffset) {
  SetUpViewWithTraits(UIUserInterfaceIdiomPad, UIUserInterfaceSizeClassCompact,
                      UITraitEnvironmentLayoutDirectionRightToLeft);

  UIButton* close_button = CloseButton();
  ASSERT_TRUE(close_button);
  EXPECT_EQ(CGRectGetMinX(close_button.frame),
            kExpectedIpadWindowControlsOffset);
  EXPECT_EQ(kWindowWidth - CGRectGetMaxX(input_view_controller_.view.frame),
            kInputPlateMargin);
}

// Test that on iPhone in compact horizontal size class, the standard input
// plate margin is used without the iPad window controls offset.
TEST_F(ComposeboxViewControllerTest,
       TopPositionOnIPhoneCompactUsesDefaultMargin) {
  SetUpViewWithTraits(UIUserInterfaceIdiomPhone,
                      UIUserInterfaceSizeClassCompact,
                      UITraitEnvironmentLayoutDirectionLeftToRight);

  UIButton* close_button = CloseButton();
  ASSERT_TRUE(close_button);
  EXPECT_EQ(CGRectGetMinX(input_view_controller_.view.frame),
            kInputPlateMargin);
  EXPECT_EQ(kWindowWidth - CGRectGetMaxX(close_button.frame),
            kExpectedCloseButtonDefaultPadding);
}

// Tests that while the system vertical bar column is active, the close button
// moves to a vertical sidebar over the column, and the input plate spans the
// full width up to the column.
TEST_F(ComposeboxViewControllerTest, VerticalBarColumnHostsCloseButton) {
  ASSERT_NO_FATAL_FAILURE(SetUpWithVerticalBarColumn());

  UIView* view = view_controller_.view;
  UIButton* vertical_bar_close_button = view_controller_.visibleCloseButton;
  ASSERT_TRUE(vertical_bar_close_button);
  EXPECT_NE(vertical_bar_close_button, view_controller_.closeButton);
  EXPECT_TRUE(IsVisibleInView(vertical_bar_close_button, view));
  EXPECT_TRUE(CGRectContainsRect(
      column_, [view convertRect:vertical_bar_close_button.bounds
                        fromView:vertical_bar_close_button]));
  EXPECT_TRUE(view_controller_.closeButton.hidden);
  EXPECT_EQ(
      CGRectGetMinX(column_) - CGRectGetMaxX(input_view_controller_.view.frame),
      kInputPlateMargin);
}

// Tests that the close button comes back next to the input plate once the
// vertical bar column goes away.
TEST_F(ComposeboxViewControllerTest,
       VerticalBarColumnGoingAwayRestoresCloseButton) {
  ASSERT_NO_FATAL_FAILURE(SetUpWithVerticalBarColumn());
  ASSERT_TRUE(view_controller_.closeButton.hidden);

  RemoveVerticalBarColumn();

  ExpectCloseButtonLayout();
}

// Tests that the vertical bar close button closes the composebox.
TEST_F(ComposeboxViewControllerTest, VerticalBarCloseButtonNotifiesDelegate) {
  id delegate = OCMProtocolMock(@protocol(ComposeboxViewControllerDelegate));
  view_controller_.delegate = delegate;
  ASSERT_NO_FATAL_FAILURE(SetUpWithVerticalBarColumn());
  UIButton* vertical_bar_close_button = view_controller_.visibleCloseButton;
  ASSERT_NE(vertical_bar_close_button, view_controller_.closeButton);

  OCMExpect(
      [delegate composeboxViewControllerDidTapCloseButton:view_controller_]);
  [vertical_bar_close_button
      sendActionsForControlEvents:UIControlEventTouchUpInside];

  EXPECT_OCMOCK_VERIFY(delegate);
}

// Tests that the incognito view and its content stay out of the vertical bar
// column, which the vertical sidebar covers.
TEST_F(ComposeboxViewControllerTest, IncognitoViewAvoidsVerticalBarColumn) {
  SetUpWithTheme([[ComposeboxTheme alloc]
      initWithInputPlatePosition:ComposeboxInputPlatePosition::kTop
                       incognito:YES
                           isNTP:YES]);
  ASSERT_NO_FATAL_FAILURE(SetUpWithVerticalBarColumn());

  UIView* view = view_controller_.view;
  UIScrollView* incognito_view =
      base::apple::ObjCCastStrict<UIScrollView>(view_controller_.incognitoView);
  ASSERT_TRUE(incognito_view);
  CGRect incognito_frame = [view convertRect:incognito_view.bounds
                                    fromView:incognito_view];
  EXPECT_EQ(CGRectGetMinX(incognito_frame), view.safeAreaInsets.left);
  EXPECT_EQ(CGRectGetMaxX(incognito_frame), CGRectGetMinX(column_));
  EXPECT_LE(incognito_view.contentSize.width,
            CGRectGetWidth(incognito_view.bounds));
}

// Tests that devices other than iPhone Duo keep the close button next to the
// input plate, even if they report a vertical bar column.
TEST_F(ComposeboxViewControllerTest, NoVerticalBarCloseButtonOffDuo) {
  duo_supported_.reset();
  if (IsDuoVerticalBarSupported()) {
    GTEST_SKIP() << "Requires a device other than iPhone Duo.";
  }
  ASSERT_NO_FATAL_FAILURE(SetUpWithVerticalBarColumn());

  EXPECT_FALSE(chrome_test_util::FindViewByClass<VerticalSidebarView>(
      view_controller_.view));
  EXPECT_EQ(view_controller_.visibleCloseButton, view_controller_.closeButton);
  EXPECT_FALSE(view_controller_.closeButton.hidden);
}

}  // namespace
