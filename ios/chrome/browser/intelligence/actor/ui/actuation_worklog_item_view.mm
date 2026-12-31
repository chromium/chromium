// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_item_view.h"

#import "base/check.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_accessory_view.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/markdown_formatter.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"

namespace {

using intelligence::actor::kSpacingLarge;
using intelligence::actor::kSpacingMedium;
using intelligence::actor::kSpacingSmall;
using intelligence::actor::kSpacingTiny;
using intelligence::actor::kTimelineGutterWidth;
using intelligence::actor::kTimelineLargeIndicatorSize;

const CGFloat kDashLength = 6.0;
const CGFloat kConnectorLineWidth = 2.0;
const CGFloat kDotBorderWidth = 2.0;
const CGFloat kDotSizeSimple = 8.0;
// Leading inset of freeform text, aligned with the leading edge of the large
// circle.
const CGFloat kFreeformLeadingInset =
    (kTimelineGutterWidth - kTimelineLargeIndicatorSize) / 2.0;

const CGFloat kIconSize = 16.0;
const CGFloat kCaretSize = 14.0;
const NSTimeInterval kAnimationDuration = 0.25;

// Kind of indicator displayed in the leading timeline gutter.
enum class IndicatorKind {
  // No indicator. Items without an indicator never draw connectors.
  kNone,
  // Small dot, with a border when the item is active.
  kSmallDot,
  // Large circle that can host an icon.
  kLargeCircle,
};

// Visual configuration derived from an `ActuationWorklogItemStyle`.
struct ItemStyleConfig {
  IndicatorKind indicator = IndicatorKind::kNone;
  // Whether the subtitle and icon are displayed.
  bool shows_details = false;
  // Whether the content is wrapped in a card container, which can host an
  // accessory item.
  bool is_card = false;
  // Whether the subtitle is full-width freeform text below the title row.
  // Connectors stop at the title row so they don't cross it.
  bool freeform_subtitle = false;
  // Leading inset of the content from the view's leading edge.
  CGFloat content_leading_inset = kTimelineGutterWidth;
  UIFont* title_font = nil;
  UIColor* title_color = nil;
  UIFont* subtitle_font =
      [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
  UIColor* subtitle_color = [UIColor colorNamed:kTextSecondaryColor];
};

// Returns the visual configuration for `style`. This is the single place where
// styles are mapped to their presentation.
ItemStyleConfig ConfigForStyle(ActuationWorklogItemStyle style) {
  UIFont* boldSubheadline =
      PreferredFontForTextStyle(UIFontTextStyleSubheadline, UIFontWeightBold);
  UIFont* body = [UIFont preferredFontForTextStyle:UIFontTextStyleBody];
  UIColor* primaryColor = [UIColor colorNamed:kTextPrimaryColor];

  switch (style) {
    case ActuationWorklogItemStyle::kSimple:
      return {
          .indicator = IndicatorKind::kSmallDot,
          .title_font =
              [UIFont preferredFontForTextStyle:UIFontTextStyleFootnote],
          .title_color = [UIColor colorNamed:kTextSecondaryColor],
      };
    case ActuationWorklogItemStyle::kLabeled:
      return {
          .indicator = IndicatorKind::kLargeCircle,
          .shows_details = true,
          .title_font = boldSubheadline,
          .title_color = primaryColor,
      };
    case ActuationWorklogItemStyle::kCard:
      return {
          .indicator = IndicatorKind::kLargeCircle,
          .shows_details = true,
          .is_card = true,
          .title_font = boldSubheadline,
          .title_color = primaryColor,
      };
    case ActuationWorklogItemStyle::kFreeform:
      // Freeform text aligns with the leading edge of the large circle.
      return {
          .content_leading_inset = kFreeformLeadingInset,
          .title_font = body,
          .title_color = primaryColor,
      };
    case ActuationWorklogItemStyle::kLabeledFreeform:
      return {
          .indicator = IndicatorKind::kLargeCircle,
          .shows_details = true,
          .freeform_subtitle = true,
          .content_leading_inset = kFreeformLeadingInset,
          .title_font = boldSubheadline,
          .title_color = primaryColor,
          .subtitle_font = body,
          .subtitle_color = primaryColor,
      };
  }
}

// Sets `text` on `label` in the label's font and color, rendered as Markdown
// if `is_markdown` is true.
void SetLabelText(UILabel* label, NSString* text, bool is_markdown) {
  NSString* safe_text = text ?: @"";
  label.attributedText =
      is_markdown
          ? AttributedStringFromMarkdown(safe_text, label.font, label.textColor,
                                         MarkdownLinkStyle::kBoldTextOnly)
          : [[NSAttributedString alloc]
                initWithString:safe_text
                    attributes:@{
                      NSFontAttributeName : label.font,
                      NSForegroundColorAttributeName : label.textColor,
                    }];
}

}  // namespace

@implementation ActuationWorklogItemView {
  UIView* _dotView;
  UIImageView* _iconView;
  UILabel* _titleLabel;
  UILabel* _subtitleLabel;
  UIImageView* _caretImageView;
  UIStackView* _titleStackView;
  UIStackView* _mainRowStack;
  UIView* _bottomBufferView;
  UITapGestureRecognizer* _tapGestureRecognizer;

  ActuationWorklogAccessoryView* _accessoryCardView;

  NSLayoutConstraint* _dotSizeConstraint;
  NSLayoutConstraint* _bottomBufferHeightConstraint;
  NSLayoutConstraint* _mainRowLeadingConstraint;

  ActuationWorklogItem* _item;
  ItemStyleConfig _config;
  CAShapeLayer* _connectorLayer;
}

- (instancetype)init {
  self = [super initWithFrame:CGRectZero];
  if (self) {
    self.clipsToBounds = YES;
    _connectorVisibility = ActuationWorklogConnectorVisibility::kNone;
    _current = YES;

    [self setupSubviews];
    [self setupConstraints];
  }
  return self;
}

- (void)configureWithItem:(ActuationWorklogItem*)item {
  CHECK(item);
  _item = item;
  _config = ConfigForStyle(item.style);

  [self updateFontsAndColors];
  [self updateContent];
  [self updateCardStyleAndLayout];
  [self updateDotAppearance];
  [self setNeedsLayout];
}

- (void)setCurrent:(BOOL)current {
  if (_current == current) {
    return;
  }
  _current = current;
  if (_item) {
    [self updateDotAppearance];
  }
}

- (void)setConnectorVisibility:
    (ActuationWorklogConnectorVisibility)connectorVisibility {
  if (_connectorVisibility != connectorVisibility) {
    _connectorVisibility = connectorVisibility;
    [self setNeedsLayout];
  }
}

- (void)setCollapsible:(BOOL)collapsible {
  if (_collapsible == collapsible) {
    return;
  }
  _collapsible = collapsible;
  _caretImageView.hidden = !collapsible;
  _tapGestureRecognizer.enabled = collapsible;
  if (collapsible) {
    [self applyCaretTransformAnimated:NO];
  }
  [self updateTitleAccessibility];
}

- (void)setCollapsed:(BOOL)collapsed {
  [self setCollapsed:collapsed animated:NO];
}

- (void)setCollapsed:(BOOL)collapsed animated:(BOOL)animated {
  _collapsed = collapsed;
  [self applyCaretTransformAnimated:animated];
  [self updateTitleAccessibility];
}

#pragma mark - Actions

- (void)handleTap:(UITapGestureRecognizer*)sender {
  if (!_collapsible) {
    return;
  }
  [self.delegate worklogItemViewDidTapItem:self];
}

- (void)handleAccessoryTap:(ActuationWorklogAccessoryView*)sender {
  [self.delegate worklogItemView:self didTapAccessoryItem:sender.accessoryItem];
}

#pragma mark - UIView

- (void)layoutSubviews {
  [super layoutSubviews];
  // Adjust layers since CGColor does not automatically update when the system
  // switches between light and dark modes.
  UIColor* grey400 = [UIColor colorNamed:kGrey400Color];
  _connectorLayer.strokeColor = grey400.CGColor;
  _dotView.layer.borderColor = grey400.CGColor;
  [self updateConnectorPath];
}

- (void)didMoveToSuperview {
  [super didMoveToSuperview];
  // Force layout when attached to a superview to ensure the connector phase
  // is correctly calculated using the parent container's coordinate space.
  [self setNeedsLayout];
}

#pragma mark - Private

// Tells VoiceOver that the title of a collapsible item is a button, and whether
// it expands or collapses the worklog.
- (void)updateTitleAccessibility {
  if (!self.collapsible) {
    _titleLabel.accessibilityTraits &= ~UIAccessibilityTraitButton;
    _titleLabel.accessibilityExpandedStatus =
        UIAccessibilityExpandedStatusUnsupported;
    return;
  }
  _titleLabel.accessibilityTraits |= UIAccessibilityTraitButton;
  _titleLabel.accessibilityExpandedStatus =
      self.collapsed ? UIAccessibilityExpandedStatusCollapsed
                     : UIAccessibilityExpandedStatusExpanded;
}

// Updates the connector line's shape path and dash phase alignment.
- (void)updateConnectorPath {
  BOOL hasTopLine =
      (_connectorVisibility == ActuationWorklogConnectorVisibility::kBoth ||
       _connectorVisibility == ActuationWorklogConnectorVisibility::kTop);
  BOOL hasBottomLine =
      !_config.freeform_subtitle &&
      (_connectorVisibility == ActuationWorklogConnectorVisibility::kBottom ||
       _connectorVisibility == ActuationWorklogConnectorVisibility::kBoth);
  // Connectors link indicators, so items without one never draw a connector.
  // Clears the path rather than drawing a zero-length one when no line shows.
  if ((!hasTopLine && !hasBottomLine) ||
      _config.indicator == IndicatorKind::kNone) {
    _connectorLayer.path = nil;
    return;
  }
  // TODO(crbug.com/550337643): This needs to be adjusted for RTL so that the
  // dashed lines are positioned at the end instead of the start.
  CGFloat lineCenterX = kTimelineGutterWidth / 2.0;

  CGFloat start = hasTopLine ? 0.0 : _dotView.center.y;
  CGFloat end = hasBottomLine ? self.bounds.size.height : _dotView.center.y;

  // Adjust dash phase to align with the parent container coordinate space
  // so that dashes across cells connect seamlessly without overlaps.
  UIView* parent = self.superview;
  if (parent) {
    CGPoint originInParent = [self convertPoint:CGPointZero toView:parent];
    CGFloat patternLength = kDashLength * 2;
    _connectorLayer.lineDashPhase =
        fmod(originInParent.y + start, patternLength);
  }

  UIBezierPath* path = [UIBezierPath bezierPath];
  [path moveToPoint:CGPointMake(lineCenterX, start)];
  [path addLineToPoint:CGPointMake(lineCenterX, end)];
  _connectorLayer.path = path.CGPath;
}

// Instantiates and adds all subviews and layout stack hierarchies.
- (void)setupSubviews {
  _connectorLayer = [CAShapeLayer layer];
  _connectorLayer.strokeColor = [UIColor colorNamed:kGrey400Color].CGColor;
  _connectorLayer.lineWidth = kConnectorLineWidth;
  _connectorLayer.lineDashPattern = @[ @(kDashLength), @(kDashLength) ];
  [self.layer insertSublayer:_connectorLayer atIndex:0];

  _dotView = [[UIView alloc] init];
  _dotView.translatesAutoresizingMaskIntoConstraints = NO;
  _dotView.clipsToBounds = YES;
  _dotView.layer.borderColor = [UIColor colorNamed:kGrey400Color].CGColor;
  [self addSubview:_dotView];

  _iconView = [[UIImageView alloc] init];
  _iconView.contentMode = UIViewContentModeScaleAspectFit;
  _iconView.translatesAutoresizingMaskIntoConstraints = NO;
  _iconView.tintColor = [UIColor colorNamed:kGrey600Color];
  _iconView.isAccessibilityElement = NO;
  [_dotView addSubview:_iconView];

  _mainRowStack = [[UIStackView alloc] init];
  _mainRowStack.axis = UILayoutConstraintAxisVertical;
  _mainRowStack.layoutMarginsRelativeArrangement = YES;
  // Margins provide fixed internal padding; allowing safe-area insetting causes
  // a layout feedback loop when the sheet is translated through the bottom safe
  // area during fullscreen transitions.
  _mainRowStack.insetsLayoutMarginsFromSafeArea = NO;
  _mainRowStack.clipsToBounds = YES;
  _mainRowStack.translatesAutoresizingMaskIntoConstraints = NO;
  [self addSubview:_mainRowStack];

  _titleLabel = [[UILabel alloc] init];
  _titleLabel.numberOfLines = 0;
  _titleLabel.adjustsFontForContentSizeCategory = YES;
  _titleLabel.translatesAutoresizingMaskIntoConstraints = NO;

  _caretImageView = [[UIImageView alloc] init];
  _caretImageView.contentMode = UIViewContentModeScaleAspectFit;
  _caretImageView.image =
      SymbolTemplateWithPointSize(SymbolChevronDown, kCaretSize);
  _caretImageView.tintColor = [UIColor colorNamed:kTextSecondaryColor];
  _caretImageView.translatesAutoresizingMaskIntoConstraints = NO;
  _caretImageView.hidden = YES;
  // The title tells whether the item is expanded.
  _caretImageView.isAccessibilityElement = NO;
  [_caretImageView setContentHuggingPriority:UILayoutPriorityRequired
                                     forAxis:UILayoutConstraintAxisHorizontal];

  _titleStackView = [[UIStackView alloc]
      initWithArrangedSubviews:@[ _titleLabel, _caretImageView ]];
  _titleStackView.alignment = UIStackViewAlignmentCenter;
  _titleStackView.spacing = kSpacingTiny;
  _titleStackView.layoutMarginsRelativeArrangement = YES;
  _titleStackView.insetsLayoutMarginsFromSafeArea = NO;
  _titleStackView.translatesAutoresizingMaskIntoConstraints = NO;
  [_mainRowStack addArrangedSubview:_titleStackView];

  _subtitleLabel = [[UILabel alloc] init];
  _subtitleLabel.numberOfLines = 0;
  _subtitleLabel.adjustsFontForContentSizeCategory = YES;
  _subtitleLabel.translatesAutoresizingMaskIntoConstraints = NO;
  [_mainRowStack addArrangedSubview:_subtitleLabel];

  _accessoryCardView = [[ActuationWorklogAccessoryView alloc] init];
  _accessoryCardView.translatesAutoresizingMaskIntoConstraints = NO;
  [_accessoryCardView addTarget:self
                         action:@selector(handleAccessoryTap:)
               forControlEvents:UIControlEventTouchUpInside];
  [_mainRowStack addArrangedSubview:_accessoryCardView];

  _bottomBufferView = [[UIView alloc] init];
  _bottomBufferView.translatesAutoresizingMaskIntoConstraints = NO;
  _bottomBufferView.hidden = YES;
  [self addSubview:_bottomBufferView];

  _tapGestureRecognizer =
      [[UITapGestureRecognizer alloc] initWithTarget:self
                                              action:@selector(handleTap:)];
  _tapGestureRecognizer.enabled = NO;
  [self addGestureRecognizer:_tapGestureRecognizer];
}

// Setup layout constraints.
- (void)setupConstraints {
  _dotSizeConstraint =
      [_dotView.widthAnchor constraintEqualToConstant:kDotSizeSimple];

  // Center dot within the gutter, and align with the title label.
  [NSLayoutConstraint activateConstraints:@[
    [_dotView.centerXAnchor constraintEqualToAnchor:self.leadingAnchor
                                           constant:kTimelineGutterWidth / 2.0],
    [_dotView.centerYAnchor constraintEqualToAnchor:_titleLabel.centerYAnchor],
    [_dotView.heightAnchor constraintEqualToAnchor:_dotView.widthAnchor],
    _dotSizeConstraint,
  ]];

  NSDirectionalEdgeInsets insets = NSDirectionalEdgeInsetsMake(
      kSpacingTiny, kTimelineGutterWidth, kSpacingTiny, kSpacingLarge);
  _mainRowLeadingConstraint =
      [_mainRowStack.leadingAnchor constraintEqualToAnchor:self.leadingAnchor
                                                  constant:insets.leading];
  [NSLayoutConstraint activateConstraints:@[
    [_mainRowStack.topAnchor constraintEqualToAnchor:self.topAnchor
                                            constant:insets.top],
    _mainRowLeadingConstraint,
    [_mainRowStack.trailingAnchor constraintEqualToAnchor:self.trailingAnchor
                                                 constant:-insets.trailing],

    [_bottomBufferView.topAnchor
        constraintEqualToAnchor:_mainRowStack.bottomAnchor],
    [_bottomBufferView.leadingAnchor
        constraintEqualToAnchor:_mainRowStack.leadingAnchor],
    [_bottomBufferView.trailingAnchor
        constraintEqualToAnchor:_mainRowStack.trailingAnchor],
  ]];
  NSLayoutConstraint* bottomConstraint =
      [_bottomBufferView.bottomAnchor constraintEqualToAnchor:self.bottomAnchor
                                                     constant:-insets.bottom];
  bottomConstraint.priority = UILayoutPriorityDefaultHigh - 1;
  bottomConstraint.active = YES;

  _bottomBufferHeightConstraint =
      [_bottomBufferView.heightAnchor constraintEqualToConstant:0.0];
  _bottomBufferHeightConstraint.active = YES;

  AddSquareConstraints(_caretImageView, kCaretSize);
  AddSameCenterConstraints(_iconView, _dotView);
  AddSquareConstraints(_iconView, kIconSize);
}

// Updates the string and images of subviews along with their visibility.
- (void)updateContent {
  // Freeform text comes from the model, so it's formatted as Markdown. Other
  // text is shown as is.
  SetLabelText(_titleLabel, _item.title,
               _item.style == ActuationWorklogItemStyle::kFreeform);

  BOOL showSubtitle = _config.shows_details && _item.subtitle.length > 0;
  _subtitleLabel.hidden = !showSubtitle;
  SetLabelText(_subtitleLabel, showSubtitle ? _item.subtitle : nil,
               _config.freeform_subtitle);

  BOOL hasIcon = _config.shows_details && _item.icon;
  _iconView.image =
      hasIcon ? [_item.icon
                    imageWithRenderingMode:UIImageRenderingModeAlwaysTemplate]
              : nil;
  _iconView.hidden = !hasIcon;

  BOOL showAccessory = _config.is_card && _item.accessoryItem;
  _accessoryCardView.hidden = !showAccessory;
  if (showAccessory) {
    [_accessoryCardView configureWithAccessoryItem:_item.accessoryItem];
  }
}

// Updates constraints values and spacing based on the view style.
- (void)updateCardStyleAndLayout {
  self.backgroundColor = [UIColor clearColor];
  _mainRowLeadingConstraint.constant = _config.content_leading_inset;

  BOOL isCard = _config.is_card;
  _mainRowStack.backgroundColor =
      isCard ? [UIColor colorNamed:kSecondaryBackgroundColor]
             : [UIColor clearColor];
  _mainRowStack.layer.cornerRadius = isCard ? kSpacingLarge : 0.0;

  CGFloat verticalPadding = isCard ? kSpacingMedium : kSpacingSmall;
  CGFloat horizontalPadding = isCard ? kSpacingLarge : 0.0;
  _mainRowStack.layoutMargins = UIEdgeInsetsMake(
      verticalPadding, horizontalPadding, verticalPadding, horizontalPadding);

  CGFloat spacing = isCard ? kSpacingSmall : kSpacingTiny;
  [_mainRowStack setCustomSpacing:spacing afterView:_titleLabel];
  if (isCard && _item.accessoryItem) {
    [_mainRowStack setCustomSpacing:kSpacingMedium afterView:_subtitleLabel];
  }

  // Keeps the title row in the timeline while a freeform subtitle spans from
  // the content's leading edge.
  BOOL freeformSubtitle = _config.freeform_subtitle;
  CGFloat titleIndent =
      freeformSubtitle ? kTimelineGutterWidth - _config.content_leading_inset
                       : 0.0;
  _titleStackView.directionalLayoutMargins =
      NSDirectionalEdgeInsetsMake(0.0, titleIndent, 0.0, 0.0);
  [_mainRowStack
      setCustomSpacing:freeformSubtitle ? kSpacingMedium
                                        : UIStackViewSpacingUseDefault
             afterView:_titleStackView];
}

// Updates the font and color based on the view style.
- (void)updateFontsAndColors {
  _titleLabel.font = _config.title_font;
  _titleLabel.textColor = _config.title_color;
  _subtitleLabel.font = _config.subtitle_font;
  _subtitleLabel.textColor = _config.subtitle_color;
}

// Updates the indicator's visibility, size and colors based on its kind and
// whether the item is current.
- (void)updateDotAppearance {
  UIColor* backgroundColor = nil;
  CGFloat dotSize = 0.0;
  CGFloat borderWidth = 0.0;

  switch (_config.indicator) {
    case IndicatorKind::kNone:
      break;
    case IndicatorKind::kSmallDot: {
      BOOL current = self.current;
      backgroundColor = current ? [UIColor colorNamed:kSolidWhiteColor]
                                : [UIColor colorNamed:kGrey400Color];
      dotSize = current ? (kDotSizeSimple + kDotBorderWidth) : kDotSizeSimple;
      borderWidth = current ? kDotBorderWidth : 0.0;
      break;
    }
    case IndicatorKind::kLargeCircle:
      backgroundColor = [UIColor colorNamed:kGrey200Color];
      dotSize = kTimelineLargeIndicatorSize;
      break;
  }

  _dotView.hidden = (_config.indicator == IndicatorKind::kNone);
  _dotView.backgroundColor = backgroundColor;
  _dotView.layer.cornerRadius = dotSize / 2.0;
  _dotView.layer.borderWidth = borderWidth;
  _dotSizeConstraint.constant = dotSize;
}

- (void)setBottomBufferHeight:(CGFloat)bottomBufferHeight {
  if (_bottomBufferHeight == bottomBufferHeight) {
    return;
  }
  _bottomBufferHeight = bottomBufferHeight;
  _bottomBufferHeightConstraint.constant = bottomBufferHeight;
  _bottomBufferView.hidden = (bottomBufferHeight == 0.0);
  [self setNeedsLayout];
}

// Computes and applies the target rotation transform to the caret image view.
- (void)applyCaretTransformAnimated:(BOOL)animated {
  // TODO(crbug.com/550337643): Adjust for RTL.
  CGAffineTransform targetTransform =
      _collapsed ? CGAffineTransformMakeRotation(-M_PI_2)
                 : CGAffineTransformIdentity;
  if (animated) {
    UIImageView* caretImageView = _caretImageView;
    [UIView animateWithDuration:kAnimationDuration
                     animations:^{
                       caretImageView.transform = targetTransform;
                     }];
  } else {
    _caretImageView.transform = targetTransform;
  }
}

@end
