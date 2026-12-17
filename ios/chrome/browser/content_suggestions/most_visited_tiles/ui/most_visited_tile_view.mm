// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tile_view.h"

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/strings/sys_string_conversions.h"
#import "components/favicon_base/fallback_icon_style.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/ui/magic_stack_module_content_view_delegate.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/public/most_visited_tiles_constants.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_item.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tiles_commands.h"
#import "ios/chrome/browser/content_suggestions/public/content_suggestions_constants.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_actions_provider.h"
#import "ios/chrome/browser/favicon/ui_bundled/favicon_attributes_with_payload.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_feature.h"
#import "ios/chrome/browser/ntp/ui/theme/new_tab_page_color_palette.h"
#import "ios/chrome/browser/ntp/ui/theme/new_tab_page_trait.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/favicon/favicon_view.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "skia/ext/skia_utils_ios.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// The width of a Most Visited Tile's favicon.
constexpr CGFloat kMostVisitedFaviconWidth = 24.0;

// Insets applied to the tile's bounds to pad the context menu preview path.
constexpr CGFloat kContextMenuPreviewHorizontalInset = -2.0;
constexpr CGFloat kContextMenuPreviewVerticalInset = -12.0;

// Corner radius of the context menu preview path.
constexpr CGFloat kContextMenuPreviewCornerRadius = 12.0;

}  // namespace

@interface MostVisitedTileView ()

// Command handler for actions.
@property(nonatomic, weak) id<MostVisitedTilesCommands> commandHandler;

@end

@implementation MostVisitedTileView {
  UIStackView* _stackView;
  // The icon for the AIM tile.
  UIImageView* _aimIconView;
  // Rounded backdrop displayed behind the tile while its context menu is open.
  UIView* _contextMenuHighlightView;
}

@synthesize configuration = _configuration;

- (instancetype)initWithFrame:(CGRect)frame {
  self = [super initWithFrame:frame
                     tileType:ContentSuggestionsTileType::kMostVisited];
  if (self) {
    self.imageContainerView.layer.cornerRadius =
        MostVisitedIconContainerCornerRadius();
    self.imageContainerView.layer.masksToBounds = NO;
    self.imageContainerView.clipsToBounds = YES;
    if (IsNewTabPageUICleanupEnabled()) {
      self.titleLabel.numberOfLines = 1;
    }
    if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsModule) {
      self.imageContainerView.backgroundColor = UIColor.clearColor;
      self.titleLabel.numberOfLines = 1;
    }

    _stackView = [self createStackView];
    [_stackView addArrangedSubview:self.imageContainerView];
    [_stackView addArrangedSubview:self.titleLabel];

    [NSLayoutConstraint activateConstraints:@[
      [self.imageContainerView.widthAnchor
          constraintEqualToConstant:MostVisitedIconContainerSize()],
      [self.imageContainerView.heightAnchor
          constraintEqualToAnchor:self.imageContainerView.widthAnchor],
    ]];

    [self addSubview:_stackView];
    AddSameConstraints(_stackView, self);

    _faviconView = [[FaviconView alloc] init];
    _faviconView.font = [UIFont systemFontOfSize:22];
    _faviconView.translatesAutoresizingMaskIntoConstraints = NO;
    [NSLayoutConstraint activateConstraints:@[
      [_faviconView.heightAnchor
          constraintEqualToConstant:GetAimButtonRefactorArm() ==
                                            AimButtonRefactorArm::kAimAsModule
                                        ? kMostVisitedFaviconWidth
                                        : kMagicStackFaviconWidth],
      [_faviconView.widthAnchor
          constraintEqualToAnchor:_faviconView.heightAnchor],
    ]];

    [self addSubview:_faviconView];
    AddSameCenterConstraints(_faviconView, self.imageContainerView);
    [self registerViewForTraitChanges];
  }
  return self;
}

- (instancetype)initWithConfiguration:(MostVisitedItem*)config {
  self = [self initWithFrame:CGRectZero];
  if (self) {
    [self setConfiguration:config];
  }
  return self;
}

#pragma mark - Public

- (void)configureAsAIMTileWithTitle:(NSString*)title
                               icon:(UIImage*)icon
                 accessibilityLabel:(NSString*)accessibilityLabel {
  CHECK_EQ(GetAimButtonRefactorArm(), AimButtonRefactorArm::kAimAsModule);
  _faviconView.hidden = YES;
  [self configureAIMIconViewWithImage:icon];
  self.titleLabel.text = title;
  self.accessibilityLabel = accessibilityLabel;
}

#pragma mark - ContentSuggestionsTileView

- (void)setTitleSpacing:(CGFloat)size {
  if (size == _stackView.spacing) {
    return;
  }
  _stackView.spacing = size;
}

#pragma mark - UIContentView

- (void)setConfiguration:(id<UIContentConfiguration>)config {
  if (![config isKindOfClass:MostVisitedItem.class]) {
    return;
  }
  MostVisitedItem* item = base::apple::ObjCCastStrict<MostVisitedItem>(config);
  BOOL hasPreviousItem = _configuration;
  _configuration = [item copy];
  // Update the layout according to `item`.
  [self applyBackgroundColors];

  if (item.isPinned) {
    self.titleLabel.attributedText = [self pinnedTitle:item.title];
    self.accessibilityLabel = l10n_util::GetNSStringF(
        IDS_IOS_CONTENT_SUGGESTIONS_PIN_SITE_ACCESSIBILITY_LABEL,
        base::SysNSStringToUTF16(item.title));
  } else {
    self.titleLabel.text = item.title;
    self.accessibilityLabel = item.title;
  }
  _commandHandler = item.commandHandler;
  self.isAccessibilityElement = item;
  self.accessibilityTraits =
      item ? UIAccessibilityTraitButton : UIAccessibilityTraitNone;
  self.actionsProvider = item.actionsProvider;
  if (item) {
    if (item.source == ntp_tiles::TileSource::AI_MODE) {
      [self configureAIMIconViewWithImage:item.attributes.faviconImage];
    } else {
      _faviconView.hidden = NO;
      _aimIconView.hidden = YES;
      [_faviconView configureWithAttributes:item.attributes];
    }
    if (!hasPreviousItem) {
      [self addInteraction:[[UIContextMenuInteraction alloc]
                               initWithDelegate:self]];
    }
  } else {
    // If there is no config, then this is a placeholder tile.
    _faviconView.hidden = NO;
    _aimIconView.hidden = YES;
    self.titleLabel.backgroundColor = [UIColor colorNamed:kGrey100Color];
    if (hasPreviousItem) {
      for (id<UIInteraction> interaction in self.interactions) {
        [self removeInteraction:interaction];
      }
    }
  }
  // Update gesture recognizer.
  if (self.tapRecognizer) {
    [self removeGestureRecognizer:self.tapRecognizer];
  }
  UITapGestureRecognizer* tapRecognizer = [[UITapGestureRecognizer alloc]
      initWithTarget:item.commandHandler
              action:@selector(mostVisitedTileTapped:)];
  self.tapRecognizer = tapRecognizer;
  [self addGestureRecognizer:tapRecognizer];
  tapRecognizer.enabled = YES;
}

#pragma mark - UIAccessibilityAction

- (NSArray<UIAccessibilityCustomAction*>*)accessibilityCustomActions {
  MostVisitedItem* item = [self mostVisitedItem];
  id<ContentSuggestionsActionsProvider> actionsProvider = self.actionsProvider;
  return item && actionsProvider
             ? [actionsProvider accessibilityCustomActionsForItem:item
                                                         fromView:self]
             : @[];
}

#pragma mark - UIContextMenuInteractionDelegate

- (UIContextMenuConfiguration*)contextMenuInteraction:
                                   (UIContextMenuInteraction*)interaction
                       configurationForMenuAtLocation:(CGPoint)location {
  NSArray<UIMenuElement*>* elements = [self.actionsProvider
      defaultContextMenuElementsForItem:[self mostVisitedItem]
                               fromView:self];
  UIContextMenuActionProvider actionProvider =
      ^(NSArray<UIMenuElement*>* suggestedActions) {
        return [UIMenu menuWithTitle:@"" children:elements];
      };
  return
      [UIContextMenuConfiguration configurationWithIdentifier:nil
                                              previewProvider:nil
                                               actionProvider:actionProvider];
}

- (UITargetedPreview*)contextMenuInteraction:
                          (UIContextMenuInteraction*)interaction
                               configuration:
                                   (UIContextMenuConfiguration*)configuration
       highlightPreviewForItemWithIdentifier:(id<NSCopying>)identifier {
  return [self contextMenuTargetedPreview];
}

- (UITargetedPreview*)contextMenuInteraction:
                          (UIContextMenuInteraction*)interaction
                               configuration:
                                   (UIContextMenuConfiguration*)configuration
       dismissalPreviewForItemWithIdentifier:(id<NSCopying>)identifier {
  return [self contextMenuTargetedPreview];
}

- (void)contextMenuInteraction:(UIContextMenuInteraction*)interaction
    willDisplayMenuForConfiguration:(UIContextMenuConfiguration*)configuration
                           animator:
                               (id<UIContextMenuInteractionAnimating>)animator {
  UIView* highlightView = [[UIView alloc] init];
  highlightView.translatesAutoresizingMaskIntoConstraints = NO;
  // TODO(crbug.com/597857061): Adapt highlight color to NTP background
  // customization.
  highlightView.backgroundColor =
      [UIColor colorNamed:kGroupedSecondaryBackgroundColor];
  highlightView.layer.cornerRadius = kContextMenuPreviewCornerRadius;
  [self insertSubview:highlightView atIndex:0];
  AddSameConstraintsWithInsets(
      highlightView, self,
      NSDirectionalEdgeInsetsMake(kContextMenuPreviewVerticalInset,
                                  kContextMenuPreviewHorizontalInset,
                                  kContextMenuPreviewVerticalInset,
                                  kContextMenuPreviewHorizontalInset));
  // Lay out before animating alpha so the backdrop does not animate from
  // `CGRectZero`.
  [self layoutIfNeeded];
  _contextMenuHighlightView = highlightView;

  if (animator) {
    highlightView.alpha = 0.0;
    [animator addAnimations:^{
      highlightView.alpha = 1.0;
    }];
  }
}

- (void)contextMenuInteraction:(UIContextMenuInteraction*)interaction
       willEndForConfiguration:(UIContextMenuConfiguration*)configuration
                      animator:(id<UIContextMenuInteractionAnimating>)animator {
  [_contextMenuHighlightView removeFromSuperview];
  _contextMenuHighlightView = nil;
}

#pragma mark - NewTabPageColorUpdating

- (void)applyBackgroundColors {
  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsModule) {
    return;
  }
  NewTabPageColorPalette* colorPalette =
      [self.traitCollection objectForNewTabPageTrait];
  // Favicon monogram will only be applied if defaultBackgroundColor is set.
  MostVisitedItem* configuration = [self mostVisitedItem];
  if (configuration.source == ntp_tiles::TileSource::AI_MODE) {
    _aimIconView.tintColor = [UIColor colorNamed:kTextPrimaryColor];
  } else {
    if (configuration.attributes.defaultBackgroundColor) {
      if (colorPalette) {
        // If a color palette is available, apply its tint and background
        // colors to the attributes while preserving the other attributes.
        configuration.attributes = [FaviconAttributesWithPayload
            attributesWithMonogram:configuration.attributes.monogramString
                         textColor:colorPalette.secondaryCellColor
                   backgroundColor:colorPalette.monogramColor
            defaultBackgroundColor:configuration.attributes
                                       .defaultBackgroundColor];
      } else {
        // If no color palette is available, fall back to default icon style
        // colors.
        std::unique_ptr<favicon_base::FallbackIconStyle> default_icon_style =
            std::make_unique<favicon_base::FallbackIconStyle>();

        configuration.attributes = [FaviconAttributesWithPayload
            attributesWithMonogram:configuration.attributes.monogramString
                         textColor:skia::UIColorFromSkColor(
                                       default_icon_style->text_color)
                   backgroundColor:skia::UIColorFromSkColor(
                                       default_icon_style->background_color)
            defaultBackgroundColor:default_icon_style->
                                   is_default_background_color];
      }
    }

    // Update the favicon view with the new attributes.
    [self.faviconView configureWithAttributes:configuration.attributes];
  }

  if (colorPalette) {
    self.imageContainerView.backgroundColor = IsNewTabPageUICleanupEnabled()
                                                  ? colorPalette.primaryColor
                                                  : colorPalette.tertiaryColor;
  } else {
    self.imageContainerView.backgroundColor =
        [UIColor colorNamed:IsNewTabPageUICleanupEnabled()
                                ? kNTPRedesignTileBackgroundColor
                                : kGrey100Color];
  }
}

#pragma mark - Private

// Configures `_aimIconView` with `image` and hides `_faviconView`.
- (void)configureAIMIconViewWithImage:(UIImage*)image {
  AimButtonRefactorArm arm = GetAimButtonRefactorArm();
  CHECK(arm == AimButtonRefactorArm::kAimAsMvt ||
        arm == AimButtonRefactorArm::kAimAsModule);
  if (!_aimIconView) {
    _aimIconView = [[UIImageView alloc] init];
    _aimIconView.translatesAutoresizingMaskIntoConstraints = NO;
    _aimIconView.contentMode = UIViewContentModeScaleAspectFit;
    AddSquareConstraints(_aimIconView, kMostVisitedAimIconSize);
    [self addSubview:_aimIconView];
    AddSameCenterConstraints(_aimIconView, self.imageContainerView);
  }
  _aimIconView.hidden = NO;
  _aimIconView.image = image;
  _aimIconView.tintColor = [UIColor colorNamed:kTextPrimaryColor];
}

// Returns the `MostVisitedItem` casted `self.configuration`.
- (MostVisitedItem*)mostVisitedItem {
  return base::apple::ObjCCastStrict<MostVisitedItem>(self.configuration);
}

// Registers a list of UITraits to observe and invokes the
// `applyBackgroundColors` function whenever one of the observed trait's values
// change.
- (void)registerViewForTraitChanges {
  [self registerForTraitChanges:@[ NewTabPageTrait.class ]
                     withAction:@selector(applyBackgroundColors)];
}

// Returns an attributed string prepended by the "pin" symbol. Helper method to
// create the title label for pinned tiles.
- (NSAttributedString*)pinnedTitle:(NSString*)title {
  UIImageSymbolConfiguration* symbolConfig = [UIImageSymbolConfiguration
      configurationWithFont:self.titleLabel.font
                      scale:UIImageSymbolScaleSmall];
  NSTextAttachment* attachment = [[NSTextAttachment alloc] init];
  UIImage* originalSymbolImage =
      SymbolWithConfiguration(SymbolPin, symbolConfig);
  attachment.image = [originalSymbolImage
      imageWithRenderingMode:UIImageRenderingModeAlwaysTemplate];
  NSAttributedString* symbolString =
      [NSAttributedString attributedStringWithAttachment:attachment];
  NSMutableAttributedString* attributedString =
      [[NSMutableAttributedString alloc] initWithAttributedString:symbolString];
  [attributedString
      appendAttributedString:[[NSAttributedString alloc] initWithString:title]];
  return attributedString;
}

// Returns a transparent targeted preview for the tile's context menu so UIKit
// does not fade an opaque platter across its slower dismissal spring, while
// preserving the padded `visiblePath` around the tile.
- (UITargetedPreview*)contextMenuTargetedPreview {
  // `UITargetedPreview` requires a window; `nil` falls back to UIKit's default
  // preview/fade-out (not "no preview").
  if (!self.window) {
    return nil;
  }

  UIPreviewParameters* previewParameters = [[UIPreviewParameters alloc] init];
  previewParameters.backgroundColor = [UIColor clearColor];
  previewParameters.shadowPath = [UIBezierPath bezierPath];
  CGRect previewPath =
      CGRectInset(self.bounds, kContextMenuPreviewHorizontalInset,
                  kContextMenuPreviewVerticalInset);
  previewParameters.visiblePath =
      [UIBezierPath bezierPathWithRoundedRect:previewPath
                                 cornerRadius:kContextMenuPreviewCornerRadius];
  return [[UITargetedPreview alloc] initWithView:self
                                      parameters:previewParameters];
}

- (UIStackView*)createStackView {
  UIStackView* stackView = [[UIStackView alloc] init];
  stackView.translatesAutoresizingMaskIntoConstraints = NO;
  stackView.axis = UILayoutConstraintAxisVertical;
  stackView.spacing = MostVisitedIconTitleSpacing();
  stackView.alignment = UIStackViewAlignmentCenter;
  stackView.distribution = UIStackViewDistributionFill;
  return stackView;
}

@end
