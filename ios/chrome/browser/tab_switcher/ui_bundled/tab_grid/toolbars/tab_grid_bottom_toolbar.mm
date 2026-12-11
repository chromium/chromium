// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_bottom_toolbar.h"

#import <objc/runtime.h>

#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/keyboard/ui_bundled/UIKeyCommand+Chrome.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_new_tab_button.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbar_background.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbar_scrolling_background.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_grid_delegate.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_utils.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Minimal width for text buttons.
const CGFloat kButtonMinWidth = 44;

// Height for text buttons.
const CGFloat kButtonHeight = 44;
// Button font size.
const CGFloat kButtonFontSize = 17;
// Horizontal padding for buttons in compact mode.

const CGFloat kCompactButtonHorizontalPadding = 16;

const CGFloat kCompactButtonHorizontalPaddingPreiOS26 = 12;
// Minimum spacing between buttons.
const CGFloat kCompactMinButtonSpacing = 8;

// Returns the padding depending on the OS version.
CGFloat CompactButtonHorizontalPadding() {
  if (@available(iOS 26, *)) {
    return kCompactButtonHorizontalPadding;
  }

  return kCompactButtonHorizontalPaddingPreiOS26;
}

}  // namespace

@interface TabGridBottomToolbar () <SceneLayoutStateObserver>
@end

@implementation TabGridBottomToolbar {
  UIToolbar* _containerToolbar;
  TabGridNewTabButton* _smallNewTabButton;
  TabGridNewTabButton* _largeNewTabButton;
  UIButton* _doneButton;
  UIButton* _addToButton;
  UIButton* _closeTabsButton;
  UIButton* _shareButton;
  BOOL _scrolledToEdge;
  TabGridToolbarBackground* _backgroundView;
  TabGridToolbarScrollingBackground* _scrollBackgroundView;
  NSLayoutConstraint* _viewTopConstraint;
  // Required constraints keeping a minimum inset between the
  // `_largeNewTabButton` and the bottom/trailing edges.
  NSLayoutConstraint* _largeButtonBottomInsetConstraint;
  NSLayoutConstraint* _largeButtonTrailingInsetConstraint;
}

- (instancetype)initWithFrame:(CGRect)frame {
  self = [super initWithFrame:frame];
  if (self) {
    [self setupViews];
    [self updateLayout];
  }
  return self;
}

#pragma mark - UIView

- (void)didMoveToSuperview {
  if (IsIOSSoftLockEnabled()) {
    if (_scrollBackgroundView) {
      [self.superview.bottomAnchor
          constraintEqualToAnchor:_scrollBackgroundView.bottomAnchor]
          .active = YES;
    }
  } else {
    if (_backgroundView) {
      [self.superview.bottomAnchor
          constraintEqualToAnchor:_backgroundView.bottomAnchor]
          .active = YES;
    }
  }

  [self
      registerForTraitChanges:
          @[ UITraitVerticalSizeClass.class, UITraitHorizontalSizeClass.class ]
                   withAction:@selector(updateLayout)];
  [super didMoveToSuperview];
}

// Returns intrinsicContentSize based on the content of the toolbar.
// When showing the floating Button the contentsize for the toolbar should be
// zero so that the toolbar isn't accounted for when calculating the bottom
// insets of the container view.
- (CGSize)intrinsicContentSize {
  if (!_largeNewTabButton.hidden) {
    return CGSizeZero;
  }
  if ((self.verticalSidebarActive || IsChromeNextIaEnabled()) &&
      self.mode != TabGridMode::kSelection) {
    return CGSizeZero;
  }
  return _containerToolbar.intrinsicContentSize;
}

#pragma mark - Public

- (void)setIsInTabGroupView:(BOOL)isInTabGroupView {
  if (_isInTabGroupView == isInTabGroupView) {
    return;
  }
  _isInTabGroupView = isInTabGroupView;
  [self updateLayout];
}

- (void)setPage:(TabGridPage)page {
  if (_page == page) {
    return;
  }
  _page = page;
  _smallNewTabButton.page = page;
  _largeNewTabButton.page = page;
  [self updateLayout];
}

- (void)setMode:(TabGridMode)mode {
  if (_mode == mode) {
    return;
  }
  _mode = mode;
  // Reset selected tabs count when mode changes.
  self.selectedTabsCount = 0;
  [self updateLayout];
}

- (void)setSelectedTabsCount:(int)count {
  _selectedTabsCount = count;
  [self updateCloseTabsButtonTitle];
}

- (void)setVerticalSidebarActive:(BOOL)verticalSidebarActive {
  if (_verticalSidebarActive == verticalSidebarActive) {
    return;
  }
  _verticalSidebarActive = verticalSidebarActive;
  [self updateLayout];
}

- (void)setNewTabButtonEnabled:(BOOL)enabled {
  _smallNewTabButton.enabled = enabled;
  _largeNewTabButton.enabled = enabled;
}

- (void)setDoneButtonEnabled:(BOOL)enabled {
  _doneButton.enabled = enabled;
}

- (void)setIncognitoBackgroundHidden:(BOOL)hidden {
  [_scrollBackgroundView hideIncognitoToolbarBackground:hidden];
  [self updateBackgroundVisibility];
}

- (void)setScrollViewScrolledToEdge:(BOOL)scrolledToEdge {
  if (scrolledToEdge == _scrolledToEdge) {
    return;
  }

  _scrolledToEdge = scrolledToEdge;

  [self updateBackgroundVisibility];
}

- (void)setBackgroundContentOffset:(CGPoint)backgroundContentOffset
                          animated:(BOOL)animated {
  [_scrollBackgroundView setContentOffset:backgroundContentOffset
                                 animated:animated];
}

- (void)updateNewTabButtonBackgroundColor:(UIColor*)backgroundColor {
  _smallNewTabButton.buttonColor = backgroundColor;
  _largeNewTabButton.buttonColor = backgroundColor;
}

#pragma mark Close Tabs

- (void)setCloseTabsButtonEnabled:(BOOL)enabled {
  _closeTabsButton.enabled = enabled;
}

#pragma mark Share Tabs

- (void)setShareTabsButtonEnabled:(BOOL)enabled {
  _shareButton.enabled = enabled;
}

#pragma mark Add To

- (void)setAddToButtonMenu:(UIMenu*)menu {
  _addToButton.menu = menu;
}

- (void)setAddToButtonEnabled:(BOOL)enabled {
  _addToButton.enabled = enabled;
}

#pragma mark - SceneLayoutStateObserver

- (void)layoutState:(SceneLayoutState*)layoutState
    didChangeAppBarPosition:(AppBarPosition)appBarPosition {
  [self updateLayout];
}

#pragma mark - Private

// Returns a new button to be used.
- (UIButton*)createButtonWithTitle:(NSString*)title
                             image:(UIImage*)image
                    targetSelector:(SEL)targetSelector {
  UIButton* button;

  if (@available(iOS 26, *)) {
    UIButtonConfiguration* buttonConfiguration;
    if ([UIButtonConfiguration
            respondsToSelector:@selector(prominentGlassButtonConfiguration)]) {
      buttonConfiguration =
          [UIButtonConfiguration prominentGlassButtonConfiguration];
    } else {
      buttonConfiguration = [UIButtonConfiguration glassButtonConfiguration];
    }
    buttonConfiguration.title = title;
    buttonConfiguration.image = image;
    button = [UIButton buttonWithConfiguration:buttonConfiguration
                                 primaryAction:nil];
    button.tintColor = UIColor.clearColor;
  } else {
    button = [UIButton systemButtonWithPrimaryAction:nil];
    button.tintColor = UIColor.whiteColor;
    [button setTitle:title forState:UIControlStateNormal];
    [button setImage:image forState:UIControlStateNormal];
  }

  button.titleLabel.font = [UIFont systemFontOfSize:kButtonFontSize];
  button.translatesAutoresizingMaskIntoConstraints = NO;
  [button.heightAnchor constraintEqualToConstant:kButtonHeight].active = YES;

  if (@available(iOS 26, *)) {
    [button.widthAnchor constraintGreaterThanOrEqualToConstant:kButtonMinWidth]
        .active = YES;
  }

  if (targetSelector) {
    [button addTarget:self
                  action:targetSelector
        forControlEvents:UIControlEventTouchUpInside];
  }

  return button;
}

// Constraints for the selection mode.
- (NSArray<NSLayoutConstraint*>*)constraintsForSelectionMode {
  NSMutableArray<NSLayoutConstraint*>* constraints =
      [NSMutableArray arrayWithArray:@[
        // Vertical layout:
        [_closeTabsButton.centerYAnchor
            constraintEqualToAnchor:_containerToolbar.centerYAnchor],
        [_shareButton.centerYAnchor
            constraintEqualToAnchor:_containerToolbar.centerYAnchor],
        [_addToButton.centerYAnchor
            constraintEqualToAnchor:_containerToolbar.centerYAnchor],

        // Horizontal layout:
        [_closeTabsButton.leadingAnchor
            constraintEqualToAnchor:_containerToolbar.leadingAnchor
                           constant:CompactButtonHorizontalPadding()],
        [_shareButton.centerXAnchor
            constraintEqualToAnchor:_containerToolbar.centerXAnchor],
        [_addToButton.trailingAnchor
            constraintEqualToAnchor:_containerToolbar.trailingAnchor
                           constant:-CompactButtonHorizontalPadding()],
        [_shareButton.leadingAnchor
            constraintGreaterThanOrEqualToAnchor:_closeTabsButton.trailingAnchor
                                        constant:kCompactMinButtonSpacing],
        [_addToButton.leadingAnchor
            constraintGreaterThanOrEqualToAnchor:_shareButton.trailingAnchor
                                        constant:kCompactMinButtonSpacing],
      ]];
  return constraints;
}

// Constraints for the regular compact mode.
- (NSArray<NSLayoutConstraint*>*)constraintsForCompactMode {
  NSMutableArray<NSLayoutConstraint*>* constraints =
      [NSMutableArray arrayWithArray:@[
        // Vertical layout:
        [_smallNewTabButton.centerYAnchor
            constraintEqualToAnchor:_containerToolbar.centerYAnchor],
        [_doneButton.centerYAnchor
            constraintEqualToAnchor:_containerToolbar.centerYAnchor],

        // Horizontal layout:
        [_doneButton.trailingAnchor
            constraintEqualToAnchor:_containerToolbar.trailingAnchor
                           constant:-CompactButtonHorizontalPadding()],
        [_smallNewTabButton.centerXAnchor
            constraintEqualToAnchor:_containerToolbar.centerXAnchor],
        [_doneButton.leadingAnchor
            constraintGreaterThanOrEqualToAnchor:_smallNewTabButton
                                                     .trailingAnchor
                                        constant:kCompactMinButtonSpacing],
      ]];
  return constraints;
}

// Constraints for the floating mode.
- (NSArray<NSLayoutConstraint*>*)constraintsForFloatingMode {
  _largeButtonBottomInsetConstraint = [_largeNewTabButton.bottomAnchor
      constraintLessThanOrEqualToAnchor:self.bottomAnchor];
  _largeButtonTrailingInsetConstraint = [_largeNewTabButton.trailingAnchor
      constraintLessThanOrEqualToAnchor:self.trailingAnchor];
  [self updateFloatingButtonInsets];

  NSLayoutConstraint* largeButtonTrailingSafeAreaConstraint =
      [_largeNewTabButton.trailingAnchor
          constraintEqualToAnchor:self.safeAreaLayoutGuide.trailingAnchor];
  largeButtonTrailingSafeAreaConstraint.priority = UILayoutPriorityDefaultHigh;
  NSLayoutConstraint* largeButtonBottomSafeAreaConstraint =
      [_largeNewTabButton.bottomAnchor
          constraintEqualToAnchor:self.safeAreaLayoutGuide.bottomAnchor];
  largeButtonBottomSafeAreaConstraint.priority = UILayoutPriorityDefaultHigh;

  return @[
    // Vertical layout:
    _largeButtonBottomInsetConstraint,
    largeButtonBottomSafeAreaConstraint,
    // Horizontal layout:
    _largeButtonTrailingInsetConstraint,
    largeButtonTrailingSafeAreaConstraint,
  ];
}

// Updates the minimum insets of the `_largeNewTabButton` based on the size
// class.
- (void)updateFloatingButtonInsets {
  BOOL isRegularRegular =
      self.traitCollection.horizontalSizeClass ==
          UIUserInterfaceSizeClassRegular &&
      self.traitCollection.verticalSizeClass == UIUserInterfaceSizeClassRegular;
  CGFloat inset = isRegularRegular ? kTabGridFloatingButtonInsetIPad
                                   : kTabGridFloatingButtonInset;
  _largeButtonBottomInsetConstraint.constant = -inset;
  _largeButtonTrailingInsetConstraint.constant = -inset;
}

// Setup container toolbar, buttons and constraints.
- (void)setupViews {
  // Background.
  [self createScrolledBackgrounds];

  // Container toolbar.
  _containerToolbar = [[UIToolbar alloc] initWithFrame:CGRectZero];
  _containerToolbar.translatesAutoresizingMaskIntoConstraints = NO;
  [_containerToolbar setBackgroundImage:[[UIImage alloc] init]
                     forToolbarPosition:UIBarPositionAny
                             barMetrics:UIBarMetricsDefault];

  [self addSubview:_containerToolbar];

  // Done button.
  _doneButton = [self
      createButtonWithTitle:l10n_util::GetNSString(IDS_IOS_TAB_GRID_DONE_BUTTON)
                      image:nil
             targetSelector:@selector(doneButtonTapped:)];
  _doneButton.role = UIButtonRolePrimary;
  _doneButton.accessibilityIdentifier = kTabGridExitTabGridButtonIdentifier;
  _doneButton.titleLabel.font = [UIFont boldSystemFontOfSize:kButtonFontSize];
  [_containerToolbar addSubview:_doneButton];

  // Small New Tab button.
  _smallNewTabButton = [[TabGridNewTabButton alloc] initWithLargeSize:NO];
  [_smallNewTabButton addTarget:self
                         action:@selector(newTabButtonTapped:)
               forControlEvents:UIControlEventTouchUpInside];
  _smallNewTabButton.translatesAutoresizingMaskIntoConstraints = NO;
  _smallNewTabButton.page = self.page;
  [_containerToolbar addSubview:_smallNewTabButton];

  // Large New Tab button.
  _largeNewTabButton = [[TabGridNewTabButton alloc] initWithLargeSize:YES];
  [_largeNewTabButton addTarget:self
                         action:@selector(newTabButtonTapped:)
               forControlEvents:UIControlEventTouchUpInside];
  _largeNewTabButton.translatesAutoresizingMaskIntoConstraints = NO;
  _largeNewTabButton.page = self.page;
  [self addSubview:_largeNewTabButton];

  // Add To button.
  _addToButton = [self createButtonWithTitle:l10n_util::GetNSString(
                                                 IDS_IOS_TAB_GRID_ADD_TO_BUTTON)
                                       image:nil
                              targetSelector:nil];
  _addToButton.accessibilityIdentifier = kTabGridEditAddToButtonIdentifier;
  _addToButton.showsMenuAsPrimaryAction = YES;
  [_containerToolbar addSubview:_addToButton];

  // Share button.
  _shareButton =
      [self createButtonWithTitle:nil
                            image:SymbolWithPointSize(SymbolShare,
                                                      kSymbolActionPointSize)
                   targetSelector:@selector(shareSelectedTabs:)];
  _shareButton.accessibilityIdentifier = kTabGridEditShareButtonIdentifier;
  [_containerToolbar addSubview:_shareButton];

  // Close Tabs button.
  _closeTabsButton = [self createButtonWithTitle:nil
                                           image:nil
                                  targetSelector:@selector(closeSelectedTabs:)];
  _closeTabsButton.accessibilityIdentifier =
      kTabGridEditCloseTabsButtonIdentifier;
  [self updateCloseTabsButtonTitle];
  [_containerToolbar addSubview:_closeTabsButton];

  // Apply constraints.
  [NSLayoutConstraint activateConstraints:@[
    [_containerToolbar.bottomAnchor
        constraintEqualToAnchor:self.safeAreaLayoutGuide.bottomAnchor],
    [_containerToolbar.leadingAnchor
        constraintEqualToAnchor:self.safeAreaLayoutGuide.leadingAnchor],
    [_containerToolbar.trailingAnchor
        constraintEqualToAnchor:self.safeAreaLayoutGuide.trailingAnchor],
    [_containerToolbar.heightAnchor
        constraintEqualToConstant:kTabGridBottomToolbarHeight],
  ]];
  [NSLayoutConstraint activateConstraints:[self constraintsForCompactMode]];
  [NSLayoutConstraint activateConstraints:[self constraintsForSelectionMode]];
  [NSLayoutConstraint activateConstraints:[self constraintsForFloatingMode]];
}

// Updates the `_closeTabsButton` title.
- (void)updateCloseTabsButtonTitle {
  [_closeTabsButton
      setTitle:l10n_util::GetPluralNSStringF(IDS_IOS_TAB_GRID_CLOSE_TABS_BUTTON,
                                             _selectedTabsCount)
      forState:UIControlStateNormal];
}

// Updates the bottom toolbar layout.
- (void)updateLayout {
  // Search mode doesn't have bottom toolbar or floating buttons, Handle it and
  // return early in that case.
  [self hideAllButtons];
  [self updateFloatingButtonInsets];

  BOOL useCompactLayout = [self shouldUseCompactLayout];
  BOOL hideToolbar;
  hideToolbar = self.mode == TabGridMode::kSearch;

  BOOL appBarAvailable =
      self.layoutState.appBarPosition != AppBarPosition::kNone;
  if (IsChromeNextIaEnabled() && appBarAvailable) {
    // If the App Bar is available (iPhone), the bottom toolbar buttons should
    // be hidden in the Tab Grid's non-selection states.
    hideToolbar =
        self.mode == TabGridMode::kSearch || self.mode == TabGridMode::kNormal;
  }

  if (self.verticalSidebarActive) {
    // The vertical sidebar shows Done in every mode (and New Tab in normal
    // mode), leaving only the selection row to the toolbar.
    hideToolbar = self.mode != TabGridMode::kSelection;
  }

  _viewTopConstraint.active = NO;

  if (hideToolbar) {
    self.hidden = YES;
    [self updateBackgroundVisibility];
    [self invalidateIntrinsicContentSize];
    return;
  }

  self.hidden = NO;

  if (self.mode == TabGridMode::kSelection) {
    _closeTabsButton.hidden = NO;
    _shareButton.hidden = NO;
    _addToButton.hidden = NO;
    _viewTopConstraint =
        [self.topAnchor constraintEqualToAnchor:_containerToolbar.topAnchor];
    _viewTopConstraint.active = YES;
    _containerToolbar.hidden = NO;
    [self updateBackgroundVisibility];
    [self invalidateIntrinsicContentSize];
    return;
  }

  if (useCompactLayout) {
    if (self.page == TabGridPageTabGroups) {
      _doneButton.hidden = NO;
      _smallNewTabButton.hidden = NO;
    } else if (self.isInTabGroupView) {
      _smallNewTabButton.hidden = NO;
    } else {
      _smallNewTabButton.hidden = NO;
      _doneButton.hidden = NO;
    }
    _viewTopConstraint =
        [self.topAnchor constraintEqualToAnchor:_containerToolbar.topAnchor];
    _viewTopConstraint.active = YES;
    _containerToolbar.hidden = NO;
    [self updateBackgroundVisibility];
    [self invalidateIntrinsicContentSize];
    return;
  }

  _largeNewTabButton.hidden = NO;
  _viewTopConstraint =
      [self.topAnchor constraintEqualToAnchor:_largeNewTabButton.topAnchor];
  _viewTopConstraint.active = YES;
  _containerToolbar.hidden = YES;
  [self updateBackgroundVisibility];
  [self invalidateIntrinsicContentSize];
}

// Returns YES if the `_largeNewTabButton` is showing on the toolbar.
- (BOOL)isShowingFloatingButton {
  return !_largeNewTabButton.hidden;
}

// Returns YES if should use compact bottom toolbar layout.
- (BOOL)shouldUseCompactLayout {
  return self.traitCollection.verticalSizeClass ==
             UIUserInterfaceSizeClassRegular &&
         self.traitCollection.horizontalSizeClass ==
             UIUserInterfaceSizeClassCompact;
}

// Creates and configures the two background for the scrolled in the
// middle/scrolled to the top states.
- (void)createScrolledBackgrounds {
  _scrolledToEdge = YES;

  if (@available(iOS 26, *)) {
    return;
  }

  if (IsIOSSoftLockEnabled()) {
    _scrollBackgroundView = [[TabGridToolbarScrollingBackground alloc] init];
    _scrollBackgroundView.translatesAutoresizingMaskIntoConstraints = NO;
    [self addSubview:_scrollBackgroundView];
    AddSameConstraintsToSides(self, _scrollBackgroundView,
                              LayoutSides::kTop | LayoutSides::kHorizontal);
  } else {
    _backgroundView =
        [[TabGridToolbarBackground alloc] initWithFrame:self.frame];
    _backgroundView.translatesAutoresizingMaskIntoConstraints = NO;
    [self addSubview:_backgroundView];
    AddSameConstraintsToSides(self, _backgroundView,
                              LayoutSides::kTop | LayoutSides::kHorizontal);
  }
}

// Updates the visibility of the backgrounds based on the state of the TabGrid.
- (void)updateBackgroundVisibility {
  BOOL scrolledToBottomHidden =
      _hideScrolledToEdgeBackground ||
      ([self isShowingFloatingButton] || !_scrolledToEdge);
  BOOL scrolledBackgroundViewHidden =
      [self isShowingFloatingButton] || _scrolledToEdge;
  if (IsIOSSoftLockEnabled()) {
    [_scrollBackgroundView
            updateBackgroundsForPage:self.page
                scrolledToEdgeHidden:scrolledToBottomHidden
        scrolledBackgroundViewHidden:scrolledBackgroundViewHidden];
  } else {
    [_backgroundView setScrolledOverContentBackgroundViewHidden:
                         scrolledBackgroundViewHidden];
    [_backgroundView
        setScrolledToEdgeBackgroundViewHidden:scrolledToBottomHidden];
  }
}

// Hides all buttons from superView.
- (void)hideAllButtons {
  _doneButton.hidden = YES;
  _addToButton.hidden = YES;
  _closeTabsButton.hidden = YES;
  _shareButton.hidden = YES;
  _smallNewTabButton.hidden = YES;
  _largeNewTabButton.hidden = YES;
}

#pragma mark - UIResponder

- (NSArray<UIKeyCommand*>*)keyCommands {
  return @[ UIKeyCommand.cr_closeAll, UIKeyCommand.cr_close ];
}

- (BOOL)canPerformAction:(SEL)action withSender:(id)sender {
  if (sel_isEqual(action, @selector(keyCommand_closeAll))) {
    return _doneButton.enabled;
  }
  if (sel_isEqual(action, @selector(keyCommand_close))) {
    return _doneButton.enabled;
  }
  return [super canPerformAction:action withSender:sender];
}

- (void)keyCommand_closeAll {
  base::RecordAction(base::UserMetricsAction("MobileKeyCommandCloseAll"));
  [self.buttonsDelegate closeAllButtonTapped:nil];
}

- (void)keyCommand_close {
  base::RecordAction(base::UserMetricsAction(kMobileKeyCommandClose));
  [self doneButtonTapped:nil];
}

#pragma mark - Control actions

- (void)doneButtonTapped:(id)sender {
  if (_doneButton.enabled) {
    [self.buttonsDelegate exitTabGridButtonTapped:sender];
  }
}

- (void)newTabButtonTapped:(id)sender {
  if (_largeNewTabButton.enabled || _smallNewTabButton.enabled) {
    [self.buttonsDelegate newTabButtonTapped:sender];
  }
}

- (void)closeSelectedTabs:(id)sender {
  if (_closeTabsButton.enabled) {
    [self.buttonsDelegate closeSelectedTabs:sender];
  }
}

- (void)shareSelectedTabs:(id)sender {
  if (_shareButton.enabled) {
    [self.buttonsDelegate shareSelectedTabs:sender];
  }
}

#pragma mark - Setters

- (void)setHideScrolledToEdgeBackground:(BOOL)hideScrolledToEdgeBackground {
  if (_hideScrolledToEdgeBackground == hideScrolledToEdgeBackground) {
    return;
  }
  _hideScrolledToEdgeBackground = hideScrolledToEdgeBackground;
  [self updateBackgroundVisibility];
}

- (void)setLayoutState:(SceneLayoutState*)layoutState {
  if (_layoutState == layoutState) {
    return;
  }
  if (_layoutState) {
    [_layoutState removeObserver:self];
  }
  _layoutState = layoutState;
  if (_layoutState) {
    [_layoutState addObserver:self];
  }
  [self updateLayout];
}

@end
