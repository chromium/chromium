// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/animations/tab_grid_reduced_animation.h"

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/animations/tab_grid_animation_utils.h"

namespace {

// The duration of the reduced animation.
const CGFloat kAnimationDuration = 0.25;

// The corner radius of the animated view when it's scaled down.
const CGFloat kScaledAnimatedViewCornerRadius = 26.0;

// The tab scaling multiplier for the reduced animation.
const CGFloat kScalingMultiplier = 0.75;

// Moves `layer`'s anchor point to `point`, in its bounds, without moving it on
// screen, given its current `transform`.
void MoveAnchorPointKeepingPosition(CALayer* layer,
                                    CGPoint point,
                                    CGAffineTransform transform) {
  CGSize size = layer.bounds.size;
  if (size.width <= 0 || size.height <= 0) {
    return;
  }
  CGPoint anchor_point =
      CGPointMake(point.x / size.width, point.y / size.height);
  // How far the anchor point moves in the layer, as seen from its superlayer.
  CGSize offset = CGSizeApplyAffineTransform(
      CGSizeMake((anchor_point.x - layer.anchorPoint.x) * size.width,
                 (anchor_point.y - layer.anchorPoint.y) * size.height),
      transform);
  layer.anchorPoint = anchor_point;
  layer.position = CGPointMake(layer.position.x + offset.width,
                               layer.position.y + offset.height);
}

}  // namespace

@implementation TabGridReducedAnimation {
  // The view being animated.
  UIView* _animatedView;

  // Whether the tab is being presented, in contrast with it being dismissed.
  BOOL _beingPresented;

  // The left and right insets of the content area in `_animatedView`.
  UIEdgeInsets _sideInsets;
}

- (instancetype)initWithAnimatedView:(UIView*)animatedView
                      beingPresented:(BOOL)beingPresented
                          sideInsets:(UIEdgeInsets)sideInsets {
  self = [super init];
  if (self) {
    _animatedView = animatedView;
    _beingPresented = beingPresented;
    _sideInsets = sideInsets;
  }
  return self;
}

// The animation here creates a simple quick zoom effect -- the tab view
// fades in/out as it expands/contracts. The zoom is not large (75% to 100%)
// and is centered on the content area's final center position (the view's,
// unless there are columns), so it's not directly connected to any tab grid
// positions.
- (void)animateWithCompletion:(ProceduralBlock)completion {
  UIView* animatedView = _animatedView;
  CGFloat tabFinalAlpha;
  CGAffineTransform tabFinalTransform;
  CGFloat tabFinalCornerRadius;

  // Scale around the content area's center, so that it doesn't drift towards
  // the vertical sidebar's column. The anchor point is moved rather than the
  // scale composed with a translation, which Core Animation would interpolate
  // separately, moving the content area during the animation.
  CALayer* layer = animatedView.layer;
  CGAffineTransform originalTransform = animatedView.transform;
  CGPoint oldAnchorPoint = layer.anchorPoint;
  CGRect bounds = animatedView.bounds;
  CGRect contentRect = TabGridAnimationContentRect(bounds, _sideInsets);
  MoveAnchorPointKeepingPosition(
      layer,
      CGPointMake(CGRectGetMidX(contentRect), CGRectGetMidY(contentRect)),
      originalTransform);

  if (_beingPresented) {
    // If presenting, the tab view animates in from 0% opacity, 75% scale
    // transform, and a 26pt corner radius
    animatedView.alpha = 0;
    tabFinalAlpha = 1;
    tabFinalTransform = originalTransform;
    animatedView.transform = CGAffineTransformScale(
        tabFinalTransform, kScalingMultiplier, kScalingMultiplier);
    tabFinalCornerRadius = DeviceCornerRadius();
    layer.cornerRadius = kScaledAnimatedViewCornerRadius;
  } else {
    // If dismissing, the the tab view animates out to 0% opacity, 75% scale,
    // and 26px corner radius.
    tabFinalAlpha = 0;
    tabFinalTransform = CGAffineTransformScale(
        originalTransform, kScalingMultiplier, kScalingMultiplier);
    layer.cornerRadius = DeviceCornerRadius();
    tabFinalCornerRadius = kScaledAnimatedViewCornerRadius;
  }

  // Set clipsToBounds on the animating view so its corner radius will look
  // right.
  BOOL oldClipsToBounds = animatedView.clipsToBounds;
  animatedView.clipsToBounds = YES;

  // Hide the vertical sidebar's columns, so that the tab grid's sidebar shows
  // through. The corner radius above still rounds the outer corners.
  CAShapeLayer* mask = nil;
  if (TabGridAnimationHasColumns(_sideInsets)) {
    mask = CreateTabGridAnimationMaskWithFrame(bounds);
    mask.path = TabGridAnimationContentPath(bounds, _sideInsets, 0).CGPath;
    layer.mask = mask;
  }

  [UIView animateWithDuration:kAnimationDuration
      delay:0.0
      options:UIViewAnimationOptionCurveEaseOut
      animations:^{
        animatedView.alpha = tabFinalAlpha;
        animatedView.transform = tabFinalTransform;
        layer.cornerRadius = tabFinalCornerRadius;
      }
      completion:^(BOOL finished) {
        // When presenting the FirstRun ViewController, this can be called with
        // `finished` to NO on official builds. For now, the animation not
        // finishing isn't handled anywhere.
        animatedView.clipsToBounds = oldClipsToBounds;
        if (mask) {
          layer.mask = nil;
        }
        // Move the anchor point back the way it was moved, so that a layout
        // during the animation is kept.
        CGSize size = layer.bounds.size;
        MoveAnchorPointKeepingPosition(
            layer,
            CGPointMake(oldAnchorPoint.x * size.width,
                        oldAnchorPoint.y * size.height),
            originalTransform);
        animatedView.transform = CGAffineTransformIdentity;
        animatedView.alpha = 1.0;
        if (completion) {
          completion();
        }
      }];
}

@end
