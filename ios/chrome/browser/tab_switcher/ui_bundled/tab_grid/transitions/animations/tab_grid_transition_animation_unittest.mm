// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/animations/tab_grid_transition_animation.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "base/apple/foundation_util.h"
#import "base/ios/block_types.h"
#import "base/test/ios/wait_util.h"
#import "base/time/time.h"
#import "ios/chrome/browser/shared/public/commands/tab_grid_commands.h"
#import "ios/chrome/browser/shared/ui/elements/top_aligned_image_view.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/animations/grid_to_tab_animation.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/animations/tab_grid_animation_parameters.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/animations/tab_grid_animation_utils.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/animations/tab_grid_reduced_animation.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/animations/tab_to_grid_animation.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/test/ios/ui_image_test_utils.h"

namespace {

// Timeout for waiting for transition animations to complete.
constexpr base::TimeDelta kAnimationTimeout = base::Seconds(4);

// Geometry constants for test views and frames.
constexpr CGFloat kGridCellX = 20.0;
constexpr CGFloat kGridCellY = 40.0;
constexpr CGFloat kGridCellWidth = 100.0;
constexpr CGFloat kGridCellHeight = 150.0;
constexpr CGFloat kToolbarHeight = 50.0;
constexpr CGFloat kSnapshotWidth = 300.0;
constexpr CGFloat kSnapshotHeight = 500.0;
constexpr CGFloat kInitialScale = 0.5;
constexpr CGFloat kColumnWidth = 80.0;

// Scale of `TabGridReducedAnimation`'s animated view when scaled down.
constexpr CGFloat kReducedAnimationScale = 0.75;

// Estimated radius of the iPhone Duo cover screen's corners away from the
// system vertical bar.
constexpr CGFloat kDuoCoverScreenOuterCornerRadius = 8.0;

// Tolerance for comparing frames computed with scale ratios.
constexpr CGFloat kFrameTolerance = 0.01;

// Tolerance for comparing points of a layer rendered mid-animation, which go
// through Core Animation's transform interpolation.
constexpr CGFloat kRenderedFrameTolerance = 0.5;

// Extra width beyond the window width, representing a snapshot captured in a
// wider layout (e.g. unfolded or landscape).
constexpr CGFloat kWiderLayoutExtraWidth = 200.0;

// Direction of a tab grid transition animation.
enum class AnimationDirection {
  kGridToTab,
  kTabToGrid,
};

}  // namespace

// Test fixture for tab grid transition animations.
class TabGridTransitionAnimationTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    active_grid_view_controller_ = [[UIViewController alloc] init];
    pinned_tabs_view_controller_ = [[UIViewController alloc] init];
    tab_grid_handler_ = OCMProtocolMock(@protocol(TabGridCommands));
  }

  void TearDown() override {
    tab_grid_handler_ = nil;
    pinned_tabs_view_controller_ = nil;
    active_grid_view_controller_ = nil;
    PlatformTest::TearDown();
  }

  // Helper to create a standardized animated view matching window bounds.
  UIView* CreateAnimatedView() {
    UIView* animated_view =
        [[UIView alloc] initWithFrame:scoped_key_window_.Get().bounds];
    animated_view.transform =
        CGAffineTransformMakeScale(kInitialScale, kInitialScale);
    [scoped_key_window_.Get() addSubview:animated_view];
    return animated_view;
  }

  // Creates and returns standardized animation parameters for testing. The
  // frames go from the grid cell to the full view for `kGridToTab`, and the
  // other way around for `kTabToGrid`.
  TabGridAnimationParameters* CreateAnimationParameters(
      UIView* animated_view,
      bool incognito = false,
      bool active_cell_pinned = false,
      bool top_toolbar_hidden = false,
      bool should_scale_top_toolbar = true,
      UIEdgeInsets side_insets = UIEdgeInsetsZero,
      CGFloat snapshot_width = kSnapshotWidth,
      AnimationDirection direction = AnimationDirection::kGridToTab) {
    CGRect full_frame = animated_view.bounds;
    CGFloat window_width = full_frame.size.width;
    CGFloat window_height = full_frame.size.height;
    CGRect cell_frame =
        CGRectMake(kGridCellX, kGridCellY, kGridCellWidth, kGridCellHeight);
    CGRect origin_frame = cell_frame;
    CGRect destination_frame = full_frame;
    if (direction == AnimationDirection::kTabToGrid) {
      origin_frame = full_frame;
      destination_frame = cell_frame;
    }

    UIView* top_toolbar = [[UIView alloc]
        initWithFrame:CGRectMake(0, 0, window_width, kToolbarHeight)];
    UIView* bottom_toolbar = [[UIView alloc]
        initWithFrame:CGRectMake(0, window_height - kToolbarHeight,
                                 window_width, kToolbarHeight)];

    UIImage* content_snapshot =
        ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
            CGSizeMake(snapshot_width, kSnapshotHeight),
            [UIColor colorNamed:kBlueColor]);

    return [[TabGridAnimationParameters alloc]
         initWithDestinationFrame:destination_frame
                      originFrame:origin_frame
                       activeGrid:active_grid_view_controller_
                       pinnedTabs:pinned_tabs_view_controller_
                 activeCellPinned:active_cell_pinned
                     animatedView:animated_view
                  contentSnapshot:content_snapshot
                 topToolbarHeight:kToolbarHeight
              bottomToolbarHeight:kToolbarHeight
           topToolbarSnapshotView:top_toolbar
        bottomToolbarSnapshotView:bottom_toolbar
            shouldScaleTopToolbar:should_scale_top_toolbar
                        incognito:incognito
                 topToolbarHidden:top_toolbar_hidden
                       sideInsets:side_insets
                   commandHandler:tab_grid_handler_];
  }

  // Creates animation parameters with `side_insets` columns, and a content
  // snapshot as wide as the content area beside them.
  TabGridAnimationParameters* CreateAnimationParametersWithSideInsets(
      UIView* animated_view,
      UIEdgeInsets side_insets,
      AnimationDirection direction = AnimationDirection::kGridToTab) {
    CGFloat content_width = CGRectGetWidth(animated_view.bounds) -
                            side_insets.left - side_insets.right;
    return CreateAnimationParameters(
        animated_view, /*incognito=*/false, /*active_cell_pinned=*/false,
        /*top_toolbar_hidden=*/false, /*should_scale_top_toolbar=*/true,
        side_insets, content_width, direction);
  }

  // Helper to run an animation to completion and verify standard cleanup
  // invariants. `after_start`, if any, runs right after the animation starts.
  void RunAnimationAndVerifyCleanup(id<TabGridTransitionAnimation> animation,
                                    UIView* animated_view,
                                    ProceduralBlock after_start = nil) {
    __block bool completion_called = false;
    [animation animateWithCompletion:^{
      completion_called = true;
    }];
    if (after_start) {
      after_start();
    }

    EXPECT_TRUE(
        base::test::ios::WaitUntilConditionOrTimeout(kAnimationTimeout, ^bool {
          return completion_called;
        }));

    EXPECT_TRUE(CGAffineTransformEqualToTransform(animated_view.transform,
                                                  CGAffineTransformIdentity));
    EXPECT_EQ(animated_view.layer.mask, nil);
    EXPECT_EQ(animated_view.subviews.count, 0u);
    EXPECT_EQ(animated_view.alpha, 1.0);
    chrome_test_util::ExpectNoSubview<UIVisualEffectView>(
        animated_view.superview);
  }

  // Window used to host test views in a valid hierarchy.
  ScopedKeyWindow scoped_key_window_;

  // View controllers used as grid targets in transition parameters.
  UIViewController* active_grid_view_controller_;
  UIViewController* pinned_tabs_view_controller_;

  // Mock handler for tab grid commands.
  id<TabGridCommands> tab_grid_handler_;
};

// Tests that GridToTabAnimation resets the animated view's transform to
// identity and clears its mask upon completion in regular mode.
TEST_F(TabGridTransitionAnimationTest,
       GridToTabAnimationResetsTransformOnCompletion) {
  UIView* animated_view = CreateAnimatedView();
  TabGridAnimationParameters* params = CreateAnimationParameters(animated_view);
  GridToTabAnimation* animation =
      [[GridToTabAnimation alloc] initWithAnimationParameters:params];

  RunAnimationAndVerifyCleanup(animation, animated_view);
}

// Tests that TabToGridAnimation resets the animated view's transform to
// identity and clears its mask upon completion in regular mode.
TEST_F(TabGridTransitionAnimationTest,
       TabToGridAnimationResetsTransformOnCompletion) {
  UIView* animated_view = CreateAnimatedView();
  TabGridAnimationParameters* params = CreateAnimationParameters(animated_view);
  TabToGridAnimation* animation =
      [[TabToGridAnimation alloc] initWithAnimationParameters:params];

  RunAnimationAndVerifyCleanup(animation, animated_view);
}

// Tests that GridToTabAnimation resets transform and cleans up subviews in
// Incognito mode.
TEST_F(TabGridTransitionAnimationTest,
       GridToTabAnimationIncognitoResetsTransformOnCompletion) {
  UIView* animated_view = CreateAnimatedView();
  TabGridAnimationParameters* params =
      CreateAnimationParameters(animated_view, /*incognito=*/true);
  GridToTabAnimation* animation =
      [[GridToTabAnimation alloc] initWithAnimationParameters:params];

  RunAnimationAndVerifyCleanup(animation, animated_view);
}

// Tests that TabToGridAnimation resets transform and cleans up subviews in
// Incognito mode.
TEST_F(TabGridTransitionAnimationTest,
       TabToGridAnimationIncognitoResetsTransformOnCompletion) {
  UIView* animated_view = CreateAnimatedView();
  TabGridAnimationParameters* params =
      CreateAnimationParameters(animated_view, /*incognito=*/true);
  TabToGridAnimation* animation =
      [[TabToGridAnimation alloc] initWithAnimationParameters:params];

  RunAnimationAndVerifyCleanup(animation, animated_view);
}

// Tests that GridToTabAnimation resets transform when transitioning from a
// pinned tab cell.
TEST_F(TabGridTransitionAnimationTest,
       GridToTabAnimationPinnedCellResetsTransformOnCompletion) {
  UIView* animated_view = CreateAnimatedView();
  TabGridAnimationParameters* params = CreateAnimationParameters(
      animated_view, /*incognito=*/false, /*active_cell_pinned=*/true);
  GridToTabAnimation* animation =
      [[GridToTabAnimation alloc] initWithAnimationParameters:params];

  RunAnimationAndVerifyCleanup(animation, animated_view);
}

// Tests that TabToGridAnimation resets transform when transitioning to a
// pinned tab cell.
TEST_F(TabGridTransitionAnimationTest,
       TabToGridAnimationPinnedCellResetsTransformOnCompletion) {
  UIView* animated_view = CreateAnimatedView();
  TabGridAnimationParameters* params = CreateAnimationParameters(
      animated_view, /*incognito=*/false, /*active_cell_pinned=*/true);
  TabToGridAnimation* animation =
      [[TabToGridAnimation alloc] initWithAnimationParameters:params];

  RunAnimationAndVerifyCleanup(animation, animated_view);
}

// Tests that GridToTabAnimation resets transform when top toolbar is hidden and
// unscaled.
TEST_F(TabGridTransitionAnimationTest,
       GridToTabAnimationHiddenToolbarResetsTransformOnCompletion) {
  UIView* animated_view = CreateAnimatedView();
  TabGridAnimationParameters* params = CreateAnimationParameters(
      animated_view, /*incognito=*/false, /*active_cell_pinned=*/false,
      /*top_toolbar_hidden=*/true, /*should_scale_top_toolbar=*/false);
  GridToTabAnimation* animation =
      [[GridToTabAnimation alloc] initWithAnimationParameters:params];

  RunAnimationAndVerifyCleanup(animation, animated_view);
}

// Tests that TabGridReducedAnimation resets transform, alpha, and clipsToBounds
// upon completion during presentation.
TEST_F(TabGridTransitionAnimationTest,
       TabGridReducedAnimationPresentationResetsTransform) {
  UIView* animated_view = CreateAnimatedView();
  animated_view.alpha = 0.5;
  TabGridReducedAnimation* animation =
      [[TabGridReducedAnimation alloc] initWithAnimatedView:animated_view
                                             beingPresented:YES
                                                 sideInsets:UIEdgeInsetsZero];

  RunAnimationAndVerifyCleanup(animation, animated_view);
}

// Tests that TabGridReducedAnimation resets transform, alpha, and clipsToBounds
// upon completion during dismissal.
TEST_F(TabGridTransitionAnimationTest,
       TabGridReducedAnimationDismissalResetsTransform) {
  UIView* animated_view = CreateAnimatedView();
  animated_view.alpha = 0.5;
  TabGridReducedAnimation* animation =
      [[TabGridReducedAnimation alloc] initWithAnimatedView:animated_view
                                             beingPresented:NO
                                                 sideInsets:UIEdgeInsetsZero];

  RunAnimationAndVerifyCleanup(animation, animated_view);
}

// Tests that GridToTabAnimation keeps a left column out of the zoomed content
// and of the blur, and fades it in at the end.
TEST_F(TabGridTransitionAnimationTest,
       GridToTabAnimationKeepsLeftColumnOutOfContent) {
  UIView* animated_view = CreateAnimatedView();
  CGRect bounds = animated_view.bounds;
  TabGridAnimationParameters* params = CreateAnimationParametersWithSideInsets(
      animated_view, UIEdgeInsetsMake(0, kColumnWidth, 0, 0));
  GridToTabAnimation* animation =
      [[GridToTabAnimation alloc] initWithAnimationParameters:params];

  RunAnimationAndVerifyCleanup(animation, animated_view, ^{
    TopAlignedImageView* image_view =
        chrome_test_util::FindViewByClass<TopAlignedImageView>(animated_view);
    ASSERT_TRUE(image_view);
    EXPECT_TRUE(CGRectEqualToRect(
        image_view.frame,
        CGRectMake(kColumnWidth, kToolbarHeight,
                   CGRectGetWidth(bounds) - kColumnWidth,
                   CGRectGetHeight(bounds) - 2 * kToolbarHeight)));

    UIVisualEffectView* blur_view =
        chrome_test_util::FindViewByClass<UIVisualEffectView>(
            animated_view.superview);
    ASSERT_TRUE(blur_view);
    EXPECT_EQ(CGRectGetMinX(blur_view.frame), kColumnWidth);
    EXPECT_EQ(CGRectGetMaxX(blur_view.frame), CGRectGetWidth(bounds));

    // The columns' mask sublayer fades in, and stays hidden until then.
    CALayer* mask = animated_view.layer.mask;
    ASSERT_TRUE(mask);
    NSArray<CALayer*>* sublayers = mask.sublayers;
    ASSERT_EQ(sublayers.count, 1u);
    CALayer* columns_mask = sublayers.firstObject;
    CAKeyframeAnimation* fade_in = base::apple::ObjCCast<CAKeyframeAnimation>(
        [columns_mask animationForKey:@"columnsFadeIn"]);
    ASSERT_TRUE(fade_in);
    NSArray* values = fade_in.values;
    EXPECT_NSEQ(values.firstObject, @0);
    EXPECT_NSEQ(values.lastObject, @1);

    // The mask ends on the content area, with the cover screen's outer corner
    // radius.
    UIBezierPath* expected_path = TabGridAnimationContentPath(
        bounds, UIEdgeInsetsMake(0, kColumnWidth, 0, 0),
        kDuoCoverScreenOuterCornerRadius);
    CABasicAnimation* mask_animation = base::apple::ObjCCast<CABasicAnimation>(
        [mask animationForKey:@"maskAnimation"]);
    ASSERT_TRUE(mask_animation);
    EXPECT_TRUE(CGPathEqualToPath((__bridge CGPathRef)mask_animation.toValue,
                                  expected_path.CGPath));
    EXPECT_TRUE(
        CGPathEqualToPath(base::apple::ObjCCastStrict<CAShapeLayer>(mask).path,
                          expected_path.CGPath));
  });
}

// Tests that GridToTabAnimation keeps a right column out of the zoomed content
// and of the blur.
TEST_F(TabGridTransitionAnimationTest,
       GridToTabAnimationKeepsRightColumnOutOfContent) {
  UIView* animated_view = CreateAnimatedView();
  CGRect bounds = animated_view.bounds;
  TabGridAnimationParameters* params = CreateAnimationParametersWithSideInsets(
      animated_view, UIEdgeInsetsMake(0, 0, 0, kColumnWidth));
  GridToTabAnimation* animation =
      [[GridToTabAnimation alloc] initWithAnimationParameters:params];

  RunAnimationAndVerifyCleanup(animation, animated_view, ^{
    TopAlignedImageView* image_view =
        chrome_test_util::FindViewByClass<TopAlignedImageView>(animated_view);
    ASSERT_TRUE(image_view);
    EXPECT_EQ(CGRectGetMinX(image_view.frame), 0);
    EXPECT_EQ(CGRectGetWidth(image_view.frame),
              CGRectGetWidth(bounds) - kColumnWidth);

    UIVisualEffectView* blur_view =
        chrome_test_util::FindViewByClass<UIVisualEffectView>(
            animated_view.superview);
    ASSERT_TRUE(blur_view);
    EXPECT_EQ(CGRectGetMinX(blur_view.frame), 0);
    EXPECT_EQ(CGRectGetMaxX(blur_view.frame),
              CGRectGetWidth(bounds) - kColumnWidth);

    CALayer* mask = animated_view.layer.mask;
    ASSERT_TRUE(mask);
    EXPECT_EQ(mask.sublayers.count, 1u);
  });
}

// Tests that TabToGridAnimation zooms the content area beside a column into
// the grid cell.
TEST_F(TabGridTransitionAnimationTest, TabToGridAnimationZoomsContentIntoCell) {
  UIView* animated_view = CreateAnimatedView();
  CGRect bounds = animated_view.bounds;
  CGFloat content_width = CGRectGetWidth(bounds) - kColumnWidth;
  TabGridAnimationParameters* params = CreateAnimationParametersWithSideInsets(
      animated_view, UIEdgeInsetsMake(0, kColumnWidth, 0, 0),
      AnimationDirection::kTabToGrid);
  TabToGridAnimation* animation =
      [[TabToGridAnimation alloc] initWithAnimationParameters:params];

  RunAnimationAndVerifyCleanup(animation, animated_view, ^{
    // The model values are the final ones once the animation started.
    CGFloat ratio = kGridCellWidth / content_width;
    EXPECT_NEAR(CGRectGetMinX(animated_view.frame) + kColumnWidth * ratio,
                kGridCellX, kFrameTolerance);
    EXPECT_NEAR(CGRectGetWidth(animated_view.frame) - kColumnWidth * ratio,
                kGridCellWidth, kFrameTolerance);

    TopAlignedImageView* image_view =
        chrome_test_util::FindViewByClass<TopAlignedImageView>(animated_view);
    ASSERT_TRUE(image_view);
    EXPECT_EQ(CGRectGetMinX(image_view.frame), kColumnWidth);
    EXPECT_EQ(CGRectGetWidth(image_view.frame), content_width);

    UIVisualEffectView* blur_view =
        chrome_test_util::FindViewByClass<UIVisualEffectView>(
            animated_view.superview);
    ASSERT_TRUE(blur_view);
    EXPECT_EQ(CGRectGetMinX(blur_view.frame), kColumnWidth);

    // The mask starts on the content area, with the cover screen's outer corner
    // radius.
    UIBezierPath* expected_path = TabGridAnimationContentPath(
        bounds, UIEdgeInsetsMake(0, kColumnWidth, 0, 0),
        kDuoCoverScreenOuterCornerRadius);
    CABasicAnimation* mask_animation = base::apple::ObjCCast<CABasicAnimation>(
        [animated_view.layer.mask animationForKey:@"maskAnimation"]);
    ASSERT_TRUE(mask_animation);
    EXPECT_TRUE(CGPathEqualToPath((__bridge CGPathRef)mask_animation.fromValue,
                                  expected_path.CGPath));
  });
}

// Tests that a content snapshot spanning the columns (e.g. cached before the
// sidebar's insets applied) is still laid out in the content area.
TEST_F(TabGridTransitionAnimationTest,
       TabToGridAnimationKeepsFullWidthSnapshotInContentArea) {
  UIView* animated_view = CreateAnimatedView();
  CGFloat width = CGRectGetWidth(animated_view.bounds);
  TabGridAnimationParameters* params = CreateAnimationParameters(
      animated_view, /*incognito=*/false, /*active_cell_pinned=*/false,
      /*top_toolbar_hidden=*/false, /*should_scale_top_toolbar=*/true,
      UIEdgeInsetsMake(0, kColumnWidth, 0, 0), /*snapshot_width=*/width,
      AnimationDirection::kTabToGrid);
  TabToGridAnimation* animation =
      [[TabToGridAnimation alloc] initWithAnimationParameters:params];

  RunAnimationAndVerifyCleanup(animation, animated_view, ^{
    TopAlignedImageView* image_view =
        chrome_test_util::FindViewByClass<TopAlignedImageView>(animated_view);
    ASSERT_TRUE(image_view);
    EXPECT_EQ(CGRectGetMinX(image_view.frame), kColumnWidth);
    EXPECT_EQ(CGRectGetWidth(image_view.frame), width - kColumnWidth);
  });
}

// Tests that a cached content snapshot wider than the current window (e.g.
// captured while unfolded or in landscape) is laid out inside the content area
// rather than across the sidebar column, so real content isn't clipped by the
// column mask.
TEST_F(TabGridTransitionAnimationTest,
       GridToTabAnimationKeepsWiderSnapshotInContentArea) {
  UIView* animated_view = CreateAnimatedView();
  CGFloat width = CGRectGetWidth(animated_view.bounds);
  CGFloat content_width = width - kColumnWidth;
  TabGridAnimationParameters* params = CreateAnimationParameters(
      animated_view, /*incognito=*/false, /*active_cell_pinned=*/false,
      /*top_toolbar_hidden=*/false, /*should_scale_top_toolbar=*/true,
      UIEdgeInsetsMake(0, kColumnWidth, 0, 0),
      /*snapshot_width=*/width + kWiderLayoutExtraWidth,
      AnimationDirection::kGridToTab);
  GridToTabAnimation* animation =
      [[GridToTabAnimation alloc] initWithAnimationParameters:params];

  RunAnimationAndVerifyCleanup(animation, animated_view, ^{
    TopAlignedImageView* image_view =
        chrome_test_util::FindViewByClass<TopAlignedImageView>(animated_view);
    ASSERT_TRUE(image_view);
    EXPECT_EQ(CGRectGetMinX(image_view.frame), kColumnWidth);
    EXPECT_EQ(CGRectGetWidth(image_view.frame), content_width);
  });
}

// Tests that without columns, the animations zoom and blur the full width, and
// have no columns' mask sublayer.
TEST_F(TabGridTransitionAnimationTest,
       AnimationsWithoutSideInsetsUseFullWidth) {
  UIView* animated_view = CreateAnimatedView();
  CGFloat width = CGRectGetWidth(animated_view.bounds);
  GridToTabAnimation* grid_to_tab = [[GridToTabAnimation alloc]
      initWithAnimationParameters:CreateAnimationParameters(animated_view)];

  RunAnimationAndVerifyCleanup(grid_to_tab, animated_view, ^{
    TopAlignedImageView* image_view =
        chrome_test_util::FindViewByClass<TopAlignedImageView>(animated_view);
    ASSERT_TRUE(image_view);
    EXPECT_EQ(CGRectGetMinX(image_view.frame), 0);
    EXPECT_EQ(CGRectGetWidth(image_view.frame), width);

    UIVisualEffectView* blur_view =
        chrome_test_util::FindViewByClass<UIVisualEffectView>(
            animated_view.superview);
    ASSERT_TRUE(blur_view);
    EXPECT_EQ(CGRectGetMinX(blur_view.frame), 0);
    EXPECT_EQ(CGRectGetWidth(blur_view.frame), width);

    CALayer* mask = animated_view.layer.mask;
    ASSERT_TRUE(mask);
    EXPECT_EQ(mask.sublayers.count, 0u);
  });

  TabToGridAnimation* tab_to_grid = [[TabToGridAnimation alloc]
      initWithAnimationParameters:CreateAnimationParameters(
                                      animated_view, /*incognito=*/false,
                                      /*active_cell_pinned=*/false,
                                      /*top_toolbar_hidden=*/false,
                                      /*should_scale_top_toolbar=*/true,
                                      UIEdgeInsetsZero, kSnapshotWidth,
                                      AnimationDirection::kTabToGrid)];

  RunAnimationAndVerifyCleanup(tab_to_grid, animated_view, ^{
    CGFloat ratio = kGridCellWidth / width;
    EXPECT_NEAR(CGRectGetMinX(animated_view.frame), kGridCellX,
                kFrameTolerance);
    EXPECT_NEAR(CGRectGetWidth(animated_view.frame), width * ratio,
                kFrameTolerance);

    TopAlignedImageView* image_view =
        chrome_test_util::FindViewByClass<TopAlignedImageView>(animated_view);
    ASSERT_TRUE(image_view);
    EXPECT_EQ(CGRectGetMinX(image_view.frame), 0);
    EXPECT_EQ(CGRectGetWidth(image_view.frame), width);
  });
}

// Tests that TabGridReducedAnimation masks the columns out during the
// animation only, and only when there are columns.
TEST_F(TabGridTransitionAnimationTest, TabGridReducedAnimationMasksColumns) {
  UIView* animated_view = CreateAnimatedView();
  TabGridReducedAnimation* animation = [[TabGridReducedAnimation alloc]
      initWithAnimatedView:animated_view
            beingPresented:YES
                sideInsets:UIEdgeInsetsMake(0, kColumnWidth, 0, 0)];

  RunAnimationAndVerifyCleanup(animation, animated_view, ^{
    EXPECT_TRUE(animated_view.layer.mask);
  });

  TabGridReducedAnimation* animation_without_columns =
      [[TabGridReducedAnimation alloc] initWithAnimatedView:animated_view
                                             beingPresented:NO
                                                 sideInsets:UIEdgeInsetsZero];

  RunAnimationAndVerifyCleanup(animation_without_columns, animated_view, ^{
    EXPECT_FALSE(animated_view.layer.mask);
  });
}

// Tests that the screen corner radius is the device's without columns, and the
// iPhone Duo cover screen's tighter outer one with columns.
TEST_F(TabGridTransitionAnimationTest, ScreenCornerRadiusMatchesOuterCorners) {
  EXPECT_EQ(TabGridAnimationScreenCornerRadius(UIEdgeInsetsZero),
            DeviceCornerRadius());
  EXPECT_EQ(TabGridAnimationScreenCornerRadius(
                UIEdgeInsetsMake(0, 0, 0, kColumnWidth)),
            kDuoCoverScreenOuterCornerRadius);
  EXPECT_EQ(TabGridAnimationScreenCornerRadius(
                UIEdgeInsetsMake(0, kColumnWidth, 0, 0)),
            kDuoCoverScreenOuterCornerRadius);
}

// Tests that, with columns, TabGridReducedAnimation ends presenting with the
// iPhone Duo cover screen's outer corner radius.
TEST_F(TabGridTransitionAnimationTest,
       TabGridReducedAnimationUsesScreenCornerRadiusWithColumns) {
  UIView* animated_view = CreateAnimatedView();
  TabGridReducedAnimation* animation = [[TabGridReducedAnimation alloc]
      initWithAnimatedView:animated_view
            beingPresented:YES
                sideInsets:UIEdgeInsetsMake(0, 0, 0, kColumnWidth)];

  RunAnimationAndVerifyCleanup(animation, animated_view, ^{
    // The model value is the final one once the animation started.
    EXPECT_EQ(animated_view.layer.cornerRadius,
              kDuoCoverScreenOuterCornerRadius);
  });
}

// Tests that TabGridReducedAnimation scales around the content area's center,
// which stays still, rather than around the view's center.
TEST_F(TabGridTransitionAnimationTest,
       TabGridReducedAnimationScalesAroundContentCenter) {
  UIView* animated_view = CreateAnimatedView();
  UIView* superview = animated_view.superview;
  CGRect bounds = animated_view.bounds;
  UIEdgeInsets side_insets = UIEdgeInsetsMake(0, 0, 0, kColumnWidth);
  CGPoint content_center = CGPointMake(
      (CGRectGetWidth(bounds) - kColumnWidth) / 2, CGRectGetMidY(bounds));
  CGPoint content_center_in_superview =
      [animated_view convertPoint:content_center toView:superview];
  CGFloat initial_width = CGRectGetWidth(animated_view.frame);
  CGPoint initial_position = animated_view.layer.position;
  TabGridReducedAnimation* animation =
      [[TabGridReducedAnimation alloc] initWithAnimatedView:animated_view
                                             beingPresented:NO
                                                 sideInsets:side_insets];

  RunAnimationAndVerifyCleanup(animation, animated_view, ^{
    // The model values are the final, scaled down, ones once the animation
    // started.
    EXPECT_NEAR(CGRectGetWidth(animated_view.frame),
                initial_width * kReducedAnimationScale, kFrameTolerance);
    CGPoint scaled_content_center = [animated_view convertPoint:content_center
                                                         toView:superview];
    EXPECT_NEAR(scaled_content_center.x, content_center_in_superview.x,
                kFrameTolerance);
    EXPECT_NEAR(scaled_content_center.y, content_center_in_superview.y,
                kFrameTolerance);
  });

  // The anchor point is moved back once the animation completed.
  EXPECT_TRUE(CGPointEqualToPoint(animated_view.layer.anchorPoint,
                                  CGPointMake(0.5, 0.5)));
  EXPECT_NEAR(animated_view.layer.position.x, initial_position.x,
              kFrameTolerance);
  EXPECT_NEAR(animated_view.layer.position.y, initial_position.y,
              kFrameTolerance);
}

// Tests that, when presenting, TabGridReducedAnimation scales up from around
// the content area's center, which stays still during the animation.
TEST_F(TabGridTransitionAnimationTest,
       TabGridReducedAnimationPresentationScalesAroundContentCenter) {
  UIView* animated_view = CreateAnimatedView();
  CALayer* superlayer = animated_view.superview.layer;
  CGRect bounds = animated_view.bounds;
  UIEdgeInsets side_insets = UIEdgeInsetsMake(0, 0, 0, kColumnWidth);
  CGPoint content_center = CGPointMake(
      (CGRectGetWidth(bounds) - kColumnWidth) / 2, CGRectGetMidY(bounds));
  CGPoint content_center_in_superview =
      [animated_view.layer convertPoint:content_center toLayer:superlayer];
  CGFloat final_width = CGRectGetWidth(animated_view.frame);
  CGPoint initial_position = animated_view.layer.position;
  TabGridReducedAnimation* animation =
      [[TabGridReducedAnimation alloc] initWithAnimatedView:animated_view
                                             beingPresented:YES
                                                 sideInsets:side_insets];

  RunAnimationAndVerifyCleanup(animation, animated_view, ^{
    // Wait for the rendered layer to be partway through the animation, still
    // scaled down. A fixed delay could overshoot the end of the animation.
    __block CALayer* presentation_layer = nil;
    ASSERT_TRUE(
        base::test::ios::WaitUntilConditionOrTimeout(kAnimationTimeout, ^bool {
          presentation_layer = animated_view.layer.presentationLayer;
          CGFloat width = CGRectGetWidth(presentation_layer.frame);
          return width > final_width * kReducedAnimationScale &&
                 width < final_width;
        }));
    CGPoint rendered_content_center =
        [presentation_layer convertPoint:content_center toLayer:superlayer];
    EXPECT_NEAR(rendered_content_center.x, content_center_in_superview.x,
                kRenderedFrameTolerance);
    EXPECT_NEAR(rendered_content_center.y, content_center_in_superview.y,
                kRenderedFrameTolerance);
  });

  // The anchor point is moved back once the animation completed.
  EXPECT_TRUE(CGPointEqualToPoint(animated_view.layer.anchorPoint,
                                  CGPointMake(0.5, 0.5)));
  EXPECT_NEAR(animated_view.layer.position.x, initial_position.x,
              kFrameTolerance);
  EXPECT_NEAR(animated_view.layer.position.y, initial_position.y,
              kFrameTolerance);
}
