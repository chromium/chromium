// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/location_bar/ui_bundled/badges_container_view.h"

#import "ios/chrome/browser/contextual_panel/model/contextual_panel_item_type.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability.h"
#import "ios/chrome/browser/location_bar/ui_bundled/highlight_utils.h"
#import "ios/chrome/browser/location_bar/ui_bundled/location_bar_content_size_delegate.h"
#import "ios/chrome/browser/location_bar/ui_bundled/location_bar_metrics.h"
#import "ios/chrome/browser/shared/public/commands/page_action_menu_commands.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Sets `view.hidden` to `hidden` if necessary, returning YES if the view's
// visibility actually changed. This helper is useful to address a bug where the
// number of times `.hidden` is set in a view accumulates if it is presented
// inside of a stack view. As a result, setting `.hidden = YES` twice does not
// have the same effect as only setting it once.
BOOL SetViewHiddenIfNecessary(UIView* view, BOOL hidden) {
  if (!view || view.hidden == hidden) {
    return NO;
  }
  view.hidden = hidden;
  return YES;
}
// The unified badge background height multiplier.
const CGFloat kBackgroundHeightMultiplier = 0.72;

// The horizontal inset for unified badge background leading and trailing edges.
const CGFloat kBackgroundHorizontalInset = 5.0;

// The width of the separator between the contextual panel entrypoint and the
// badge view.
const CGFloat kSeparatorWidth = 2.0;

// The corner radius of the separator.
const CGFloat kSeparatorCornerRadius = 1.0;

// The vertical padding for the separator.
const CGFloat kSeparatorVerticalPadding = 12.0;

}  // namespace

@implementation LocationBarBadgesContainerView {
  UIStackView* _outerStackView;
  UIStackView* _containerStackView;
  UIButton* _tapOverlayButton;
  UIView* _badgeBackgroundView;
  UIView* _availableStateOverlay;
  UIView* _separatorView;
  UIView* _placeholderViewWrapper;
  BOOL _disableProactiveOverlay;

  /// Whether the contextual panel entrypoint should be visible.
  BOOL _contextualPanelEntrypointShouldBeVisible;
  /// The type of the contextual panel entrypoint.
  std::optional<ContextualPanelItemType> _contextualPanelItemType;
  /// Whether the contextual panel entrypoint is currently animating.
  BOOL _contextualPanelCurrentlyAnimating;
  /// Whether the incognito badge view should be visible.
  BOOL _incognitoBadgeViewShouldBeVisible;
  /// Whether the badge view should be visible.
  BOOL _badgeViewShouldBeVisible;
  /// Whether the badge view requires a highlighted pill when visible. Defaults
  /// to YES so the container preserves existing behavior unless a badge
  /// explicitly opts into a neutral pill.
  BOOL _badgeViewRequiresHighlightedPill;
  /// Observer notified when the shared pill switches between neutral and
  /// highlighted.
  __weak id<BadgePillBackgroundObserving> _pillBackgroundObserver;
  /// Last pill highlight state delivered to `_pillBackgroundObserver`.
  BOOL _lastNotifiedPillHighlighted;
  /// Whether the contextual panel entrypoint is in the `kAvailable` state.
  BOOL _contextualPanelEntrypointAvailable;
  /// Whether the reader mode chip should be visible.
  BOOL _readerModeChipShouldBeVisible;
}

@synthesize pillBackgroundObserver = _pillBackgroundObserver;

- (instancetype)init {
  self = [super initWithFrame:CGRectZero];

  if (self) {
    _badgeViewRequiresHighlightedPill = YES;
    _outerStackView = [[UIStackView alloc] init];
    _outerStackView.isAccessibilityElement = NO;
    _outerStackView.axis = UILayoutConstraintAxisHorizontal;
    _outerStackView.alignment = UIStackViewAlignmentCenter;
    _outerStackView.translatesAutoresizingMaskIntoConstraints = NO;

    [self addSubview:_outerStackView];
    AddSameConstraints(self, _outerStackView);

    _containerStackView = [[UIStackView alloc] init];
    _containerStackView.isAccessibilityElement = NO;
    _containerStackView.axis = UILayoutConstraintAxisHorizontal;
    _containerStackView.alignment = UIStackViewAlignmentCenter;
    _containerStackView.translatesAutoresizingMaskIntoConstraints = NO;

    [_outerStackView addArrangedSubview:_containerStackView];
    [_containerStackView.heightAnchor
        constraintEqualToAnchor:_outerStackView.heightAnchor]
        .active = YES;

    _placeholderViewWrapper = [[UIView alloc] init];
    _placeholderViewWrapper.translatesAutoresizingMaskIntoConstraints = NO;
    [_containerStackView addArrangedSubview:_placeholderViewWrapper];
    [_placeholderViewWrapper.heightAnchor
        constraintEqualToAnchor:_containerStackView.heightAnchor]
        .active = YES;

    if (IsPageActionMenuEnabled()) {
      _separatorView = [[UIView alloc] init];
      _separatorView.translatesAutoresizingMaskIntoConstraints = NO;
      _separatorView.isAccessibilityElement = NO;
      _separatorView.backgroundColor = [UIColor colorNamed:kGrey300Color];
      _separatorView.layer.cornerRadius = kSeparatorCornerRadius;
      _separatorView.clipsToBounds = YES;
      _separatorView.hidden = YES;
      [_containerStackView addArrangedSubview:_separatorView];

      [NSLayoutConstraint activateConstraints:@[
        [_separatorView.widthAnchor constraintEqualToConstant:kSeparatorWidth],
        [_separatorView.heightAnchor
            constraintEqualToAnchor:_containerStackView.heightAnchor
                           constant:-(kSeparatorVerticalPadding * 2)],
      ]];

      [self setupUnifiedBadgeBackground];
      [self setupTapOverlay];
      [self updateBackgroundVisibility];
      [self updateTapOverlayButtonVisibility];
    }
  }

  return self;
}

#pragma mark - UIAccessibilityContainer

- (NSArray*)accessibilityElements {
  NSMutableArray* accessibleElements = [[NSMutableArray alloc] init];

  if (_tapOverlayButton && !_tapOverlayButton.hidden &&
      IsPageActionMenuEnabled()) {
    if (_tapOverlayButton.alpha > 0) {
      [accessibleElements addObject:_tapOverlayButton];
    }
    return accessibleElements;
  }

  if (self.contextualPanelEntrypointView &&
      !self.contextualPanelEntrypointView.hidden) {
    [accessibleElements addObject:self.contextualPanelEntrypointView];
  }

  if (self.badgeView && !self.badgeView.hidden) {
    [accessibleElements addObject:self.badgeView];
  }

  if (self.readerModeChipView && !self.readerModeChipView.hidden) {
    [accessibleElements addObject:self.readerModeChipView];
  }

  if (self.placeholderView && !self.placeholderView.hidden) {
    [accessibleElements addObject:self.placeholderView];
  }

  return accessibleElements;
}

#pragma mark - IncognitoBadgeViewVisibilityDelegate

- (void)setIncognitoBadgeViewHidden:(BOOL)hidden {
  _incognitoBadgeViewShouldBeVisible = !hidden;
  [self updateViewsVisibility];
}

#pragma mark - BadgeViewVisibilityDelegate

- (void)setPillBackgroundObserver:
    (id<BadgePillBackgroundObserving>)pillBackgroundObserver {
  if (_pillBackgroundObserver == pillBackgroundObserver) {
    return;
  }
  _pillBackgroundObserver = pillBackgroundObserver;
  if (_availableStateOverlay) {
    _lastNotifiedPillHighlighted = [self isPillHighlighted];
    [pillBackgroundObserver
        badgePillBackgroundDidChangeHighlighted:_lastNotifiedPillHighlighted];
  }
}

- (void)setBadgeViewHidden:(BOOL)hidden {
  _badgeViewShouldBeVisible = !hidden;
  [self updateViewsVisibility];
}

- (void)setBadgeViewHidden:(BOOL)hidden
    requiresHighlightedPill:(BOOL)requiresHighlightedPill {
  _badgeViewRequiresHighlightedPill = requiresHighlightedPill;
  [self setBadgeViewHidden:hidden];
}

#pragma mark - ContextualPanelEntrypointVisibilityDelegate

- (void)setContextualPanelEntrypointHidden:(BOOL)hidden {
  _contextualPanelEntrypointShouldBeVisible = !hidden;
  [self updateViewsVisibility];
}

- (void)setContextualPanelItemType:
    (std::optional<ContextualPanelItemType>)itemType {
  _contextualPanelItemType = itemType;
  [self updateViewsVisibility];
}

- (void)setContextualPanelCurrentlyAnimating:(BOOL)animating {
  _contextualPanelCurrentlyAnimating = animating;
  [self updateViewsVisibility];
}

- (void)disableProactiveSuggestionOverlay:(BOOL)disabled {
  _disableProactiveOverlay = disabled;
}

#pragma mark - ReaderModeChipVisibilityDelegate

- (void)readerModeChipCoordinator:(ReaderModeChipCoordinator*)coordinator
       didSetReaderModeChipHidden:(BOOL)hidden {
  _readerModeChipShouldBeVisible = !hidden;
  [self updateViewsVisibility];
}

#pragma mark - Setters

- (void)setContextualPanelEntrypointState:
    (ContextualPanelEntrypointState)state {
  BOOL available = (state == ContextualPanelEntrypointState::kAvailable);
  if (_contextualPanelEntrypointAvailable == available) {
    return;
  }
  _contextualPanelEntrypointAvailable = available;
  [self updateAvailableStateOverlayVisibility];
}

- (void)layoutSubviews {
  [super layoutSubviews];
  if (_badgeBackgroundView) {
    _badgeBackgroundView.layer.cornerRadius =
        _badgeBackgroundView.bounds.size.height / 2.0;
  }
}

- (void)setBadgeView:(UIView*)badgeView {
  if (_badgeView) {
    return;
  }
  _badgeView = badgeView;
  _badgeView.translatesAutoresizingMaskIntoConstraints = NO;
  _badgeView.isAccessibilityElement = NO;
  [_containerStackView addArrangedSubview:_badgeView];
  SetViewHiddenIfNecessary(_badgeView, YES);

  [NSLayoutConstraint activateConstraints:@[
    [_badgeView.heightAnchor
        constraintEqualToAnchor:_containerStackView.heightAnchor],
  ]];
}

- (void)setContextualPanelEntrypointView:
    (UIView*)contextualPanelEntrypointView {
  if (_contextualPanelEntrypointView) {
    return;
  }
  _contextualPanelEntrypointView = contextualPanelEntrypointView;
  _contextualPanelEntrypointView.translatesAutoresizingMaskIntoConstraints = NO;
  _contextualPanelEntrypointView.isAccessibilityElement = NO;
  SetViewHiddenIfNecessary(_contextualPanelEntrypointView, YES);
  // The Contextual Panel entrypoint view should be first in its containing
  // stackview, regardless of when it was added.
  [_containerStackView insertArrangedSubview:_contextualPanelEntrypointView
                                     atIndex:0];

  [NSLayoutConstraint activateConstraints:@[
    [_contextualPanelEntrypointView.heightAnchor
        constraintEqualToAnchor:_containerStackView.heightAnchor],
  ]];
}

- (void)setReaderModeChipView:(UIView*)readerModeChipView {
  if (_readerModeChipView) {
    return;
  }
  _readerModeChipView = readerModeChipView;
  _readerModeChipView.translatesAutoresizingMaskIntoConstraints = NO;
  _readerModeChipView.isAccessibilityElement = NO;
  SetViewHiddenIfNecessary(_readerModeChipView, YES);
  // Reading Mode chip should be shown to the right of
  // `_contextualPanelEntrypointView` if present.
  int index = _contextualPanelEntrypointView ? 1 : 0;
  [_containerStackView insertArrangedSubview:_readerModeChipView atIndex:index];

  [NSLayoutConstraint activateConstraints:@[
    [_readerModeChipView.heightAnchor
        constraintEqualToAnchor:_containerStackView.heightAnchor],
  ]];
}

- (void)setPlaceholderView:(UIView*)placeholderView {
  if (_placeholderView == placeholderView) {
    return;
  }

  if (_placeholderView &&
      [_placeholderView superview] == _placeholderViewWrapper) {
    [_placeholderView removeFromSuperview];
  }

  _placeholderView = placeholderView;
  if (_placeholderView) {
    _placeholderView.translatesAutoresizingMaskIntoConstraints = NO;
    SetViewHiddenIfNecessary(_placeholderView, YES);
    [_placeholderViewWrapper addSubview:_placeholderView];
    // Not required, to avoid conflicting with `_placeholderView`'s minimum
    // width when the wrapper is hidden. Must still outrank the location label's
    // `UILayoutPriorityDefaultHigh` horizontal positioning constraints,
    // otherwise the wrapper shrinks and `_placeholderView` overlaps the
    // location label.
    NSLayoutConstraint* trailingConstraint = [_placeholderView.trailingAnchor
        constraintEqualToAnchor:_placeholderViewWrapper.trailingAnchor];
    trailingConstraint.priority = UILayoutPriorityDefaultHigh + 1;
    [NSLayoutConstraint activateConstraints:@[
      [_placeholderView.leadingAnchor
          constraintEqualToAnchor:_placeholderViewWrapper.leadingAnchor],
      trailingConstraint,
      [_placeholderView.centerYAnchor
          constraintEqualToAnchor:_placeholderViewWrapper.centerYAnchor],
    ]];
  }
  [self updateViewsVisibility];
}

- (void)updateForFullscreenAlpha:(CGFloat)alpha {
  _containerStackView.alpha = alpha;
  _badgeBackgroundView.alpha = alpha;
  _tapOverlayButton.alpha = alpha;
}

#pragma mark - private

// Updates the hidden state of the views.
- (void)updateViewsVisibility {
  // This is the location where the visibility of badges is decided, as a
  // function of whether each badge wants to be visible, and their types.
  BOOL contextualPanelEntrypointShouldBeVisibleFinal = NO;
  BOOL badgeViewShouldBeVisibleFinal = NO;
  BOOL readerModeChipShouldBeVisibleFinal = NO;
  BOOL placeholderViewShouldBeVisibleFinal = NO;

  if (IsPageActionMenuEnabled()) {
    // When the Page Action Menu is enabled, Reader mode uses the badge view
    // instead of the standalone Reader mode chip.
    readerModeChipShouldBeVisibleFinal = NO;
  } else {
    // The Reader mode chip (which wants to be visible when Reader mode is
    // active) should not be visible if the contextual panel is currently
    // visible and animating.
    readerModeChipShouldBeVisibleFinal =
        _readerModeChipShouldBeVisible &&
        !(_contextualPanelEntrypointShouldBeVisible &&
          _contextualPanelCurrentlyAnimating);
  }

  // The badge view used by e.g. Translate, Permissions, etc, is visible if it
  // wants to be visible.
  badgeViewShouldBeVisibleFinal = _badgeViewShouldBeVisible;

  if (_readerModeChipShouldBeVisible) {
    // `_readerModeChipShouldBeVisible` is true when Reader mode is active.
    // Then the contextual entrypoint should only be visible if the Page Action
    // Menu is enabled, and the contextual chip wants to be visible, and the
    // contextual panel item is NOT the Reader Mode availability contextual
    // chip.
    contextualPanelEntrypointShouldBeVisibleFinal =
        _contextualPanelEntrypointShouldBeVisible &&
        (_contextualPanelItemType != ContextualPanelItemType::ReaderModeItem) &&
        IsPageActionMenuEnabled();
  } else {
    // `_readerModeChipShouldBeVisible` is false when Reader mode is inactive.
    // The contextual panel entrypoint is visible if it wants to be visible.
    contextualPanelEntrypointShouldBeVisibleFinal =
        _contextualPanelEntrypointShouldBeVisible;
  }

  // Finally the placeholder is visible if the badge view, and contextual panel
  // entrypoint are hidden, and only outside of Reader mode.
  placeholderViewShouldBeVisibleFinal =
      !badgeViewShouldBeVisibleFinal &&
      !contextualPanelEntrypointShouldBeVisibleFinal &&
      !_readerModeChipShouldBeVisible && _placeholderView != nil;

  BOOL visibilityChanged = NO;
  visibilityChanged |= SetViewHiddenIfNecessary(
      self.readerModeChipView, !readerModeChipShouldBeVisibleFinal);
  visibilityChanged |=
      SetViewHiddenIfNecessary(self.badgeView, !badgeViewShouldBeVisibleFinal);
  visibilityChanged |=
      SetViewHiddenIfNecessary(self.contextualPanelEntrypointView,
                               !contextualPanelEntrypointShouldBeVisibleFinal);
  visibilityChanged |= SetViewHiddenIfNecessary(
      _placeholderViewWrapper, !placeholderViewShouldBeVisibleFinal);

  if (_placeholderView &&
      !!placeholderViewShouldBeVisibleFinal != !_placeholderView.hidden) {
    _placeholderView.hidden = !placeholderViewShouldBeVisibleFinal;

    // Records why the placeholder view is hidden.
    if (!placeholderViewShouldBeVisibleFinal) {
      if (contextualPanelEntrypointShouldBeVisibleFinal) {
        if (_contextualPanelItemType) {
          switch (_contextualPanelItemType.value()) {
            case ContextualPanelItemType::ReaderModeItem:
              RecordLensEntrypointHidden(
                  IOSLocationBarLeadingIconType::kReaderMode);
              break;
            default:
              break;
          }
        }
      } else if (badgeViewShouldBeVisibleFinal) {
        RecordLensEntrypointHidden(IOSLocationBarLeadingIconType::kMessage);
      } else if (readerModeChipShouldBeVisibleFinal) {
        RecordLensEntrypointHidden(IOSLocationBarLeadingIconType::kReaderMode);
      }
    }
  }

  if (IsPageActionMenuEnabled()) {
    if (_separatorView) {
      BOOL separatorShouldBeVisible =
          contextualPanelEntrypointShouldBeVisibleFinal &&
          badgeViewShouldBeVisibleFinal;
      visibilityChanged |=
          SetViewHiddenIfNecessary(_separatorView, !separatorShouldBeVisible);

      if (separatorShouldBeVisible) {
        NSInteger badgeIndex =
            [_containerStackView.arrangedSubviews indexOfObject:_badgeView];
        if (badgeIndex != NSNotFound && badgeIndex > 0) {
          NSInteger separatorIndex = [_containerStackView.arrangedSubviews
              indexOfObject:_separatorView];
          if (separatorIndex > badgeIndex) {
            [_containerStackView removeArrangedSubview:_separatorView];
            [_containerStackView insertArrangedSubview:_separatorView
                                               atIndex:badgeIndex];
          }
        }
      }
    }
    [self updateBackgroundVisibility];
    [self updateTapOverlayButtonVisibility];
  }

  // This is the only place where badges appear and disappear, and therefore the
  // only place where this container changes the width it needs. The setters
  // installing the badge views do not need to notify, as views are installed
  // hidden and only become visible through this method.
  if (visibilityChanged) {
    [self.contentSizeDelegate locationBarContentSizeDidChange];
  }
}

// Creates and configures transparent overlay button for unified badge tapping.
- (void)setupTapOverlay {
  _tapOverlayButton = [[UIButton alloc] init];
  _tapOverlayButton.translatesAutoresizingMaskIntoConstraints = NO;
  _tapOverlayButton.backgroundColor = [UIColor clearColor];
  [_tapOverlayButton addTarget:self
                        action:@selector(handleOverlayTap:)
              forControlEvents:UIControlEventTouchUpInside];

  _tapOverlayButton.isAccessibilityElement = YES;
  _tapOverlayButton.accessibilityLabel =
      l10n_util::GetNSString(IDS_IOS_ACCNAME_OPEN_PAGE_ACTION_MENU);
  _tapOverlayButton.accessibilityTraits = UIAccessibilityTraitButton;

  // TODO(crbug.com/569998074): Remove overlay when migrating to
  // LocationBarBadgeViewController.
  [self addSubview:_tapOverlayButton];
  AddSameConstraints(_containerStackView, _tapOverlayButton);
}

// Handles tap events on the overlay button and shows the page action menu.
- (void)handleOverlayTap:(id)sender {
  [self.pageActionMenuHandler showPageActionMenu];
}

// Creates blue background container for unified badge state.
- (void)setupUnifiedBadgeBackground {
  _badgeBackgroundView = CreateIPHGradientView();
  _badgeBackgroundView.clipsToBounds = YES;
  _badgeBackgroundView.userInteractionEnabled = NO;
  _badgeBackgroundView.hidden = YES;

  _availableStateOverlay = [[UIView alloc] init];
  _availableStateOverlay.translatesAutoresizingMaskIntoConstraints = NO;
  _availableStateOverlay.backgroundColor =
      [UIColor colorNamed:kBackgroundColor];
  _availableStateOverlay.hidden = YES;
  [_badgeBackgroundView addSubview:_availableStateOverlay];
  AddSameConstraints(_availableStateOverlay, _badgeBackgroundView);

  [self insertSubview:_badgeBackgroundView atIndex:0];

  [NSLayoutConstraint activateConstraints:@[
    [_badgeBackgroundView.leadingAnchor
        constraintEqualToAnchor:_containerStackView.leadingAnchor
                       constant:kBackgroundHorizontalInset],
    [_badgeBackgroundView.trailingAnchor
        constraintEqualToAnchor:_containerStackView.trailingAnchor
                       constant:-kBackgroundHorizontalInset],

    [_badgeBackgroundView.heightAnchor
        constraintEqualToAnchor:_containerStackView.heightAnchor
                     multiplier:kBackgroundHeightMultiplier],
    [_badgeBackgroundView.centerYAnchor
        constraintEqualToAnchor:_containerStackView.centerYAnchor],
  ]];
}

// Updates background visibility and badge tint colors.
- (void)updateBackgroundVisibility {
  if (!_badgeBackgroundView || !IsPageActionMenuEnabled()) {
    return;
  }

  BOOL hasVisibleBadges = [self hasVisibleBadges];

  _badgeBackgroundView.hidden = !hasVisibleBadges;

  if (hasVisibleBadges) {
    _badgeBackgroundView.layer.cornerRadius =
        _badgeBackgroundView.bounds.size.height / 2.0;
  }
  [self updateAvailableStateOverlayVisibility];
}

// Returns YES when the shared pill background is currently visible and
// highlighted (not neutral and not hidden).
- (BOOL)isPillHighlighted {
  return _badgeBackgroundView && !_badgeBackgroundView.hidden &&
         _availableStateOverlay && _availableStateOverlay.hidden;
}

// Updates `_availableStateOverlay` and notifies `_pillBackgroundObserver` on
// highlight transitions. Returns early when `_availableStateOverlay` is nil
// (Page Action Menu disabled). Preserves `!_contextualPanelEntrypointAvailable`
// unless `badgeView` is visible and explicitly opts into a neutral pill
// (`!_badgeViewRequiresHighlightedPill`), in which case the pill stays
// highlighted only while an active contextual panel entrypoint is visible.
- (void)updateAvailableStateOverlayVisibility {
  if (!_availableStateOverlay) {
    return;
  }
  UIView* badgeView = self.badgeView;
  UIView* contextualPanelView = self.contextualPanelEntrypointView;
  BOOL badgeViewVisible = badgeView && !badgeView.hidden;
  BOOL contextualPanelVisible =
      contextualPanelView && !contextualPanelView.hidden;
  BOOL hasHighlightedContent = !_contextualPanelEntrypointAvailable;
  if (badgeViewVisible && !_badgeViewRequiresHighlightedPill) {
    hasHighlightedContent =
        contextualPanelVisible && !_contextualPanelEntrypointAvailable;
  }
  if (_availableStateOverlay.hidden != hasHighlightedContent) {
    _availableStateOverlay.hidden = hasHighlightedContent;
  }
  BOOL pillHighlighted = [self isPillHighlighted];
  if (pillHighlighted != _lastNotifiedPillHighlighted) {
    _lastNotifiedPillHighlighted = pillHighlighted;
    [_pillBackgroundObserver
        badgePillBackgroundDidChangeHighlighted:pillHighlighted];
  }
}

// Returns YES if any badges are currently visible.
- (BOOL)hasVisibleBadges {
  for (UIView* subview in _containerStackView.arrangedSubviews) {
    if (!subview.hidden && subview != _placeholderView &&
        subview != _placeholderViewWrapper) {
      return !_disableProactiveOverlay;
    }
  }
  return NO;
}

// Updates the tap overlay button visibility.
- (void)updateTapOverlayButtonVisibility {
  _containerStackView.userInteractionEnabled = NO;

  if (_disableProactiveOverlay) {
    _tapOverlayButton.hidden = YES;
    _containerStackView.userInteractionEnabled = YES;
    return;
  }

  // If there are no visible badges, the placeholder badge should be shown and
  // we should use the default badge tap logic instead of the tap overlay.
  BOOL noVisibleBadges = ![self hasVisibleBadges];
  _tapOverlayButton.hidden = noVisibleBadges;
  _containerStackView.userInteractionEnabled = noVisibleBadges;
}

@end
