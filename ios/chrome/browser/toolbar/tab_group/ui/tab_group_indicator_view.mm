// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/tab_group/ui/tab_group_indicator_view.h"

#import <optional>

#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/strings/sys_string_conversions.h"
#import "components/tab_groups/tab_group_id.h"
#import "ios/chrome/browser/menu/ui_bundled/action_factory.h"
#import "ios/chrome/browser/saved_tab_groups/ui/face_pile_providing.h"
#import "ios/chrome/browser/saved_tab_groups/ui/tab_group_removal_type.h"
#import "ios/chrome/browser/share_kit/model/sharing_state.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/color_palette/tab_group_color_palette.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_constants.h"
#import "ios/chrome/browser/toolbar/tab_group/ui/tab_group_indicator_constants.h"
#import "ios/chrome/browser/toolbar/tab_group/ui/tab_group_indicator_mutator.h"
#import "ios/chrome/browser/toolbar/tab_group/ui/tab_group_indicator_removal_commands.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_height_delegate.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

using tab_groups::SharingState;

namespace {

// Menu identifiers.
// Try to address a crash related to UIMenu and UIAction handling by UIKit
// (see http://crbug.com/424069384). The fix ensures UIMenu objects have
// non-empty titles and unique identifiers.
NSString* const kSharedActionsMenuIdentifier = @"kSharedActionsMenuIdentifier";
NSString* const kEditActionsMenuIdentifier = @"kEditActionsMenuIdentifier";
NSString* const kDestructiveActionsMenuIdentifier =
    @"kDestructiveActionsMenuIdentifier";

}  // namespace

@implementation TabGroupIndicatorView {
  // Stores the tab group informations.
  std::optional<tab_groups::TabGroupId> _tabGroupID;
  NSString* _groupTitle;
  TabGroupColorPalette* _tabGroupColorPalette;

  // Tracks if the view is available.
  BOOL _available;

  // Stack view that contains the group's information.
  UIStackView* _stackView;
  // Title label.
  UILabel* _titleView;
  // Dot view.
  UIView* _coloredDotView;
  // Separator view.
  UIView* _separatorView;
  // Button used to display the menu.
  UIButton* _menuButton;
  // The face pile view that displays the share button or the face pile.
  UIView* _facePileView;
  // Whether the share option is available.
  BOOL _shareAvailable;
  // Sharing state of the saved tab group.
  SharingState _sharingState;
  // Face pile provider.
  id<FacePileProviding> _facePileProvider;
}

- (instancetype)init {
  self = [super init];
  if (self) {
    self.accessibilityIdentifier = kTabGroupIndicatorViewIdentifier;
    self.isAccessibilityElement = YES;
    self.accessibilityTraits |= UIAccessibilityTraitButton;

    _titleView = [self titleView];
    _coloredDotView = [self coloredDotView];

    _stackView = [self stackView];
    _separatorView = [self setUpSeparatorView];
    _menuButton = [self menuButton];

    [_stackView addArrangedSubview:_coloredDotView];
    [_stackView addArrangedSubview:_titleView];

    [self addSubview:_stackView];
    [self addSubview:_menuButton];
    [self addSubview:_separatorView];

    [self setContraints];

    // Starts hidden, as there is no group title yet.
    self.hidden = YES;
    [self configureMenuButton];
  }
  return self;
}

#pragma mark - TabGroupIndicatorConsumer

- (void)setTabGroupID:(std::optional<tab_groups::TabGroupId>)groupID {
  if (_tabGroupID == groupID) {
    return;
  }
  _tabGroupID = groupID;
  [self menuInputsDidChange];
}

- (void)setTabGroupTitle:(NSString*)groupTitle
    tabGroupColorPalette:(TabGroupColorPalette*)tabGroupColorPalette {
  [self setGroupTitle:groupTitle];
  [self setTabGroupColor:tabGroupColorPalette];
}

- (void)setShareAvailable:(BOOL)shareAvailable {
  if (_shareAvailable == shareAvailable) {
    return;
  }
  _shareAvailable = shareAvailable;
  [self menuInputsDidChange];
}

- (void)setSharingState:(SharingState)state {
  if (_sharingState == state) {
    return;
  }
  _sharingState = state;
  [self menuInputsDidChange];
}

- (void)setFacePileProvider:(id<FacePileProviding>)facePileProvider {
  if (_facePileProvider == facePileProvider) {
    return;
  }

  _facePileProvider = facePileProvider;

  if ([_facePileView isDescendantOfView:self]) {
    [_facePileView removeFromSuperview];
  }

  _facePileView = _facePileProvider.facePileView;

  if (_facePileView) {
    _facePileView.translatesAutoresizingMaskIntoConstraints = NO;
    [_stackView addArrangedSubview:_facePileView];
  }
}

#pragma mark - Private

// Dismisses any presented menu, as it may be stale, and rebuilds it from the
// current inputs.
- (void)menuInputsDidChange {
  [_menuButton.contextMenuInteraction dismissMenu];
  [self configureMenuButton];
}

// Updates `hidden` from the current inputs and notifies the delegates if it
// changed.
- (void)visibilityInputsDidChange {
  BOOL hidden = _groupTitle == nil || !_available;
  if (hidden == self.hidden) {
    return;
  }
  self.hidden = hidden;
  [_toolbarHeightDelegate toolbarsHeightChanged];
  [_delegate tabGroupIndicatorViewVisibilityUpdated:!hidden];
}

// Returns the stack view.
- (UIStackView*)stackView {
  UIStackView* stackView = [[UIStackView alloc] init];
  stackView.axis = UILayoutConstraintAxisHorizontal;
  stackView.translatesAutoresizingMaskIntoConstraints = NO;
  stackView.alignment = UIStackViewAlignmentCenter;
  stackView.spacing = kTabGroupIndicatorSeparationMargin;
  return stackView;
}

// Returns the title label view.
- (UILabel*)titleView {
  UILabel* titleLabel = [[UILabel alloc] init];
  titleLabel.numberOfLines = 1;
  titleLabel.adjustsFontForContentSizeCategory = YES;
  titleLabel.translatesAutoresizingMaskIntoConstraints = NO;
  titleLabel.lineBreakMode = NSLineBreakByTruncatingTail;
  titleLabel.textColor = [UIColor colorNamed:kTextPrimaryColor];
  titleLabel.font =
      [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
  return titleLabel;
}

// Returns the group color dot view.
- (UIView*)coloredDotView {
  UIView* dotView = [[UIView alloc] initWithFrame:CGRectZero];
  dotView.translatesAutoresizingMaskIntoConstraints = NO;
  dotView.layer.cornerRadius = kTabGroupIndicatorColoredDotSize / 2;

  [NSLayoutConstraint activateConstraints:@[
    [dotView.heightAnchor
        constraintEqualToConstant:kTabGroupIndicatorColoredDotSize],
    [dotView.widthAnchor
        constraintEqualToConstant:kTabGroupIndicatorColoredDotSize],
  ]];

  return dotView;
}

// Sets the separator view up.
- (UIView*)setUpSeparatorView {
  UIView* separatorView = [[UIView alloc] init];
  separatorView.backgroundColor = [UIColor colorNamed:kToolbarShadowColor];
  separatorView.translatesAutoresizingMaskIntoConstraints = NO;
  return separatorView;
}

// Returns the menu button.
- (UIButton*)menuButton {
  UIButton* button = [[UIButton alloc] init];
  button.translatesAutoresizingMaskIntoConstraints = NO;
  button.showsMenuAsPrimaryAction = YES;
  [button addTarget:self
                action:@selector(menuButtonTapped:)
      forControlEvents:UIControlEventMenuActionTriggered];
  return button;
}

// Handles taps on the menu button.
- (void)menuButtonTapped:(id)sender {
  base::RecordAction(base::UserMetricsAction(
      _displayedOnNTP ? "MobileTabGroupIndicatorShowNTPMenu"
                      : "MobileTabGroupIndicatorShowMenu"));
}

// Configures the menu of `menuButton`.
- (void)configureMenuButton {
  __weak __typeof(self) weakSelf = self;
  std::optional<tab_groups::TabGroupId> groupID = _tabGroupID;
  MenuScenarioHistogram scenario =
      _displayedOnNTP ? kMenuScenarioHistogramTabGroupIndicatorNTPEntry
                      : kMenuScenarioHistogramTabGroupIndicatorEntry;
  ActionFactory* actionFactory =
      [[ActionFactory alloc] initWithScenario:scenario];

  NSMutableArray<UIMenuElement*>* menuElements = [[NSMutableArray alloc] init];

  // Shared actions.
  NSMutableArray<UIAction*>* sharedActions = [[NSMutableArray alloc] init];
  if (_sharingState != SharingState::kNotShared) {
    [sharedActions addObject:[actionFactory actionToManageTabGroupWithBlock:^{
                     [weakSelf.mutator manageGroup];
                   }]];
    [sharedActions addObject:[actionFactory actionToShowRecentActivity:^{
                     [weakSelf.mutator showRecentActivity];
                   }]];
  } else if (_shareAvailable) {
    [sharedActions addObject:[actionFactory actionToShareTabGroupWithBlock:^{
                     [weakSelf.mutator shareGroup];
                   }]];
  }
  if ([sharedActions count] > 0) {
    [menuElements addObject:[UIMenu menuWithTitle:@""
                                            image:nil
                                       identifier:kSharedActionsMenuIdentifier
                                          options:UIMenuOptionsDisplayInline
                                         children:[sharedActions copy]]];
  }

  // Edit actions.
  NSMutableArray<UIAction*>* editActions = [[NSMutableArray alloc] init];
  [editActions addObject:[actionFactory actionToRenameTabGroupWithBlock:^{
                 [weakSelf.mutator showTabGroupEdition];
               }]];
  [editActions addObject:[actionFactory actionToAddNewTabInGroupWithBlock:^{
                 [weakSelf.mutator addNewTabInGroup];
               }]];
  if (_sharingState == SharingState::kNotShared) {
    [editActions addObject:[actionFactory actionToUngroupTabGroupWithBlock:^{
                   [weakSelf
                       requestTabGroupRemoval:TabGroupRemovalType::kUngroup
                                      groupID:groupID];
                 }]];
  }
  [menuElements addObject:[UIMenu menuWithTitle:@""
                                          image:nil
                                     identifier:kEditActionsMenuIdentifier
                                        options:UIMenuOptionsDisplayInline
                                       children:[editActions copy]]];

  // Destructive actions.
  NSMutableArray<UIAction*>* destructiveActions = [[NSMutableArray alloc] init];
  [destructiveActions addObject:[actionFactory actionToCloseTabGroupWithBlock:^{
                        [weakSelf.mutator closeGroup];
                      }]];
  if (!_incognito) {
    switch (_sharingState) {
      case SharingState::kNotShared: {
        [destructiveActions
            addObject:[actionFactory actionToDeleteTabGroupWithBlock:^{
              [weakSelf requestTabGroupRemoval:TabGroupRemovalType::kDelete
                                       groupID:groupID];
            }]];
        break;
      }
      case SharingState::kShared: {
        [destructiveActions
            addObject:[actionFactory actionToLeaveSharedTabGroupWithBlock:^{
              [weakSelf requestTabGroupRemoval:TabGroupRemovalType::kLeaveShared
                                       groupID:groupID];
            }]];
        break;
      }
      case SharingState::kSharedAndOwned: {
        [destructiveActions
            addObject:[actionFactory actionToDeleteSharedTabGroupWithBlock:^{
              [weakSelf
                  requestTabGroupRemoval:TabGroupRemovalType::kDeleteShared
                                 groupID:groupID];
            }]];
        break;
      }
    }
  }
  [menuElements
      addObject:[UIMenu menuWithTitle:@""
                                image:nil
                           identifier:kDestructiveActionsMenuIdentifier
                              options:UIMenuOptionsDisplayInline
                             children:[destructiveActions copy]]];

  _menuButton.menu = [UIMenu menuWithChildren:[menuElements copy]];
}

// Forwards `removalType` for `groupID` to `tabGroupIndicatorRemovalHandler` if
// `groupID` is set.
- (void)requestTabGroupRemoval:(TabGroupRemovalType)removalType
                       groupID:(std::optional<tab_groups::TabGroupId>)groupID {
  if (!groupID) {
    return;
  }
  [self.tabGroupIndicatorRemovalHandler requestTabGroupRemoval:removalType
                                                       groupID:*groupID];
}

// Sets the constraints of the view.
- (void)setContraints {
  [NSLayoutConstraint activateConstraints:@[
    [_stackView.leadingAnchor
        constraintGreaterThanOrEqualToAnchor:self.leadingAnchor
                                    constant:kTabGroupIndicatorVerticalMargin],
    [_stackView.trailingAnchor
        constraintLessThanOrEqualToAnchor:self.trailingAnchor
                                 constant:-kTabGroupIndicatorVerticalMargin],
    [_stackView.topAnchor constraintEqualToAnchor:self.topAnchor],
    [_stackView.bottomAnchor constraintEqualToAnchor:self.bottomAnchor],
    [_stackView.centerXAnchor constraintEqualToAnchor:self.centerXAnchor],

    [_separatorView.leadingAnchor constraintEqualToAnchor:self.leadingAnchor],
    [_separatorView.trailingAnchor constraintEqualToAnchor:self.trailingAnchor],
    [_separatorView.topAnchor constraintEqualToAnchor:self.bottomAnchor],
    [_separatorView.heightAnchor
        constraintEqualToConstant:AlignValueToUpperPixel(
                                      kToolbarSeparatorHeight)],
  ]];

  AddSameConstraints(_menuButton, _stackView);
}

#pragma mark - Setters

- (void)setAvailable:(BOOL)available {
  if (_available == available) {
    return;
  }
  _available = available;
  [self visibilityInputsDidChange];
}

- (void)setIncognito:(BOOL)incognito {
  if (_incognito == incognito) {
    return;
  }
  _incognito = incognito;
  [self menuInputsDidChange];
}

- (void)setDisplayedOnNTP:(BOOL)displayedOnNTP {
  if (_displayedOnNTP == displayedOnNTP) {
    return;
  }
  _displayedOnNTP = displayedOnNTP;
  [self menuInputsDidChange];
}

- (void)setShowSeparator:(BOOL)showSeparator {
  _showSeparator = showSeparator;
  _separatorView.hidden = !showSeparator;
}

- (void)setGroupTitle:(NSString*)title {
  if (title == _groupTitle || [title isEqualToString:_groupTitle]) {
    return;
  }
  _groupTitle = [title copy];
  _titleView.text = title;

  self.accessibilityLabel =
      l10n_util::GetNSStringF(IDS_IOS_TAB_GROUP_INDICATOR_ACCESSIBILITY_TITLE,
                              base::SysNSStringToUTF16(title));
  [self visibilityInputsDidChange];
}

- (void)setTabGroupColor:(TabGroupColorPalette*)tabGroupColorPalette {
  if (_tabGroupColorPalette == tabGroupColorPalette) {
    return;
  }
  _tabGroupColorPalette = tabGroupColorPalette;
  _coloredDotView.backgroundColor = tabGroupColorPalette.commonColor;
}

@end
