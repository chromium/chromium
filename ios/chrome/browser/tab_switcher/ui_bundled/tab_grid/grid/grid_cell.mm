// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_cell.h"

#import <optional>
#import <ostream>

#import "base/check.h"
#import "base/check_op.h"
#import "base/debug/dump_without_crashing.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/elements/extended_touch_target_button.h"
#import "ios/chrome/browser/shared/ui/elements/top_aligned_image_view.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/color_palette/tab_group_color_palette.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/tab_actuation_overlay_view.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/grid_empty_thumbnail_view.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// The size of symbol icons.
constexpr NSInteger kIconSymbolPointSize = 13;

// Scale of activity indicator replacing fav icon when active.
const CGFloat kIndicatorScale = 0.75;

// Inset between the snapshot view and the cell.
const CGFloat kSnapshotInset = 4.0f;


// Returns the accessibility identifier to set on a GridCell when positioned at
// the given index.
NSString* GridCellAccessibilityIdentifier(NSUInteger index) {
  return [NSString stringWithFormat:@"%@%lu", kGridCellIdentifierPrefix, index];
}

// Returns the accessibility identifier to set on the snapshot view when
// positioned at the given index.
NSString* GridCellSnapshotAccessibilityIdentifier(NSUInteger index) {
  return [NSString
      stringWithFormat:@"%@%lu", kGridCellSnapshotIdentifierPrefix, index];
}

}  // namespace

@interface GridCell ()

// Header height of the cell.
@property(nonatomic, strong) NSLayoutConstraint* topBarHeightConstraint;
// Visual components of the cell.
@property(nonatomic, weak) UIView* topBar;
@property(nonatomic, weak) UIImageView* iconView;
@property(nonatomic, weak) TopAlignedImageView* snapshotView;
@property(nonatomic, weak) UILabel* titleLabel;
@property(nonatomic, weak) UIImageView* closeIconView;
@property(nonatomic, weak) UIImageView* selectIconView;
@property(nonatomic, weak) UIActivityIndicatorView* activityIndicator;
@property(nonatomic, weak) UIActivityIndicatorView* snapshotActivityIndicator;
// Since the close icon dimensions are smaller than the recommended tap target
// size, use an overlaid tap target button.
@property(nonatomic, weak) UIButton* closeTapTargetButton;
@property(nonatomic, weak) UIView* border;
// Whether or not the cell is currently displaying an editing state.
@property(nonatomic, readonly) BOOL isInSelectionMode;
@property(nonatomic, weak) GridEmptyThumbnailView* emptyView;
// UI elements for highlighted state.
// Container for the cell's contents to enable shrinking transform.
@property(nonatomic, strong) UIView* containerView;
// Horizontal constraints for `containerView`.
@property(nonatomic, strong) NSLayoutConstraint* containerLeadingConstraint;
@property(nonatomic, strong) NSLayoutConstraint* containerTrailingConstraint;
// Background view to show while cell is highlighted.
@property(nonatomic, strong) UIView* groupingBackgroundView;
// Dimming view over the cell contents while cell is highlighted.
@property(nonatomic, strong) UIView* dimmingView;
// The trait change registration object for system trait changes.
@property(nonatomic, strong) id<UITraitChangeRegistration> traitRegistration;
// The window scene that the trait change registration is registered on.
@property(nonatomic, weak) UIWindowScene* registeredWindowScene;

@end

@implementation GridCell {
  // YES if the cell is currently highlighted.
  BOOL _highlighted;
  // Width and height constraints for `iconView`, updated on accessibility font
  // size changes.
  NSLayoutConstraint* _iconViewWidthConstraint;
  NSLayoutConstraint* _iconViewHeightConstraint;
  // Leading constraint for `titleLabel`, constant updated to 0 in accessibility
  // mode.
  NSLayoutConstraint* _titleLabelLeadingConstraint;
  // Trailing constraints for `titleLabel` to `closeIconView` and
  // `selectIconView`, activated/deactivated depending on selection mode.
  NSLayoutConstraint* _titleLabelToCloseConstraint;
  NSLayoutConstraint* _titleLabelToSelectConstraint;
  // Overlay displaying the actor actuation scrim and inner glow.
  TabActuationOverlayView* _actuationOverlayView;
}

+ (instancetype)transitionSelectionCellFromCell:(GridCell*)cell {
  GridCell* transitionSelectionCell = [[self alloc] initWithFrame:cell.bounds];
  transitionSelectionCell.selected = YES;
  transitionSelectionCell.theme = cell.theme;
  transitionSelectionCell.contentView.hidden = YES;
  transitionSelectionCell.opacity = cell.opacity;
  return transitionSelectionCell;
}

// `-dequeueReusableCellWithReuseIdentifier:forIndexPath:` calls this method to
// initialize a cell.
- (instancetype)initWithFrame:(CGRect)frame {
  self = [super initWithFrame:frame];
  if (self) {
    _state = GridCellStateNotEditing;

    // The background color must be set to avoid the corners behind the rounded
    // layer from showing when dragging and dropping. Unfortunately, using
    // `UIColor.clearColor` here will not remain transparent, so a solid color
    // must be chosen. Using the grid color prevents the corners from showing
    // while it transitions to the presented context menu/dragging state.
    self.backgroundColor = [UIColor colorNamed:kGridBackgroundColor];

    [self setupSelectedBackgroundView];
    self.contentView.layer.cornerRadius = kGridCellCornerRadius;
    self.contentView.layer.masksToBounds = YES;
    UIView* contentContainer = self.contentView;

    UIView* containerView = [[UIView alloc] init];
    containerView.translatesAutoresizingMaskIntoConstraints = NO;
    containerView.backgroundColor = [UIColor colorNamed:kBackgroundColor];
    containerView.layer.cornerRadius = kGridCellCornerRadius;
    containerView.layer.masksToBounds = YES;
    [self.contentView addSubview:containerView];
    _containerView = containerView;
    AddSameConstraints(self.contentView, containerView);
    contentContainer = _containerView;

    UIView* topBar = [self setupTopBar];
    TopAlignedImageView* snapshotView = [[TopAlignedImageView alloc] init];
    snapshotView.translatesAutoresizingMaskIntoConstraints = NO;
    // Make nested corner radius so that inset spacing is always consistent
    // https://cloudfour.com/thinks/the-math-behind-nesting-rounded-corners.
    snapshotView.layer.cornerRadius = kGridCellCornerRadius - kSnapshotInset;
    snapshotView.layer.masksToBounds = YES;

    UIButton* closeTapTargetButton =
        [ExtendedTouchTargetButton buttonWithType:UIButtonTypeCustom];
    closeTapTargetButton.translatesAutoresizingMaskIntoConstraints = NO;
    [closeTapTargetButton addTarget:self
                             action:@selector(closeButtonTapped:)
                   forControlEvents:UIControlEventTouchUpInside];
    closeTapTargetButton.accessibilityIdentifier =
        kGridCellCloseButtonIdentifier;
    [contentContainer addSubview:topBar];
    [contentContainer addSubview:snapshotView];
    GridEmptyThumbnailView* emptyView = [[GridEmptyThumbnailView alloc]
        initWithType:EmptyThumbnailTypeGridCell];
    emptyView.translatesAutoresizingMaskIntoConstraints = NO;
    [snapshotView addSubview:emptyView];
    AddSameConstraints(snapshotView, emptyView);
    _emptyView = emptyView;
    PriceCardView* priceCardView = [[PriceCardView alloc] init];
    [snapshotView addSubview:priceCardView];

    UIActivityIndicatorView* snapshotActivityIndicator =
        [[UIActivityIndicatorView alloc] init];
    snapshotActivityIndicator.translatesAutoresizingMaskIntoConstraints = NO;
    [snapshotView addSubview:snapshotActivityIndicator];

    [contentContainer addSubview:closeTapTargetButton];
    _topBar = topBar;
    _snapshotView = snapshotView;
    _closeTapTargetButton = closeTapTargetButton;
    _priceCardView = priceCardView;
    _snapshotActivityIndicator = snapshotActivityIndicator;
    _opacity = 1.0;

    self.contentView.backgroundColor = [UIColor colorNamed:kBackgroundColor];
    self.snapshotView.backgroundColor = [UIColor colorNamed:kBackgroundColor];
    self.topBar.backgroundColor = [UIColor colorNamed:kBackgroundColor];
    self.titleLabel.textColor = [UIColor colorNamed:kTextPrimaryColor];
    self.closeIconView.tintColor = [UIColor colorNamed:kCloseButtonColor];

    self.layer.cornerRadius = kGridCellCornerRadius;
    self.layer.shadowColor = [UIColor blackColor].CGColor;
    self.layer.shadowOffset = CGSizeMake(0, 0);
    self.layer.shadowRadius = 4.0f;
    self.layer.shadowOpacity = 0.5f;
    self.layer.masksToBounds = NO;
    self.containerLeadingConstraint = [snapshotView.leadingAnchor
        constraintEqualToAnchor:contentContainer.leadingAnchor
                       constant:kSnapshotInset];
    self.containerTrailingConstraint = [snapshotView.trailingAnchor
        constraintEqualToAnchor:contentContainer.trailingAnchor
                       constant:-kSnapshotInset];
    NSArray* constraints = @[
      [topBar.topAnchor constraintEqualToAnchor:contentContainer.topAnchor],
      [topBar.leadingAnchor
          constraintEqualToAnchor:contentContainer.leadingAnchor],
      [topBar.trailingAnchor
          constraintEqualToAnchor:contentContainer.trailingAnchor],
      [snapshotView.topAnchor constraintEqualToAnchor:topBar.bottomAnchor],
      self.containerLeadingConstraint,
      self.containerTrailingConstraint,
      [snapshotView.bottomAnchor
          constraintEqualToAnchor:contentContainer.bottomAnchor
                         constant:-kSnapshotInset],
      [closeTapTargetButton.topAnchor
          constraintEqualToAnchor:contentContainer.topAnchor],
      [closeTapTargetButton.trailingAnchor
          constraintEqualToAnchor:contentContainer.trailingAnchor],
      [closeTapTargetButton.widthAnchor
          constraintEqualToConstant:kGridCellCloseTapTargetWidthHeight],
      [closeTapTargetButton.heightAnchor
          constraintEqualToConstant:kGridCellCloseTapTargetWidthHeight],
      [priceCardView.topAnchor
          constraintEqualToAnchor:snapshotView.topAnchor
                         constant:kGridCellPriceDropTopSpacing],
      [priceCardView.leadingAnchor
          constraintEqualToAnchor:snapshotView.leadingAnchor
                         constant:kGridCellPriceDropLeadingSpacing],
      [priceCardView.trailingAnchor
          constraintLessThanOrEqualToAnchor:snapshotView.trailingAnchor
                                   constant:-kGridCellPriceDropTrailingSpacing],
      [snapshotActivityIndicator.centerXAnchor
          constraintEqualToAnchor:snapshotView.centerXAnchor],
      [snapshotActivityIndicator.centerYAnchor
          constraintEqualToAnchor:snapshotView.centerYAnchor],
    ];
    [NSLayoutConstraint activateConstraints:constraints];

    self.groupingBackgroundView = [[UIView alloc] initWithFrame:self.bounds];
    self.groupingBackgroundView.translatesAutoresizingMaskIntoConstraints = NO;
    self.groupingBackgroundView.backgroundColor =
        [UIColor colorNamed:kStaticBlue400Color];
    self.groupingBackgroundView.layer.cornerRadius = kGridCellCornerRadius;
    self.groupingBackgroundView.layer.masksToBounds = YES;
    self.groupingBackgroundView.alpha = 0;
    self.groupingBackgroundView.hidden = YES;
    // Insert it behind the cell's contentView
    [self.contentView insertSubview:self.groupingBackgroundView
                       belowSubview:self.containerView];
    AddSameConstraints(self.groupingBackgroundView, self.contentView);

    self.dimmingView = [[UIView alloc] initWithFrame:self.bounds];
    self.dimmingView.translatesAutoresizingMaskIntoConstraints = NO;
    self.dimmingView.backgroundColor =
        [[UIColor blackColor] colorWithAlphaComponent:0.5];
    self.dimmingView.layer.cornerRadius =
        kGridCellCornerRadius - kSnapshotInset;
    self.dimmingView.hidden = YES;
    self.dimmingView.alpha = 0.0;
    [contentContainer addSubview:self.dimmingView];
    AddSameConstraints(self.dimmingView, contentContainer);

    __weak __typeof(self) weakSelf = self;
    UITraitChangeHandler handler = ^(id<UITraitEnvironment> traitEnvironment,
                                     UITraitCollection* previousCollection) {
      [weakSelf updateUIOnTraitChange:previousCollection];
    };
    [self registerForTraitChanges:@[ UITraitPreferredContentSizeCategory.class ]
                      withHandler:handler];
  }
  return self;
}

- (void)dealloc {
  [self updateInterfaceStyleForWindow:nil];
}

#pragma mark - UIView

- (void)didMoveToWindow {
  [super didMoveToWindow];
  if (self.theme == GridTheme::kDynamic) {
    [self updateInterfaceStyleForWindow:self.window];
  }
}

#pragma mark - UICollectionViewCell

- (void)setHighlighted:(BOOL)highlighted {
  // NO-OP to disable highlighting and only allow selection.
}

- (void)prepareForReuse {
  [super prepareForReuse];
  [self updateInterfaceStyleForWindow:nil];
  self.title = nil;
  self.icon = nil;
  self.snapshot = nil;
  self.snapshotView.image = nil;
  self.emptyView.hidden = NO;
  self.selected = NO;
  self.priceCardView.hidden = YES;
  self.opacity = 1.0;
  self.hidden = NO;
  self.underActorControl = NO;
  [self hideFaviconActivityIndicator];
  [self hideSnapshotActivityIndicator];
  [self setHighlightForGrouping:NO];
  if (self.layoutGuideCenter) {
    [self.layoutGuideCenter referenceView:nil
                                underName:kSelectedRegularCellGuide];
  }
}

#pragma mark - UIAccessibility

- (BOOL)isAccessibilityElement {
  // This makes the whole cell tappable in VoiceOver rather than the individual
  // title and close button.
  return YES;
}

#pragma mark - UIAccessibilityAction

- (NSArray*)accessibilityCustomActions {
  if (self.isInSelectionMode) {
    // If the cell is in tab grid selection mode, only allow toggling the
    // selection state.
    return nil;
  }

  // In normal cell mode, there are 2 actions, accessible through swiping. The
  // default is to select the cell. Another is to close the cell.
  return @[ [[UIAccessibilityCustomAction alloc]
      initWithName:l10n_util::GetNSString(IDS_IOS_TAB_SWITCHER_CLOSE_TAB)
            target:self
          selector:@selector(closeButtonTapped:)] ];
}

#pragma mark - Public

// Updates the theme to either forced dark or dynamic. Updating is only done if
// the current theme is not the desired theme.
- (void)setTheme:(GridTheme)theme {
  if (self.registeredWindowScene && _theme == theme) {
    return;
  }

  // The dynamic and dark themes have different colored borders based on the
  // mode (incognito/regular), regardless of dark mode, so
  // `overrideUserInterfaceStyle` is not enough here.
  switch (theme) {
    case GridTheme::kDynamic:
      [self updateInterfaceStyleForWindow:self.window];
      self.border.layer.borderColor =
          [UIColor colorNamed:kStaticBlue400Color].CGColor;
      break;
    case GridTheme::kDark:
      [self updateInterfaceStyleForWindow:nil];
      self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
      self.border.layer.borderColor = UIColor.whiteColor.CGColor;
      break;
  }

  _theme = theme;
}

- (void)setIcon:(UIImage*)icon {
  self.iconView.image = icon;
  _icon = icon;
}

- (void)setTabGroupColorPalette:(TabGroupColorPalette*)tabGroupColorPalette {
  if (_tabGroupColorPalette == tabGroupColorPalette) {
    return;
  }
  CHECK(tabGroupColorPalette);
  // Apply the tones to every surfaces.
  _tabGroupColorPalette = tabGroupColorPalette;
  self.border.layer.borderColor = tabGroupColorPalette.commonColor.CGColor;
  self.topBar.backgroundColor = tabGroupColorPalette.backgroundColor;
  self.emptyView.backgroundColor = tabGroupColorPalette.snapshotBackgroundColor;
  self.containerView.backgroundColor = tabGroupColorPalette.backgroundColor;
  self.emptyView.barColor = tabGroupColorPalette.barColor;
}

- (void)setUnderActorControl:(BOOL)underActorControl {
  if (_underActorControl == underActorControl) {
    return;
  }
  _underActorControl = underActorControl;
  if (underActorControl && !_actuationOverlayView) {
    _actuationOverlayView = [[TabActuationOverlayView alloc] init];
    UIView* containerView = self.containerView;
    _actuationOverlayView.cornerRadius = containerView.layer.cornerRadius;
    [containerView insertSubview:_actuationOverlayView
                    belowSubview:self.dimmingView];
    AddSameConstraints(containerView, _actuationOverlayView);
  }
  _actuationOverlayView.hidden = !underActorControl;
  [self updateAccessibilityLabel];
}

- (void)showFaviconActivityIndicator {
  [self.activityIndicator startAnimating];
  [self.activityIndicator setHidden:NO];
  [self.iconView setHidden:YES];
}

- (void)hideFaviconActivityIndicator {
  [self.activityIndicator stopAnimating];
  [self.activityIndicator setHidden:YES];
  [self.iconView setHidden:NO];
}

- (void)showSnapshotActivityIndicator {
  [self.snapshotActivityIndicator startAnimating];
  [self.snapshotActivityIndicator setHidden:NO];
  [self.emptyView setHidden:YES];
}

- (void)hideSnapshotActivityIndicator {
  [self.snapshotActivityIndicator stopAnimating];
  [self.snapshotActivityIndicator setHidden:YES];
}

- (CGRect)snapshotFrame {
  return [self.snapshotView.superview convertRect:self.snapshotView.frame
                                           toView:nil];
}

- (void)setSnapshot:(UIImage*)snapshot {
  self.snapshotView.image = snapshot;
  _snapshot = snapshot;
  self.emptyView.hidden = snapshot != nil;
}

- (void)setPriceDrop:(NSString*)price previousPrice:(NSString*)previousPrice {
  [self.priceCardView setPriceDrop:price previousPrice:previousPrice];
  [self updateAccessibilityLabel];
}

- (void)hidePriceDrop {
  self.priceCardView.hidden = YES;
}

- (void)setTitle:(NSString*)title {
  self.titleLabel.text = title;
  _title = title;
  [self updateAccessibilityLabel];
}

- (UIDragPreviewParameters*)dragPreviewParameters {
  UIBezierPath* visiblePath = [UIBezierPath
      bezierPathWithRoundedRect:self.bounds
                   cornerRadius:self.contentView.layer.cornerRadius];
  UIDragPreviewParameters* params = [[UIDragPreviewParameters alloc] init];
  params.visiblePath = visiblePath;
  return params;
}

- (void)setOpacity:(CGFloat)opacity {
  _opacity = opacity;
  self.alpha = opacity;
}

- (void)setAlpha:(CGFloat)alpha {
  // Make sure alpha is synchronized with opacity.
  _opacity = alpha;
  super.alpha = _opacity;
}

- (void)registerAsSelectedCellGuide {
  [self.layoutGuideCenter referenceView:self.border
                              underName:kSelectedRegularCellGuide];
}

- (void)setActivityLabelData:(ActivityLabelData*)activityLabelData {
  [super setActivityLabelData:activityLabelData];
  [self updateAccessibilityLabel];
}

- (void)setLayoutType:(EmptyThumbnailLayoutType)layoutType {
  _layoutType = layoutType;
  _emptyView.layoutType = layoutType;
}

- (void)setAccessibilityIdentifiersWithIndex:(NSUInteger)index {
  self.accessibilityIdentifier = GridCellAccessibilityIdentifier(index);
  self.snapshotView.accessibilityIdentifier =
      GridCellSnapshotAccessibilityIdentifier(index);
}

- (void)setHighlightForGrouping:(BOOL)highlight {
  if (_highlighted == highlight) {
    return;
  }
  _highlighted = highlight;

  __weak __typeof(self) weakSelf = self;
  if (highlight) {
    [UIView animateWithDuration:kGridCellHighlightDuration
                          delay:0
                        options:UIViewAnimationOptionBeginFromCurrentState
                     animations:^{
                       [weakSelf highlightCell];
                     }
                     completion:nil];

  } else {
    [UIView animateWithDuration:kGridCellHighlightDuration
        delay:0
        options:UIViewAnimationOptionBeginFromCurrentState
        animations:^{
          [weakSelf resetHighlight];
        }
        completion:^(BOOL finished) {
          GridCell* strongSelf = weakSelf;
          strongSelf.dimmingView.hidden = YES;
          strongSelf.groupingBackgroundView.hidden = YES;
        }];
  }
}

#pragma mark - Private

// Updates the accessibility label.
- (void)updateAccessibilityLabel {
  NSString* title = self.title;
  std::optional<int> messageID;
  if (self.underActorControl && title) {
    messageID = IDS_IOS_TAB_GRID_CELL_ACTUATING;
  } else if (self.activityLabelData) {
    messageID = IDS_IOS_TAB_GRID_CELL_UPDATED;
  }
  NSString* accessibilityLabel =
      messageID.has_value()
          ? l10n_util::GetNSStringF(*messageID, base::SysNSStringToUTF16(title))
          : title;
  NSString* priceCardAccessibilityLabel = self.priceCardView.accessibilityLabel;
  if (accessibilityLabel && priceCardAccessibilityLabel) {
    accessibilityLabel = [@[ accessibilityLabel, priceCardAccessibilityLabel ]
        componentsJoinedByString:@". "];
  }
  self.accessibilityLabel = accessibilityLabel;
}

// Sets up the top bar with icon, title, and close button.
- (UIView*)setupTopBar {
  UIView* topBar = [[UIView alloc] init];
  topBar.translatesAutoresizingMaskIntoConstraints = NO;

  UIImageView* iconView = [[UIImageView alloc] init];
  iconView.translatesAutoresizingMaskIntoConstraints = NO;
  iconView.contentMode = UIViewContentModeScaleAspectFill;
  iconView.layer.cornerRadius = kGridCellIconCornerRadius;
  iconView.layer.masksToBounds = YES;
  iconView.backgroundColor = UIColor.clearColor;
  iconView.tintColor = [UIColor colorNamed:kGrey400Color];

  UIActivityIndicatorView* activityIndicator =
      [[UIActivityIndicatorView alloc] init];
  activityIndicator.translatesAutoresizingMaskIntoConstraints = NO;
  activityIndicator.color = [UIColor colorNamed:kBlueColor];
  activityIndicator.transform = CGAffineTransformScale(
      activityIndicator.transform, kIndicatorScale, kIndicatorScale);

  UILabel* titleLabel = [[UILabel alloc] init];
  titleLabel.translatesAutoresizingMaskIntoConstraints = NO;
  titleLabel.font =
      [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
  titleLabel.adjustsFontForContentSizeCategory = YES;

  UIImageView* closeIconView = [[UIImageView alloc] init];
  closeIconView.translatesAutoresizingMaskIntoConstraints = NO;
  closeIconView.contentMode = UIViewContentModeCenter;
  closeIconView.hidden = self.isInSelectionMode;
  closeIconView.image =
      SymbolTemplateWithPointSize(SymbolXMark, kIconSymbolPointSize);

  UIImageView* selectIconView = [[UIImageView alloc] init];
  selectIconView.translatesAutoresizingMaskIntoConstraints = NO;
  selectIconView.contentMode = UIViewContentModeScaleAspectFit;
  selectIconView.hidden = !self.isInSelectionMode;

  selectIconView.image = [self selectIconImageForCurrentState];

  [topBar addSubview:selectIconView];
  _selectIconView = selectIconView;

  [topBar addSubview:iconView];
  [topBar addSubview:activityIndicator];
  [topBar addSubview:titleLabel];
  [topBar addSubview:closeIconView];

  _iconView = iconView;
  _activityIndicator = activityIndicator;
  _titleLabel = titleLabel;
  _closeIconView = closeIconView;

  _topBarHeightConstraint =
      [topBar.heightAnchor constraintEqualToConstant:kGridCellHeaderHeight];

  BOOL isAccessibility = UIContentSizeCategoryIsAccessibilityCategory(
      self.traitCollection.preferredContentSizeCategory);
  CGFloat initialIconSize = isAccessibility ? 0 : kGridCellIconDiameter;
  CGFloat initialTitleLeadingInset =
      isAccessibility ? 0 : kGridCellHeaderLeadingInset;

  _iconViewWidthConstraint =
      [iconView.widthAnchor constraintEqualToConstant:initialIconSize];
  _iconViewHeightConstraint =
      [iconView.heightAnchor constraintEqualToConstant:initialIconSize];

  _titleLabelLeadingConstraint = [titleLabel.leadingAnchor
      constraintEqualToAnchor:iconView.trailingAnchor
                     constant:initialTitleLeadingInset];

  _titleLabelToCloseConstraint = [titleLabel.trailingAnchor
      constraintEqualToAnchor:closeIconView.leadingAnchor
                     constant:-kGridCellTitleLabelContentInset];
  _titleLabelToSelectConstraint = [titleLabel.trailingAnchor
      constraintEqualToAnchor:selectIconView.leadingAnchor
                     constant:-kGridCellTitleLabelContentInset];

  NSArray* constraints = @[
    _topBarHeightConstraint,
    [iconView.leadingAnchor
        constraintEqualToAnchor:topBar.leadingAnchor
                       constant:kGridCellHeaderLeadingInset],
    [iconView.centerYAnchor constraintEqualToAnchor:topBar.centerYAnchor],
    _iconViewWidthConstraint,
    _iconViewHeightConstraint,
    _titleLabelLeadingConstraint,
    [titleLabel.centerYAnchor constraintEqualToAnchor:topBar.centerYAnchor],
    [topBar.topAnchor constraintEqualToAnchor:closeIconView.centerYAnchor
                                     constant:-kGridCellCloseButtonTopSpacing],
    [closeIconView.trailingAnchor
        constraintEqualToAnchor:topBar.trailingAnchor
                       constant:-kGridCellCloseButtonContentInset],
    [selectIconView.heightAnchor
        constraintEqualToConstant:kGridCellSelectIconSize],
    [selectIconView.widthAnchor
        constraintEqualToConstant:kGridCellSelectIconSize],
    [topBar.topAnchor constraintEqualToAnchor:selectIconView.topAnchor
                                     constant:-kGridCellSelectIconTopSpacing],
    [selectIconView.trailingAnchor
        constraintEqualToAnchor:topBar.trailingAnchor
                       constant:-kGridCellSelectIconContentInset],
  ];

  // Center indicator over favicon.
  AddSameCenterXConstraint(self, iconView, activityIndicator);
  AddSameCenterYConstraint(self, iconView, activityIndicator);

  [NSLayoutConstraint activateConstraints:constraints];
  [self configureCloseOrSelectIconConstraints];
  [self updateTopBarSize];
  [titleLabel
      setContentCompressionResistancePriority:UILayoutPriorityDefaultLow
                                      forAxis:UILayoutConstraintAxisHorizontal];
  [closeIconView
      setContentCompressionResistancePriority:UILayoutPriorityRequired
                                      forAxis:UILayoutConstraintAxisHorizontal];
  [closeIconView setContentHuggingPriority:UILayoutPriorityRequired
                                   forAxis:UILayoutConstraintAxisHorizontal];
  [selectIconView
      setContentCompressionResistancePriority:UILayoutPriorityRequired
                                      forAxis:UILayoutConstraintAxisHorizontal];
  [selectIconView setContentHuggingPriority:UILayoutPriorityRequired
                                    forAxis:UILayoutConstraintAxisHorizontal];
  return topBar;
}

- (UIImage*)selectIconImageForCurrentState {
  if (_state == GridCellStateEditingUnselected) {
    return SymbolTemplateWithPointSize(SymbolCircle, kIconSymbolPointSize);
  }
  return SymbolTemplateWithPointSize(SymbolCheckmarkCircleFill,
                                     kIconSymbolPointSize);
}

- (void)updateTopBarSize {
  self.topBarHeightConstraint.constant = [self topBarHeight];
  BOOL isAccessibility = UIContentSizeCategoryIsAccessibilityCategory(
      self.traitCollection.preferredContentSizeCategory);
  CGFloat iconSize = isAccessibility ? 0 : kGridCellIconDiameter;
  _iconViewWidthConstraint.constant = iconSize;
  _iconViewHeightConstraint.constant = iconSize;
  _titleLabelLeadingConstraint.constant =
      isAccessibility ? 0 : kGridCellHeaderLeadingInset;
  self.titleLabel.numberOfLines = isAccessibility ? 2 : 1;
}

- (void)configureCloseOrSelectIconConstraints {
  BOOL showSelectionMode = self.isInSelectionMode && _selectIconView;

  self.closeIconView.hidden = showSelectionMode;
  self.selectIconView.hidden = !showSelectionMode;

  if (showSelectionMode) {
    _titleLabelToCloseConstraint.active = NO;
    _titleLabelToSelectConstraint.active = YES;
  } else {
    _titleLabelToSelectConstraint.active = NO;
    _titleLabelToCloseConstraint.active = YES;
  }
}

- (BOOL)isInSelectionMode {
  return self.state != GridCellStateNotEditing;
}

- (void)setState:(GridCellState)state {
  if (state == _state) {
    return;
  }

  _state = state;
  if (_state == GridCellStateEditingSelected) {
    self.accessibilityValue =
        l10n_util::GetNSString(IDS_IOS_TAB_GRID_CELL_SELECTED);
  } else if (_state == GridCellStateEditingUnselected) {
    self.accessibilityValue =
        l10n_util::GetNSString(IDS_IOS_TAB_GRID_CELL_DESELECTED);
  } else {
    self.accessibilityValue = nil;
  }
  _closeTapTargetButton.enabled = !self.isInSelectionMode;
  self.selectIconView.image = [self selectIconImageForCurrentState];

  [self configureCloseOrSelectIconConstraints];
  self.border.hidden = self.isInSelectionMode;
}

// Sets up the selection border. The tint color is set when the theme is
// selected.
- (void)setupSelectedBackgroundView {
  self.selectedBackgroundView = [[UIView alloc] init];
  UIView* border = [[UIView alloc] init];
  border.hidden = self.isInSelectionMode;
  border.translatesAutoresizingMaskIntoConstraints = NO;
  border.backgroundColor = [UIColor colorNamed:kGridBackgroundColor];
  border.layer.cornerRadius = kGridCellCornerRadius +
                              kGridCellSelectionRingGapWidth +
                              kGridCellSelectionRingTintWidth;
  border.layer.borderWidth = kGridCellSelectionRingTintWidth;
  [self.selectedBackgroundView addSubview:border];
  _border = border;
  [NSLayoutConstraint activateConstraints:@[
    [border.topAnchor
        constraintEqualToAnchor:self.selectedBackgroundView.topAnchor
                       constant:-kGridCellSelectionRingTintWidth -
                                kGridCellSelectionRingGapWidth],
    [border.leadingAnchor
        constraintEqualToAnchor:self.selectedBackgroundView.leadingAnchor
                       constant:-kGridCellSelectionRingTintWidth -
                                kGridCellSelectionRingGapWidth],
    [border.trailingAnchor
        constraintEqualToAnchor:self.selectedBackgroundView.trailingAnchor
                       constant:kGridCellSelectionRingTintWidth +
                                kGridCellSelectionRingGapWidth],
    [border.bottomAnchor
        constraintEqualToAnchor:self.selectedBackgroundView.bottomAnchor
                       constant:kGridCellSelectionRingTintWidth +
                                kGridCellSelectionRingGapWidth]
  ]];
}

// Selector registered to the close button.
- (void)closeButtonTapped:(id)sender {
  [self.delegate closeButtonTappedForCell:self];
}

// Returns the height of top bar in grid cell. The value depends on whether
// accessibility font size is chosen.
- (CGFloat)topBarHeight {
  return UIContentSizeCategoryIsAccessibilityCategory(
             self.traitCollection.preferredContentSizeCategory)
             ? kGridCellHeaderAccessibilityHeight
             : kGridCellHeaderHeight;
}

// If window is not nil, register for updates to its interface style updates and
// set the user interface style to be the same as the window.
- (void)updateInterfaceStyleForWindow:(UIWindow*)window {
  if (self.traitRegistration) {
    [self.registeredWindowScene
        unregisterForTraitChanges:self.traitRegistration];
    self.traitRegistration = nil;
    self.registeredWindowScene = nil;
  }
  if (!window) {
    return;
  }
  self.registeredWindowScene = window.windowScene;
  self.traitRegistration = [window.windowScene
      registerForTraitChanges:@[ UITraitUserInterfaceStyle.class ]
                   withTarget:self
                       action:@selector(interfaceStyleChangedForWindow:
                                                       traitCollection:)];
  self.overrideUserInterfaceStyle =
      window.windowScene.traitCollection.userInterfaceStyle;
}

// Callback for the observation of the user interface style trait of the window
// scene.
- (void)interfaceStyleChangedForWindow:(UIView*)window
                       traitCollection:(UITraitCollection*)traitCollection {
  self.overrideUserInterfaceStyle =
      self.registeredWindowScene.traitCollection.userInterfaceStyle;
}

// Updates the size of the 'top bar' UI when the view's UITraits change.
- (void)updateUIOnTraitChange:(UITraitCollection*)previousTraitCollection {
  BOOL isPreviousAccessibilityCategory =
      UIContentSizeCategoryIsAccessibilityCategory(
          previousTraitCollection.preferredContentSizeCategory);
  BOOL isCurrentAccessibilityCategory =
      UIContentSizeCategoryIsAccessibilityCategory(
          self.traitCollection.preferredContentSizeCategory);
  if (isPreviousAccessibilityCategory ^ isCurrentAccessibilityCategory) {
    [self updateTopBarSize];
  }
}

// Animations to highlight this cell.
- (void)highlightCell {
  // Shrink and dim contents of cell while revealing blue
  // background covering rest of the cell.
  self.groupingBackgroundView.alpha = 1.0;
  self.groupingBackgroundView.hidden = NO;
  self.dimmingView.hidden = NO;
  self.dimmingView.alpha = 1.0;
  const CGFloat highlightedCornerRadius =
      kGridCellCornerRadius - kSnapshotInset;
  self.containerView.layer.cornerRadius = highlightedCornerRadius;
  _actuationOverlayView.cornerRadius = highlightedCornerRadius;
  [self.containerView bringSubviewToFront:self.dimmingView];
  self.containerView.transform = CGAffineTransformMakeScale(
      kGridCellHighlightScaleTransform, kGridCellHighlightScaleTransform);
  if (!self.border.hidden) {
    // If cell is selected, then fill in space between
    // border and the cell view to merge into one blue
    // background with _groupingBackgroundView.
    self.border.layer.borderWidth =
        kGridCellSelectionRingGapWidth + kGridCellSelectionRingTintWidth + 1;
  }
}

// Animations to reset the highlight of this cell.
- (void)resetHighlight {
  self.groupingBackgroundView.alpha = 0.0;
  self.dimmingView.alpha = 0.0;
  self.containerView.transform = CGAffineTransformIdentity;
  self.containerView.layer.cornerRadius = kGridCellCornerRadius;
  _actuationOverlayView.cornerRadius = kGridCellCornerRadius;
  if (!self.border.hidden) {
    self.border.layer.borderWidth = kGridCellSelectionRingTintWidth;
  }
}

@end

