// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view.h"

#import "base/check.h"
#import "ios/chrome/browser/intelligence/actor/ui/actor_tool_chip_view.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_accessory_view.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_item_view.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"

namespace {

using intelligence::actor::kSpacingSmall;
using intelligence::actor::kSpacingTiny;
using intelligence::actor::kTimelineGutterWidth;

// Animation constants.
const NSTimeInterval kAnimationDuration = 0.25;
const NSTimeInterval kSpringAnimationDuration = 0.4;
const CGFloat kSpringDamping = 1.0;

// Returns the connector visibility matching the `top` and `bottom` segments.
ActuationWorklogConnectorVisibility ConnectorVisibility(BOOL top, BOOL bottom) {
  if (top && bottom) {
    return ActuationWorklogConnectorVisibility::kBoth;
  }
  if (top) {
    return ActuationWorklogConnectorVisibility::kTop;
  }
  if (bottom) {
    return ActuationWorklogConnectorVisibility::kBottom;
  }
  return ActuationWorklogConnectorVisibility::kNone;
}

// Returns whether items with `style` are part of the timeline.
bool IsTimelineStyle(ActuationWorklogItemStyle style) {
  switch (style) {
    case ActuationWorklogItemStyle::kSimple:
    case ActuationWorklogItemStyle::kLabeled:
    case ActuationWorklogItemStyle::kCard:
    case ActuationWorklogItemStyle::kLabeledFreeform:
      return true;
    case ActuationWorklogItemStyle::kFreeform:
      return false;
  }
}

// Returns whether items with `style` can link a connector to the next item.
// Items ending with freeform text can't, as the connector would cross it.
bool StyleLinksToNext(ActuationWorklogItemStyle style) {
  switch (style) {
    case ActuationWorklogItemStyle::kSimple:
    case ActuationWorklogItemStyle::kLabeled:
    case ActuationWorklogItemStyle::kCard:
      return true;
    case ActuationWorklogItemStyle::kFreeform:
    case ActuationWorklogItemStyle::kLabeledFreeform:
      return false;
  }
}

}  // namespace

@interface ActuationWorklogView () <ActuationWorklogItemViewDelegate>
@end

@implementation ActuationWorklogView {
  UIStackView* _mainStackView;
  UIStackView* _itemsStackView;
  ActorToolChipView* _toolChipView;
  UIStackView* _chipContainer;
  NSMutableArray<ActuationWorklogItemView*>* _itemViews;
}

- (instancetype)initWithFrame:(CGRect)frame {
  self = [super initWithFrame:frame];
  if (self) {
    _itemViews = [NSMutableArray array];
    _actuating = YES;

    _itemsStackView = [[UIStackView alloc] init];
    _itemsStackView.axis = UILayoutConstraintAxisVertical;
    _itemsStackView.translatesAutoresizingMaskIntoConstraints = NO;

    _toolChipView = [[ActorToolChipView alloc] init];
    _toolChipView.translatesAutoresizingMaskIntoConstraints = NO;

    UIView* spacer = [[UIView alloc] init];
    _chipContainer = [[UIStackView alloc]
        initWithArrangedSubviews:@[ _toolChipView, spacer ]];
    _chipContainer.alignment = UIStackViewAlignmentCenter;
    _chipContainer.layoutMarginsRelativeArrangement = YES;
    _chipContainer.insetsLayoutMarginsFromSafeArea = NO;
    _chipContainer.layoutMargins = UIEdgeInsetsMake(
        kSpacingTiny, kTimelineGutterWidth, kSpacingSmall, 0.0);
    _chipContainer.translatesAutoresizingMaskIntoConstraints = NO;
    _chipContainer.alpha = 0.0;
    _chipContainer.hidden = YES;

    _mainStackView = [[UIStackView alloc]
        initWithArrangedSubviews:@[ _itemsStackView, _chipContainer ]];
    _mainStackView.axis = UILayoutConstraintAxisVertical;
    _mainStackView.translatesAutoresizingMaskIntoConstraints = NO;
    [self addSubview:_mainStackView];

    AddSameConstraintsToSides(
        _mainStackView, self,
        LayoutSides::kTop | LayoutSides::kLeading | LayoutSides::kBottom);
    // Gives way while a host measures the view before it has a width (e.g. a
    // collection view sizing its cell), as the items' fixed insets don't fit in
    // a zero width.
    NSLayoutConstraint* trailingConstraint = [_mainStackView.trailingAnchor
        constraintEqualToAnchor:self.trailingAnchor];
    trailingConstraint.priority = UILayoutPriorityRequired - 1;
    trailingConstraint.active = YES;

    // Prefers the smallest height that fits the content, so self-sizing hosts
    // pinning this view with weaker constraints cannot stretch it.
    NSLayoutConstraint* hugHeightConstraint =
        [self.heightAnchor constraintEqualToConstant:0.0];
    hugHeightConstraint.priority = UILayoutPriorityDefaultLow;
    hugHeightConstraint.active = YES;
  }
  return self;
}

#pragma mark - Public

- (void)setCollapsed:(BOOL)collapsed {
  [self setCollapsed:collapsed animated:NO];
}

- (void)setActuating:(BOOL)actuating {
  if (_actuating == actuating) {
    return;
  }
  _actuating = actuating;
  if (!actuating) {
    [self setChipVisible:NO];
  }
  [UIView transitionWithView:self
                    duration:kAnimationDuration
                     options:UIViewAnimationOptionTransitionCrossDissolve
                  animations:^{
                    [self updateVisibilityAndConnectors];
                  }
                  completion:nil];
}

- (void)setItems:(NSArray<ActuationWorklogItem*>*)items {
  CHECK(items);

  // Clear existing subviews.
  for (UIView* view in [_itemsStackView.arrangedSubviews copy]) {
    [view removeFromSuperview];
  }
  [_itemViews removeAllObjects];

  // Populate new views.
  NSInteger count = (NSInteger)items.count;
  for (NSInteger i = 0; i < count; ++i) {
    ActuationWorklogItemView* itemView =
        [[ActuationWorklogItemView alloc] init];
    itemView.delegate = self;
    [itemView configureWithItem:items[i]];
    [_itemViews addObject:itemView];
    [_itemsStackView addArrangedSubview:itemView];
  }

  [self updateVisibilityAndConnectors];
}

- (void)addItem:(ActuationWorklogItem*)item {
  CHECK(item);

  ActuationWorklogItemView* itemView = [[ActuationWorklogItemView alloc] init];
  itemView.delegate = self;
  [itemView configureWithItem:item];

  [_itemViews addObject:itemView];

  // Pre-hide and set alpha 0 before adding to stack view so UIKit does not
  // animate its frame from (0,0).
  itemView.hidden = YES;
  itemView.alpha = 0.0;
  [_itemsStackView addArrangedSubview:itemView];

  // Force layout synchronously outside any animation block to anchor the new
  // view's target frame at the bottom of the stack.
  [self updateVisibilityAndConnectors];

  [UIView transitionWithView:self
                    duration:kAnimationDuration
                     options:UIViewAnimationOptionTransitionCrossDissolve
                  animations:^{
                    [self updateVisibilityAndConnectors];
                  }
                  completion:nil];
}

- (void)setLastItem:(ActuationWorklogItem*)item {
  if (!item) {
    [self removeLastItem];
    return;
  }

  NSInteger count = (NSInteger)_itemViews.count;
  if (count == 0) {
    [self addItem:item];
    return;
  }

  ActuationWorklogItemView* lastView = _itemViews.lastObject;
  [UIView transitionWithView:self
                    duration:kAnimationDuration
                     options:UIViewAnimationOptionTransitionCrossDissolve
                  animations:^{
                    [lastView configureWithItem:item];
                    [self updateVisibilityAndConnectors];
                  }
                  completion:nil];
}

- (void)setChip:(ActuationWorklogChip*)chip {
  if (!chip || !self.actuating) {
    [self setChipVisible:NO];
    [self updateVisibilityAndConnectors];
    return;
  }

  BOOL chipAlreadyVisible = !_chipContainer.hidden;
  if (!chipAlreadyVisible) {
    [_toolChipView updateText:chip.text icon:chip.icon];
    [self setChipVisible:YES];
    [self updateVisibilityAndConnectors];
    return;
  }

  ActorToolChipView* chipView = _toolChipView;
  [UIView transitionWithView:_toolChipView
                    duration:kAnimationDuration
                     options:UIViewAnimationOptionTransitionCrossDissolve
                  animations:^{
                    [chipView updateText:chip.text icon:chip.icon];
                  }
                  completion:nil];

  [UIView animateWithDuration:kSpringAnimationDuration
                        delay:0.0
       usingSpringWithDamping:kSpringDamping
        initialSpringVelocity:0.0
                      options:UIViewAnimationOptionCurveEaseInOut
                   animations:^{
                     [self layoutIfNeeded];
                   }
                   completion:nil];
}

- (void)reset {
  for (UIView* view in [_itemsStackView.arrangedSubviews copy]) {
    [view removeFromSuperview];
  }
  [_itemViews removeAllObjects];
  _collapsed = NO;
  _chipContainer.hidden = YES;
  _chipContainer.alpha = 0.0;
}

#pragma mark - ActuationWorklogItemViewDelegate

- (void)worklogItemViewDidTapItem:(ActuationWorklogItemView*)itemView {
  if (_itemViews.count > 0 && itemView == _itemViews[0]) {
    [self setCollapsed:!_collapsed animated:YES];
  }
}

- (void)worklogItemView:(ActuationWorklogItemView*)itemView
    didTapAccessoryItem:(ActuationWorklogAccessoryItem*)accessoryItem {
  [self.delegate worklogView:self didTapAccessoryItem:accessoryItem];
}

#pragma mark - Private

// Sets the collapsed state. If `animated` is set, the view will collapse or
// expand with optional cross-dissolve animation.
- (void)setCollapsed:(BOOL)collapsed animated:(BOOL)animated {
  if (_collapsed == collapsed) {
    return;
  }
  _collapsed = collapsed;

  if (animated) {
    [UIView transitionWithView:self
                      duration:kAnimationDuration
                       options:UIViewAnimationOptionTransitionCrossDissolve
                    animations:^{
                      [self updateVisibilityAndConnectors];
                    }
                    completion:nil];
  } else {
    [self updateVisibilityAndConnectors];
  }
}

// Synchronizes subview visibility and timeline connector styles with the
// current `_collapsed` state. In collapsed mode, only the header item and
// any currently active in-progress item remain visible.
- (void)updateVisibilityAndConnectors {
  NSInteger count = (NSInteger)_itemViews.count;
  if (count == 0) {
    return;
  }

  // Collapsing is only meaningful when multiple items exist in the worklog.
  BOOL shouldCollapse = _collapsed && (count > 1);
  BOOL actuating = self.actuating;
  // Keep the trailing item visible during collapse while it is in progress.
  // Freeform items aren't timeline steps, so they collapse like past steps.
  BOOL showLast =
      shouldCollapse && actuating && [self isTimelineItemAtIndex:count - 1];
  for (NSInteger i = 0; i < count; ++i) {
    ActuationWorklogItemView* view = _itemViews[i];
    BOOL isFirst = (i == 0);
    BOOL isLast = (i == count - 1);
    // Only the trailing item of an ongoing actuation is in progress.
    view.current = isLast && actuating;
    // In collapsed mode, only show the header and any active in-progress items.
    BOOL shouldBeVisible = !shouldCollapse || isFirst || (showLast && isLast);

    // Unhide expanding items at alpha 0 so they fade in smoothly.
    if (shouldBeVisible && view.hidden) {
      view.hidden = NO;
      view.alpha = 0.0;
    }

    // The first item acts as the collapse toggle when multiple items exist.
    if (isFirst) {
      view.collapsible = (count > 1);
      [view setCollapsed:_collapsed animated:NO];
    }

    // Update timeline connector lines to match the current collapse state.
    view.connectorVisibility =
        shouldCollapse ? [self collapsedConnectorsAtIndex:i showLast:showLast]
                       : [self connectorsAtIndex:i];
    view.alpha = shouldBeVisible ? 1.0 : 0.0;
    view.hidden = !shouldBeVisible;
  }

  [self layoutIfNeeded];
}

// Removes the trailing timeline item from the log with an animated
// transition, synchronizing layout and connectors after removal.
- (void)removeLastItem {
  ActuationWorklogItemView* lastView = _itemViews.lastObject;
  if (!lastView) {
    return;
  }
  [_itemViews removeLastObject];

  if (_collapsed) {
    // Anchor starting visibility and layout frames synchronously before UIKit
    // takes the bitmap layer snapshot for the transition.
    [self updateVisibilityAndConnectors];
    [UIView transitionWithView:self
        duration:kAnimationDuration
        options:UIViewAnimationOptionTransitionCrossDissolve
        animations:^{
          [self updateVisibilityAndConnectors];
        }
        completion:^(BOOL finished) {
          [lastView removeFromSuperview];
        }];
  } else {
    [UIView animateWithDuration:kAnimationDuration
        animations:^{
          lastView.alpha = 0.0;
          lastView.hidden = YES;
          [self layoutIfNeeded];
        }
        completion:^(BOOL finished) {
          [lastView removeFromSuperview];
          [self updateVisibilityAndConnectors];
        }];
  }
}

// Sets the visibility of the tool chip container at the bottom of the worklog.
- (void)setChipVisible:(BOOL)visible {
  BOOL visibilityChanged = _chipContainer.hidden != !visible;
  if (!visibilityChanged) {
    return;
  }

  if (visible) {
    _chipContainer.hidden = NO;
    [self layoutIfNeeded];
  }

  UIView* chipContainer = _chipContainer;
  [UIView animateWithDuration:kAnimationDuration
                   animations:^{
                     chipContainer.alpha = visible ? 1.0 : 0.0;
                     chipContainer.hidden = !visible;
                     [self layoutIfNeeded];
                   }];
}

// Returns the connector line segments (top, bottom, both, or none) for an
// item at `index` when the worklog is in the expanded state.
- (ActuationWorklogConnectorVisibility)connectorsAtIndex:(NSInteger)index {
  NSInteger count = (NSInteger)_itemViews.count;
  BOOL hasChip = !_chipContainer.hidden;
  BOOL isLast = (index == count - 1);
  // Freeform items break the timeline, so segments only link adjacent timeline
  // items to avoid dangling dashes next to a freeform item.
  BOOL hasTop = [self isItemLinkedToNextAtIndex:index - 1];
  BOOL hasBottom = isLast ? hasChip : [self isItemLinkedToNextAtIndex:index];
  return ConnectorVisibility(hasTop, hasBottom);
}

// Returns the connector line segments for an item at `index` when the worklog
// is in the collapsed state, accounting for whether the last active item or
// tool chip is shown.
- (ActuationWorklogConnectorVisibility)
    collapsedConnectorsAtIndex:(NSInteger)index
                      showLast:(BOOL)showLast {
  NSInteger count = (NSInteger)_itemViews.count;
  NSInteger lastIndex = count - 1;
  BOOL hasChip = !_chipContainer.hidden;
  // When collapsed, only the first and (optionally) last items are visible, so
  // they are linked directly to each other.
  if (index == 0) {
    BOOL hasBottom =
        showLast ? [self isTimelineItemAtIndex:lastIndex] : hasChip;
    return ConnectorVisibility(NO, hasBottom);
  }
  if (showLast && index == lastIndex) {
    return ConnectorVisibility([self isTimelineItemAtIndex:0], hasChip);
  }
  return ActuationWorklogConnectorVisibility::kNone;
}

// Returns whether `index` is in bounds and refers to an item that is part of
// the timeline (i.e. not a freeform item).
- (BOOL)isTimelineItemAtIndex:(NSInteger)index {
  if (index < 0 || index >= (NSInteger)_itemViews.count) {
    return NO;
  }
  return IsTimelineStyle(_itemViews[index].item.style);
}

// Returns whether a connector links the item at `index` to the next item: both
// must be timeline items, and the first must not end with freeform text.
- (BOOL)isItemLinkedToNextAtIndex:(NSInteger)index {
  return [self isTimelineItemAtIndex:index] &&
         [self isTimelineItemAtIndex:index + 1] &&
         StyleLinksToNext(_itemViews[index].item.style);
}

@end
