// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button.h"

#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/location_bar/ui_bundled/highlight_utils.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/elements/blue_dot_util.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_constants.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_buttons_utils.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/common/ui/util/ui_util.h"

namespace {

constexpr CGFloat kDisabledOpacity = 0.4;
// Background opacity for the active highlight in light and dark modes.
constexpr CGFloat kActiveHighlightLightAlpha = 0.07;
constexpr CGFloat kActiveHighlightDarkAlpha = 0.25;
// Duration of the fade animation when toggling `showsActiveHighlight`.
constexpr NSTimeInterval kActiveHighlightAnimationDuration = 0.2;

// Returns the tint color to be used in the normal mode.
UIColor* NormalTintColor() {
  if (!IsGlassToolbarEnabled()) {
    return [UIColor colorNamed:kToolbarButtonColor];
  }
  return [UIColor colorNamed:kSolidBlackColor];
}

// Returns the background color for the active highlight view.
UIColor* ActiveHighlightBackgroundColor() {
  return [UIColor
      colorWithDynamicProvider:^UIColor*(UITraitCollection* traitCollection) {
        CGFloat alpha =
            traitCollection.userInterfaceStyle == UIUserInterfaceStyleDark
                ? kActiveHighlightDarkAlpha
                : kActiveHighlightLightAlpha;
        return [UIColor.blackColor colorWithAlphaComponent:alpha];
      }];
}

}  // namespace

@interface ToolbarButton ()

// The image from the imageLoader, if it has been loaded.
@property(nonatomic, strong, readonly) UIImage* image;

@end

@implementation ToolbarButton {
  ToolbarButtonImageLoader _imageLoader;
  UIView* _backgroundView;
  UIView* _activeHighlightView;
  UIView* _blueDotView;
  UIView* _gradientView;
  BOOL _incognito;
}

@synthesize image = _image;

- (instancetype)initWithImageLoader:(ToolbarButtonImageLoader)imageLoader
                          incognito:(BOOL)incognito {
  if ((self = [super initWithFrame:CGRectMake(0, 0, kToolbarButtonSize,
                                              kToolbarButtonSize)])) {
    _imageLoader = [imageLoader copy];
    _incognito = incognito;

    [NSLayoutConstraint activateConstraints:@[
      [self.widthAnchor constraintEqualToConstant:kToolbarButtonSize],
      [self.heightAnchor constraintEqualToConstant:kToolbarButtonSize],
    ]];

    if (IsGlassToolbarEnabled()) {
      _backgroundView = [[UIView alloc] initWithFrame:CGRectZero];
      _backgroundView.translatesAutoresizingMaskIntoConstraints = NO;
      _backgroundView.backgroundColor =
          ToolbarElementBackgroundColor(incognito);
      _backgroundView.userInteractionEnabled = NO;
      _backgroundView.clipsToBounds = YES;
      [self insertSubview:_backgroundView atIndex:0];
      AddSameConstraints(self, _backgroundView);

      ConfigureCornerRadiusForToolbarButtonContainer(_backgroundView,
                                                     self.traitCollection);

      ConfigureShadowForToolbarElement(self);
    }

    self.tintColor = NormalTintColor();

    [self registerForTraitChanges:@[
      UITraitVerticalSizeClass.class, UITraitHorizontalSizeClass.class
    ]
                       withAction:@selector(updateAppearance)];

    [self registerForTraitChanges:@[ UITraitUserInterfaceStyle.class ]
                       withAction:@selector(userInterfaceStyleDidChange)];
  }
  return self;
}

- (void)setBackgroundAlpha:(CGFloat)backgroundAlpha {
  if (!IsGlassToolbarEnabled() || _shadowAndBackgroundRemoved) {
    return;
  }

  _backgroundView.backgroundColor =
      ToolbarElementBackgroundColor(_incognito, backgroundAlpha);
}

#pragma mark - HighlightButton

- (NSArray<UIView*>*)highlightableViews {
  return self.pressFeedbackDisabled ? @[] : @[ self.imageView ];
}

#pragma mark - UIView

- (void)layoutSubviews {
  [super layoutSubviews];
  [self updateMask];
}

#pragma mark - ContextMenuInteractionDelegate

- (void)contextMenuInteraction:(UIContextMenuInteraction*)interaction
    willDisplayMenuForConfiguration:(UIContextMenuConfiguration*)configuration
                           animator:
                               (id<UIContextMenuInteractionAnimating>)animator {
  if (IsPageActionMenuEnabled()) {
    [self.geminiHandler
        hideFloatyIfInvokedAnimated:YES
                         fromSource:gemini::FloatyUpdateSource::ContextMenu];
  }
  [super contextMenuInteraction:interaction
      willDisplayMenuForConfiguration:configuration
                             animator:animator];
}

- (void)contextMenuInteraction:(UIContextMenuInteraction*)interaction
       willEndForConfiguration:(UIContextMenuConfiguration*)configuration
                      animator:(id<UIContextMenuInteractionAnimating>)animator {
  if (IsPageActionMenuEnabled()) {
    __weak __typeof(self) weakSelf = self;
    [animator addAnimations:^{
      [weakSelf.geminiHandler
          updateFloatyVisibilityIfEligibleAnimated:NO
                                        fromSource:gemini::FloatyUpdateSource::
                                                       ContextMenu];
    }];
  }
  [super contextMenuInteraction:interaction
        willEndForConfiguration:configuration
                       animator:animator];
}

#pragma mark - UIControl

- (void)setEnabled:(BOOL)enabled {
  if (self.enabled == enabled) {
    return;
  }
  [super setEnabled:enabled];
  [self updateTintColor];
  [self updateAppearance];
}

#pragma mark - Properties

- (UIImage*)image {
  if (!_image) {
    _image = _imageLoader();
  }
  return _image;
}

- (void)setShadowAndBackgroundRemoved:(BOOL)shadowAndBackgroundRemoved {
  if (_shadowAndBackgroundRemoved == shadowAndBackgroundRemoved) {
    return;
  }
  _shadowAndBackgroundRemoved = shadowAndBackgroundRemoved;
  if (_shadowAndBackgroundRemoved) {
    _backgroundView.backgroundColor = UIColor.clearColor;
    self.layer.shadowColor = nil;
    self.layer.shadowOpacity = 0.0;
    self.layer.shadowOffset = CGSizeZero;
    self.layer.shadowRadius = 0;
  } else {
    _backgroundView.backgroundColor = ToolbarElementBackgroundColor(_incognito);
    ConfigureShadowForToolbarElement(self);
  }
}

- (void)setForceHidden:(BOOL)forceHidden {
  if (_forceHidden == forceHidden) {
    return;
  }
  _forceHidden = forceHidden;
  if (!forceHidden && self.visibilityMask == ToolbarButtonVisibility::kAlways) {
    // Lifting the force doesn't show a `kAlways` button by itself: for that
    // mask, `-updateVisibility` leaves `hidden` to the button's owner (it sets
    // it for every other mask). So show it here, as the force hid it.
    [self updateHidden:NO];
  }
  [self updateAppearance];
}

- (void)setVisibilityMask:(ToolbarButtonVisibility)visibilityMask {
  _visibilityMask = visibilityMask;
  [self updateAppearance];
}

- (void)setIphHighlighted:(BOOL)iphHighlighted {
  if (_iphHighlighted == iphHighlighted) {
    return;
  }
  _iphHighlighted = iphHighlighted;
  [self updateHighlight];
}

- (void)setShowsActiveHighlight:(BOOL)showsActiveHighlight {
  if (_showsActiveHighlight == showsActiveHighlight) {
    return;
  }
  _showsActiveHighlight = showsActiveHighlight;
  [self animateActiveHighlight];
}

- (void)setHasBlueDot:(BOOL)hasBlueDot {
  if (_hasBlueDot == hasBlueDot) {
    return;
  }
  _hasBlueDot = hasBlueDot;
  if (hasBlueDot && !_blueDotView) {
    // Do not add the blue dot to the background as the background will be
    // masked.
    _blueDotView = ConfigureAndAddBlueDotView(self);
    _blueDotView.accessibilityIdentifier = kToolbarButtonBlueDotIdentifier;
  }
  _blueDotView.hidden = !hasBlueDot;
  if (hasBlueDot) {
    self.accessibilityValue = self.blueDotAccessibilityLabel;
  } else {
    self.accessibilityValue = nil;
  }
  [self updateMask];
  [self updateHighlight];
}

- (void)setSymbolColor:(UIColor*)symbolColor {
  if (_symbolColor == symbolColor || [_symbolColor isEqual:symbolColor]) {
    return;
  }
  _symbolColor = symbolColor;
  [self updateTintColor];
}

- (void)setDisabledSymbolColor:(UIColor*)disabledSymbolColor {
  if (_disabledSymbolColor == disabledSymbolColor ||
      [_disabledSymbolColor isEqual:disabledSymbolColor]) {
    return;
  }
  _disabledSymbolColor = disabledSymbolColor;
  [self updateTintColor];
}

- (void)setPressFeedbackDisabled:(BOOL)pressFeedbackDisabled {
  if (_pressFeedbackDisabled == pressFeedbackDisabled) {
    return;
  }
  _pressFeedbackDisabled = pressFeedbackDisabled;
  if (pressFeedbackDisabled && self.highlighted) {
    self.imageView.alpha = 1.0;
  }
  if (self.currentImage) {
    [self updateSymbolImages];
  }
}

#pragma mark - Private

// Animates the visibility of `_activeHighlightView`.
- (void)animateActiveHighlight {
  if (_showsActiveHighlight && !_activeHighlightView) {
    _activeHighlightView = [[UIView alloc] init];
    _activeHighlightView.translatesAutoresizingMaskIntoConstraints = NO;
    _activeHighlightView.userInteractionEnabled = NO;
    _activeHighlightView.backgroundColor = ActiveHighlightBackgroundColor();
    _activeHighlightView.clipsToBounds = YES;
    _activeHighlightView.alpha = 0.0;
    _activeHighlightView.accessibilityIdentifier =
        kToolbarButtonActiveHighlightIdentifier;
    UIView* container = _backgroundView ?: self;
    [container insertSubview:_activeHighlightView atIndex:0];
    AddSameConstraints(container, _activeHighlightView);
    if (!_backgroundView) {
      _activeHighlightView.layer.cornerRadius = kToolbarButtonSize / 2.0;
    }
  }

  CGFloat targetAlpha = _showsActiveHighlight ? 1.0 : 0.0;
  if (_activeHighlightView.alpha == targetAlpha) {
    return;
  }
  UIView* highlightView = _activeHighlightView;
  [UIView animateWithDuration:kActiveHighlightAnimationDuration
                   animations:^{
                     highlightView.alpha = targetAlpha;
                   }];
}

// Updates the highlight visibility.
- (void)updateHighlight {
  if (_iphHighlighted && !_hasBlueDot) {
    if (!_gradientView) {
      _gradientView = CreateIPHGradientView();
      if (_backgroundView) {
        [_backgroundView addSubview:_gradientView];
        AddSameConstraints(_backgroundView, _gradientView);
      } else {
        [self insertSubview:_gradientView belowSubview:self.imageView];
        AddSameConstraints(self, _gradientView);
      }
    }
    _gradientView.hidden = NO;
    ConfigureIPHImageStyleForImageView(self.imageView);
  } else {
    _gradientView.hidden = YES;
    RemoveIPHImageStyleFromImageView(self.imageView);
    [self updateTintColor];
  }
}

// Updates the tint color based on the enabled state.
- (void)updateTintColor {
  if (self.enabled) {
    self.tintColor = self.symbolColor ?: NormalTintColor();
    return;
  }
  self.tintColor = self.disabledSymbolColor
                       ?: [(self.symbolColor ?: NormalTintColor())
                              colorWithAlphaComponent:kDisabledOpacity];
}

// Updates the mask on the background for the blue dot.
- (void)updateMask {
  UIView* maskedView = _backgroundView ?: _activeHighlightView;
  if (maskedView) {
    UpdateBlueDotMaskForView(maskedView, _hasBlueDot);
  }
}

// Shows the image loader's symbol as the button's.
- (void)updateSymbolImages {
  UIImage* image = self.image;
  [self setImage:image forState:UIControlStateNormal];
  // Without an image of its own, the highlighted state shows the normal image
  // darkened.
  [self setImage:(self.pressFeedbackDisabled ? image : nil)
        forState:UIControlStateHighlighted];
}

// Updates the image visibility based on the visibility of the button.
- (void)checkImageVisibility {
  if (!self.hidden && !self.currentImage) {
    [self updateSymbolImages];
    [self bringSubviewToFront:self.imageView];
    [self updateHighlight];
  }
}

// Updates the appearance of this ToolbarButton.
- (void)updateAppearance {
  [self updateVisibility];
  [self updateShape];
}

// Helper for `-updateAppearance`. Updates the visibility of this button based
// on the current state and the visibility mask.
- (void)updateVisibility {
  if (self.forceHidden) {
    [self updateHidden:YES];
    return;
  }
  BOOL isCurrentRegularRegular = IsRegularXRegularSizeClass(self);
  BOOL isCurrentCompactHeight =
      self.traitCollection.verticalSizeClass == UIUserInterfaceSizeClassCompact;
  BOOL isCurrentWideLayout = isCurrentRegularRegular || isCurrentCompactHeight;

  switch (self.visibilityMask) {
    case ToolbarButtonVisibility::kAlways:
      break;
    case ToolbarButtonVisibility::kRegularRegular:
      [self updateHidden:!isCurrentRegularRegular];
      break;
    case ToolbarButtonVisibility::kCompactWidth:
      [self updateHidden:isCurrentWideLayout];
      break;
    case ToolbarButtonVisibility::kWideLayout:
      [self updateHidden:!isCurrentWideLayout];
      break;
    case ToolbarButtonVisibility::kCompactHeight:
      [self updateHidden:!isCurrentCompactHeight];
      break;
  }
  [self checkImageVisibility];
}

// Updates `hidden`, skipping animations on iPhone Duo to work around a UIKit
// `UIStackView` bug that leaves hidden views' layers out of sync across
// size-class transitions.
// TODO(crbug.com/598464048): Remove once fixed in UIKit.
- (void)updateHidden:(BOOL)hidden {
  if (self.hidden == hidden) {
    return;
  }
  if (!IsDuoDevice()) {
    self.hidden = hidden;
    return;
  }
  [UIView performWithoutAnimation:^{
    self.hidden = hidden;
  }];
}

// Helper for `-updateAppearance`. Updates the shape of this button based on the
// current size class of the UI. In windows with compact width, the
// ToolbarButton should be square. Otherwise, they should be circular.
- (void)updateShape {
  if (_backgroundView) {
    ConfigureCornerRadiusForToolbarButtonContainer(_backgroundView,
                                                   self.traitCollection);
    [self updateMask];
  }
}

// Handles user interface style trait collection changes.
- (void)userInterfaceStyleDidChange {
  if (!_shadowAndBackgroundRemoved) {
    ConfigureShadowForToolbarElement(self);
  }
}

@end
