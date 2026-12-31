// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/elements/blue_dot_util.h"

#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"

namespace {
// Radius of the blue dot.
constexpr CGFloat kBlueDotRadius = 3;
// Margin between the blue dot and the top trailing corner of the view it is
// anchored to.
constexpr CGFloat kBlueDotMargin = 1;
// Thickness of the white border (hole) around the blue dot.
constexpr CGFloat kBlueDotWhiteBorderThickness = 2;

// Returns a blue dot view that ignores touches, has a fixed 6pt size, and isn't
// added to any view yet.
UIView* CreateBlueDotView() {
  UIView* blue_dot_view = [[UIView alloc] initWithFrame:CGRectZero];
  blue_dot_view.translatesAutoresizingMaskIntoConstraints = NO;
  blue_dot_view.isAccessibilityElement = NO;
  blue_dot_view.userInteractionEnabled = NO;
  blue_dot_view.backgroundColor = [UIColor colorNamed:kBlueColor];
  blue_dot_view.layer.cornerRadius = kBlueDotRadius;
  AddSquareConstraints(blue_dot_view, 2 * kBlueDotRadius);
  return blue_dot_view;
}

// Constrains `blue_dot_view` to the top trailing corner of `anchor_view`.
void ActivateBlueDotConstraints(UIView* blue_dot_view, UIView* anchor_view) {
  AddSameConstraintsToSidesWithInsets(
      blue_dot_view, anchor_view, LayoutSides::kTop | LayoutSides::kTrailing,
      NSDirectionalEdgeInsetsMake(kBlueDotMargin, 0, 0, kBlueDotMargin));
}

}  // namespace

void UpdateBlueDotMaskForView(UIView* view_to_mask, bool has_blue_dot) {
  if (!has_blue_dot) {
    view_to_mask.layer.mask = nil;
    return;
  }

  CAShapeLayer* mask_layer = [CAShapeLayer layer];
  UIBezierPath* path = [UIBezierPath bezierPathWithRect:view_to_mask.bounds];
  bool is_rtl = [UIView userInterfaceLayoutDirectionForSemanticContentAttribute:
                            view_to_mask.semanticContentAttribute] ==
                UIUserInterfaceLayoutDirectionRightToLeft;
  CGFloat center_x = is_rtl ? (kBlueDotMargin + kBlueDotRadius)
                            : (view_to_mask.bounds.size.width -
                               (kBlueDotMargin + kBlueDotRadius));
  CGFloat center_y = kBlueDotMargin + kBlueDotRadius;
  UIBezierPath* hole_path = [UIBezierPath
      bezierPathWithArcCenter:CGPointMake(center_x, center_y)
                       radius:(kBlueDotWhiteBorderThickness + kBlueDotRadius)
                   startAngle:0
                     endAngle:2 * M_PI
                    clockwise:YES];
  [path appendPath:hole_path];
  mask_layer.path = path.CGPath;
  mask_layer.fillRule = kCAFillRuleEvenOdd;
  view_to_mask.layer.mask = mask_layer;
}

UIView* ConfigureAndAddBlueDotView(UIButton* button) {
  UIView* blue_dot_view = CreateBlueDotView();
  if (!button.configuration && button.imageView) {
    [button insertSubview:blue_dot_view belowSubview:button.imageView];
  } else {
    [button addSubview:blue_dot_view];
  }
  ActivateBlueDotConstraints(blue_dot_view, button);
  return blue_dot_view;
}
