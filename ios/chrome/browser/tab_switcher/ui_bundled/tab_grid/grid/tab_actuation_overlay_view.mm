// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/tab_actuation_overlay_view.h"

#import "ios/chrome/browser/intelligence/actor/ui/actor_overlay_glow_view.h"
#import "ios/chrome/browser/intelligence/actor/ui/actor_overlay_glow_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actor_overlay_scrim_view.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_constants.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"

@implementation TabActuationOverlayView {
  // Inner glow perimeter view whose corner radii stay synced with
  // `_cornerRadius`.
  ActorOverlayGlowView* _glowView;
}

#pragma mark - Public

+ (instancetype)installInContainerView:(UIView*)containerView
                      belowDimmingView:(UIView*)dimmingView {
  TabActuationOverlayView* overlayView = [[TabActuationOverlayView alloc] init];
  overlayView.cornerRadius = containerView.layer.cornerRadius;
  [containerView insertSubview:overlayView belowSubview:dimmingView];
  AddSameConstraints(containerView, overlayView);
  return overlayView;
}

#pragma mark - UIView

- (instancetype)initWithFrame:(CGRect)frame {
  self = [super initWithFrame:frame];
  if (self) {
    _cornerRadius = kGridCellCornerRadius;
    self.translatesAutoresizingMaskIntoConstraints = NO;
    self.userInteractionEnabled = NO;
    self.isAccessibilityElement = NO;
    self.accessibilityElementsHidden = YES;
    self.accessibilityIdentifier = kGridCellActorOverlayIdentifier;
    CALayer* layer = self.layer;
    layer.cornerRadius = _cornerRadius;
    layer.masksToBounds = YES;
    self.hidden = YES;

    UIColor* overlayColor = [UIColor colorNamed:kStaticBlueColor];

    ActorOverlayScrimView* scrimView =
        [[ActorOverlayScrimView alloc] initWithScrimColor:overlayColor];
    scrimView.userInteractionEnabled = NO;
    [self addSubview:scrimView];
    AddSameConstraints(self, scrimView);

    _glowView = [[ActorOverlayGlowView alloc] initWithGlowColor:overlayColor];
    _glowView.cornerRadii = CornerRadii(_cornerRadius);
    [self addSubview:_glowView];
    AddSameConstraints(self, _glowView);
  }
  return self;
}

#pragma mark - Properties

- (void)setCornerRadius:(CGFloat)cornerRadius {
  if (_cornerRadius == cornerRadius) {
    return;
  }
  _cornerRadius = cornerRadius;
  self.layer.cornerRadius = cornerRadius;
  _glowView.cornerRadii = CornerRadii(cornerRadius);
}

@end
