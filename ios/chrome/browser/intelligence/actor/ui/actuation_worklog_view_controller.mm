// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_controller.h"

#import "ios/chrome/browser/intelligence/actor/ui/actuation_suggestions_presenter.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_compact_view.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_consumer.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"

@interface ActuationWorklogViewController () <
    ActuationWorklogCompactViewDelegate>
@end

@implementation ActuationWorklogViewController {
  // Current step layout. Visible in `ActuationWorklogDisplayModeCompact`.
  ActuationWorklogCompactView* _compactView;
  // Height of `_compactView`. Adjusted dynamically when its content changes.
  NSLayoutConstraint* _compactHeightConstraint;
}

#pragma mark - Public

- (instancetype)init {
  self = [super initWithNibName:nil bundle:nil];
  if (self) {
    _displayMode = ActuationWorklogDisplayModeCompact;
  }
  return self;
}

- (void)setDisplayMode:(ActuationWorklogDisplayMode)displayMode {
  if (_displayMode == displayMode) {
    return;
  }
  _displayMode = displayMode;
  [self updateVisibility];
}

- (CGFloat)heightForDisplayMode:(ActuationWorklogDisplayMode)mode {
  switch (mode) {
    case ActuationWorklogDisplayModeMinimized:
    case ActuationWorklogDisplayModeExpanded:
      return 0.0;
    case ActuationWorklogDisplayModeCompact:
      return _compactHeightConstraint.constant;
  }
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.view.backgroundColor = [UIColor colorNamed:kPrimaryBackgroundColor];
  [self setupSubviews];
  [self setupConstraints];
  [self updateVisibility];
}

#pragma mark - ActuationWorklogConsumer

- (void)updateWorklogWithItem:(ActuationWorklogItem*)item
                         chip:(ActuationWorklogChip*)chip
                     animated:(BOOL)animated {
  if (!item) {
    return;
  }
  [_compactView transitionToItem:item chip:chip animated:animated];
}

- (void)setLastItem:(ActuationWorklogItem*)item
               chip:(ActuationWorklogChip*)chip {
  [_compactView transitionToItem:item chip:chip animated:NO];
  [self notifyHeightDidChange];
}

- (void)reset {
  [_compactView reset];
  _compactHeightConstraint.constant = 0.0;
  [self notifyHeightDidChange];
}

#pragma mark - ActuationWorklogCompactViewDelegate

- (void)worklogCompactView:(ActuationWorklogCompactView*)view
           didChangeHeight:(CGFloat)targetHeight {
  _compactHeightConstraint.constant = targetHeight;
  [self notifyHeightDidChange];
}

#pragma mark - ActuationWorklogItemViewDelegate

- (void)worklogItemViewDidTapItem:(ActuationWorklogItemView*)itemView {
  // Compact worklog items are not collapsible.
}

- (void)worklogItemView:(ActuationWorklogItemView*)itemView
    didTapAccessoryItem:(ActuationWorklogAccessoryItem*)accessoryItem {
  [self.suggestionsPresenter showSuggestionsPickerForAccessory:accessoryItem];
}

#pragma mark - Private

// Creates the view hierarchy.
- (void)setupSubviews {
  _compactView = [[ActuationWorklogCompactView alloc] init];
  _compactView.accessibilityIdentifier = kCompactWorklogAccessibilityIdentifier;
  _compactView.delegate = self;
  _compactView.itemDelegate = self;
  _compactView.translatesAutoresizingMaskIntoConstraints = NO;
  [self.view addSubview:_compactView];
}

// Configures layout constraints.
- (void)setupConstraints {
  _compactHeightConstraint =
      [_compactView.heightAnchor constraintEqualToConstant:0.0];
  _compactHeightConstraint.active = YES;

  AddSameConstraintsToSidesWithInsets(
      _compactView, self.view, LayoutSides::kTop | LayoutSides::kHorizontal,
      NSDirectionalEdgeInsetsMake(
          0.0, intelligence::actor::kTimelineLeadingInset, 0.0, 0.0));
}

// Updates visibility of the subviews for `_displayMode`. The view's own
// visibility is owned by the host.
- (void)updateVisibility {
  _compactView.hidden = _displayMode != ActuationWorklogDisplayModeCompact;
}

// Notifies the delegate that the fitting heights may have changed.
- (void)notifyHeightDidChange {
  [self.delegate worklogViewControllerDidChangeHeight:self];
}

@end
