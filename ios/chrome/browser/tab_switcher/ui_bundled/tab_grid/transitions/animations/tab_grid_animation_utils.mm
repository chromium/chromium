// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/animations/tab_grid_animation_utils.h"

#import <algorithm>
#import <cmath>

#import "ios/chrome/common/ui/colors/semantic_color_names.h"

namespace {

// Distance of the control points of a cubic Bézier curve approximating a
// quarter circle, relative to its radius: the standard 4/3 * (sqrt(2) - 1)
// (about 0.5523), which puts the curve's midpoint exactly on the circle.
constexpr CGFloat kQuarterCircleControlPointRatio = 4.0 / 3.0 * (M_SQRT2 - 1.0);

// Tolerance, in points, when checking whether a content snapshot matches the
// full width (spanning the vertical sidebar's columns) rather than the content
// area.
constexpr CGFloat kSnapshotWidthTolerance = 1.0;

// Returns a path for `rect` rounded with `radius` on `corners`, and square on
// the other corners. Unlike `UIBezierPath`'s rounded rects, its elements don't
// depend on `corners` or `radius`, so these paths animate smoothly into each
// other (interpolating paths with different elements distorts them).
UIBezierPath* UniformRoundedRectPath(CGRect rect,
                                     UIRectCorner corners,
                                     CGFloat radius) {
  radius = std::clamp<CGFloat>(
      radius, 0, std::min(CGRectGetWidth(rect), CGRectGetHeight(rect)) / 2);
  auto corner_radius = [&](UIRectCorner corner) {
    return (corners & corner) ? radius : 0;
  };
  CGFloat top_left = corner_radius(UIRectCornerTopLeft);
  CGFloat top_right = corner_radius(UIRectCornerTopRight);
  CGFloat bottom_right = corner_radius(UIRectCornerBottomRight);
  CGFloat bottom_left = corner_radius(UIRectCornerBottomLeft);
  // Distance of the control points from the corners.
  auto offset = [](CGFloat r) {
    return r * (1 - kQuarterCircleControlPointRatio);
  };
  CGFloat min_x = CGRectGetMinX(rect);
  CGFloat max_x = CGRectGetMaxX(rect);
  CGFloat min_y = CGRectGetMinY(rect);
  CGFloat max_y = CGRectGetMaxY(rect);

  UIBezierPath* path = [UIBezierPath bezierPath];
  [path moveToPoint:CGPointMake(min_x + top_left, min_y)];
  [path addLineToPoint:CGPointMake(max_x - top_right, min_y)];
  [path addCurveToPoint:CGPointMake(max_x, min_y + top_right)
          controlPoint1:CGPointMake(max_x - offset(top_right), min_y)
          controlPoint2:CGPointMake(max_x, min_y + offset(top_right))];
  [path addLineToPoint:CGPointMake(max_x, max_y - bottom_right)];
  [path addCurveToPoint:CGPointMake(max_x - bottom_right, max_y)
          controlPoint1:CGPointMake(max_x, max_y - offset(bottom_right))
          controlPoint2:CGPointMake(max_x - offset(bottom_right), max_y)];
  [path addLineToPoint:CGPointMake(min_x + bottom_left, max_y)];
  [path addCurveToPoint:CGPointMake(min_x, max_y - bottom_left)
          controlPoint1:CGPointMake(min_x + offset(bottom_left), max_y)
          controlPoint2:CGPointMake(min_x, max_y - offset(bottom_left))];
  [path addLineToPoint:CGPointMake(min_x, min_y + top_left)];
  [path addCurveToPoint:CGPointMake(min_x + top_left, min_y)
          controlPoint1:CGPointMake(min_x, min_y + offset(top_left))
          controlPoint2:CGPointMake(min_x + offset(top_left), min_y)];
  [path closePath];
  return path;
}

}  // namespace

CAShapeLayer* CreateTabGridAnimationMaskWithFrame(CGRect frame) {
  CAShapeLayer* mask = [CAShapeLayer layer];
  mask.frame = frame;

  UIBezierPath* path = [UIBezierPath bezierPathWithRect:frame];
  mask.path = path.CGPath;

  return mask;
}

UIBezierPath* CreateTabGridAnimationRoundedRectPathWithInsets(
    CGRect frame,
    UIEdgeInsets side_insets,
    CGFloat bottom_inset,
    CGFloat top_inset,
    CGFloat corner_radius) {
  CGRect content_rect = TabGridAnimationContentRect(frame, side_insets);
  CGRect cropped_snapshot_frame =
      CGRectMake(content_rect.origin.x, content_rect.origin.y + top_inset,
                 content_rect.size.width,
                 content_rect.size.height - (top_inset + bottom_inset));

  if (TabGridAnimationHasColumns(side_insets)) {
    return UniformRoundedRectPath(cropped_snapshot_frame,
                                  UIRectCornerAllCorners, corner_radius);
  }
  return [UIBezierPath bezierPathWithRoundedRect:cropped_snapshot_frame
                                    cornerRadius:corner_radius];
}

UIView* CreateTabGridAnimationBackgroundView(bool is_incognito) {
  UIView* backgroundView = [[UIView alloc] init];
  if (is_incognito) {
    backgroundView.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  }
  backgroundView.backgroundColor = [UIColor colorNamed:kBackgroundColor];
  return backgroundView;
}

UIView* CreateToolbarSnapshotBackgroundView(UIView* snapshot_view,
                                            UIView* animated_view,
                                            BOOL is_incognito,
                                            BOOL align_to_bottom,
                                            CGRect reference_frame,
                                            CGFloat origin_x) {
  if (!snapshot_view) {
    return nil;
  }

  UIView* toolbar_background =
      CreateTabGridAnimationBackgroundView(is_incognito);
  [animated_view addSubview:toolbar_background];
  [toolbar_background addSubview:snapshot_view];

  CGRect new_frame = snapshot_view.frame;
  CGFloat origin_y =
      align_to_bottom ? reference_frame.size.height - new_frame.size.height : 0;
  new_frame.origin = CGPointMake(origin_x, origin_y);
  toolbar_background.frame = new_frame;

  // Reuse the same frame, but at a (0,0) origin for the snapshot in the
  // background view.
  new_frame.origin = CGPointMake(0, 0);
  snapshot_view.frame = new_frame;
  return toolbar_background;
}

bool TabGridAnimationHasColumns(UIEdgeInsets side_insets) {
  return side_insets.left > 0 || side_insets.right > 0;
}

CGRect TabGridAnimationContentRect(CGRect bounds, UIEdgeInsets side_insets) {
  return UIEdgeInsetsInsetRect(
      bounds, UIEdgeInsetsMake(0, side_insets.left, 0, side_insets.right));
}

CGRect TabGridAnimationSnapshotFrame(CGRect content_rect,
                                     CGFloat full_width,
                                     CGFloat snapshot_width,
                                     CGFloat top,
                                     CGFloat height) {
  if (snapshot_width > CGRectGetWidth(content_rect) + kSnapshotWidthTolerance &&
      std::abs(snapshot_width - full_width) <= kSnapshotWidthTolerance) {
    return CGRectMake(0, top, full_width, height);
  }
  return CGRectMake(CGRectGetMinX(content_rect), top,
                    CGRectGetWidth(content_rect), height);
}

UIBezierPath* TabGridAnimationContentPath(CGRect bounds,
                                          UIEdgeInsets side_insets,
                                          CGFloat corner_radius) {
  CGRect content_rect = TabGridAnimationContentRect(bounds, side_insets);
  if (!TabGridAnimationHasColumns(side_insets)) {
    return [UIBezierPath bezierPathWithRoundedRect:content_rect
                                      cornerRadius:corner_radius];
  }
  UIRectCorner corners = UIRectCornerAllCorners;
  if (side_insets.left > 0) {
    corners &= ~(UIRectCornerTopLeft | UIRectCornerBottomLeft);
  }
  if (side_insets.right > 0) {
    corners &= ~(UIRectCornerTopRight | UIRectCornerBottomRight);
  }
  return UniformRoundedRectPath(content_rect, corners, corner_radius);
}

UIVisualEffectView* AddTabGridAnimationBlurView(UIView* animated_view,
                                                UIVisualEffect* effect,
                                                UIEdgeInsets side_insets) {
  if (UIAccessibilityIsReduceTransparencyEnabled()) {
    return nil;
  }

  // `side_insets` are in `animated_view`'s coordinates. They also apply to its
  // superview, which `animated_view` fills.
  UIView* superview = animated_view.superview;
  UIVisualEffectView* blur_view =
      [[UIVisualEffectView alloc] initWithEffect:effect];
  blur_view.translatesAutoresizingMaskIntoConstraints = NO;
  [superview insertSubview:blur_view belowSubview:animated_view];
  [NSLayoutConstraint activateConstraints:@[
    [blur_view.topAnchor constraintEqualToAnchor:superview.topAnchor],
    [blur_view.bottomAnchor constraintEqualToAnchor:superview.bottomAnchor],
    [blur_view.leftAnchor constraintEqualToAnchor:superview.leftAnchor
                                         constant:side_insets.left],
    [blur_view.rightAnchor constraintEqualToAnchor:superview.rightAnchor
                                          constant:-side_insets.right],
  ]];
  return blur_view;
}

void SetAnchorPointToFrameCenter(UIView* view, CGRect frame) {
  // Calculate the center of the frame.
  CGPoint center = CGPointMake(CGRectGetMidX(frame), CGRectGetMidY(frame));

  // Convert the center point to the coordinate system of view's superview.
  CGPoint center_in_grid_parent = [view.superview convertPoint:center
                                                      fromView:nil];

  // Adjust the point to be relative to view's origin.
  CGPoint center_in_grid =
      CGPointMake(center_in_grid_parent.x - view.frame.origin.x,
                  center_in_grid_parent.y - view.frame.origin.y);

  // Calculate the relative center within `view`.
  CGPoint relative_center_in_grid =
      CGPointMake(center_in_grid.x / view.frame.size.width,
                  center_in_grid.y / view.frame.size.height);

  // Set the `view`'s anchor point to the `frame`'s center.
  CGRect old_frame = view.frame;
  view.layer.anchorPoint = relative_center_in_grid;
  view.frame = old_frame;
}
