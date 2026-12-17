// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/contextual_panel/ui/contextual_sheet_view_controller.h"

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/named_guide.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

namespace {

// Size of the parent view, as on iPhone Duo folded.
constexpr CGFloat kParentWidth = 466;
constexpr CGFloat kParentHeight = 678;

// Width of the vertical bar column that the content area guide leaves out.
constexpr CGFloat kVerticalBarColumnWidth = 84;

// Portion of the content area guide's width that the sheet takes in compact
// height.
constexpr CGFloat kCompactHeightWidthMultiplier = 0.66;

}  // namespace

class ContextualSheetViewControllerTest : public PlatformTest {
 protected:
  ContextualSheetViewControllerTest() {
    parent_ = [[UIViewController alloc] init];
    parent_.view.frame = CGRectMake(0, 0, kParentWidth, kParentHeight);
    sheet_ = [[ContextualSheetViewController alloc] init];
  }

  // Adds the sheet to `parent_` as `ContextualSheetCoordinator` does, and lays
  // it out.
  void AddSheetToParent() {
    [parent_ addChildViewController:sheet_];
    [parent_.view addSubview:sheet_.view];
    // The sheet reads its size classes when it moves to its parent.
    [sheet_ updateTraitsIfNeeded];
    [sheet_ didMoveToParentViewController:parent_];
    [parent_.view layoutIfNeeded];
  }

  // Adds the content area guide to `parent_`, leaving out the vertical bar
  // column on the right.
  void AddContentAreaGuideToParent() {
    NamedGuide* content_area_guide =
        [[NamedGuide alloc] initWithName:kContentAreaGuide];
    UIView* parent_view = parent_.view;
    [parent_view addLayoutGuide:content_area_guide];
    [NSLayoutConstraint activateConstraints:@[
      [content_area_guide.leftAnchor
          constraintEqualToAnchor:parent_view.leftAnchor],
      [content_area_guide.rightAnchor
          constraintEqualToAnchor:parent_view.rightAnchor
                         constant:-kVerticalBarColumnWidth],
      [content_area_guide.topAnchor
          constraintEqualToAnchor:parent_view.topAnchor],
      [content_area_guide.bottomAnchor
          constraintEqualToAnchor:parent_view.bottomAnchor],
    ]];
  }

  UIViewController* parent_;
  ContextualSheetViewController* sheet_;
};

// Tests that the sheet spans its parent's width without a content area guide.
TEST_F(ContextualSheetViewControllerTest, MatchesParentWidth) {
  AddSheetToParent();

  EXPECT_EQ(0, CGRectGetMinX(sheet_.view.frame));
  EXPECT_EQ(kParentWidth, CGRectGetMaxX(sheet_.view.frame));
}

// Tests that the sheet follows the content area guide horizontally, so that it
// stays out of the vertical bar column.
TEST_F(ContextualSheetViewControllerTest, FollowsContentAreaGuide) {
  AddContentAreaGuideToParent();

  AddSheetToParent();

  EXPECT_EQ(0, CGRectGetMinX(sheet_.view.frame));
  EXPECT_EQ(kParentWidth - kVerticalBarColumnWidth,
            CGRectGetMaxX(sheet_.view.frame));
}

// Tests that in compact height, the sheet takes a portion of the content area
// guide's width, centered in it.
TEST_F(ContextualSheetViewControllerTest,
       FollowsContentAreaGuideInCompactHeight) {
  // Overrides on `parent_` don't reach the sheet before it reads them here.
  sheet_.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassCompact;
  AddContentAreaGuideToParent();

  AddSheetToParent();

  const CGFloat guide_width = kParentWidth - kVerticalBarColumnWidth;
  EXPECT_NEAR(kCompactHeightWidthMultiplier * guide_width,
              CGRectGetWidth(sheet_.view.frame), 0.5);
  EXPECT_NEAR(guide_width / 2, CGRectGetMidX(sheet_.view.frame), 0.5);
}

// Tests that rotating a short sheet from regular height to compact height
// keeps the sheet open at the compact-height detent instead of collapsing to 0.
TEST_F(ContextualSheetViewControllerTest,
       KeepsShortSheetOpenOnCompactHeightTransition) {
  id<UITraitOverrides> trait_overrides = sheet_.traitOverrides;
  trait_overrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  AddSheetToParent();

  UIView* parent_view = parent_.view;
  UIView* sheet_view = sheet_.view;

  // Make the sheet shorter than half the landscape large detent.
  static constexpr CGFloat kShortContentHeight = 160;
  [sheet_ setContentHeight:kShortContentHeight];
  [parent_view layoutIfNeeded];
  ASSERT_EQ(kShortContentHeight, CGRectGetHeight(sheet_view.frame));

  // Rotate to landscape (compact height).
  parent_view.frame = CGRectMake(0, 0, kParentHeight, kParentWidth);
  trait_overrides.verticalSizeClass = UIUserInterfaceSizeClassCompact;
  [sheet_ updateTraitsIfNeeded];
  using TransitionBlock =
      void (^)(id<UIViewControllerTransitionCoordinatorContext>);
  __block TransitionBlock transition_animation = nil;
  id<UIViewControllerTransitionCoordinator> coordinator =
      OCMProtocolMock(@protocol(UIViewControllerTransitionCoordinator));
  OCMStub([coordinator
      animateAlongsideTransition:[OCMArg checkWithBlock:^BOOL(
                                             TransitionBlock animation) {
        if (animation) {
          transition_animation = [animation copy];
        }
        return YES;
      }]
                      completion:[OCMArg any]]);
  [sheet_ viewWillTransitionToSize:parent_view.frame.size
         withTransitionCoordinator:coordinator];
  ASSERT_TRUE(transition_animation);
  transition_animation(nil);
  [parent_view layoutIfNeeded];

  EXPECT_GT(CGRectGetHeight(sheet_view.frame), kShortContentHeight);
}
