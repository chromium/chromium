// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_vertical_sidebar_view_controller.h"

#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_paging.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_new_tab_button.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_grid_delegate.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_utils.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_vertical_sidebar_configuration.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Point size of the Search and overflow menu symbols, as in the top toolbar.
constexpr CGFloat kSymbolPointSize = 22;
// Point size of the tab count symbol shown by Done.
constexpr CGFloat kTabCountSymbolPointSize = 24;
// Font size of the tab count shown by Done.
constexpr CGFloat kTabCountFontSize = 13;
// Size of the box inside the tab count symbol that the count fits in.
constexpr CGFloat kTabCountLabelSize = 14;
// Size of each sidebar button, matching `TabGridNewTabButton` (small) and
// `VerticalSidebarView`'s item size.
constexpr CGFloat kButtonSize = 38;
// Alpha applied to the Done button's glyph and count while highlighted or
// dimmed.
constexpr CGFloat kHighlightedAlpha = 0.4;

// Returns a plain button showing `image` with deterministic `kButtonSize`
// bounds. The sidebar's pill already draws the glass background, so the button
// only draws its glyph.
UIButton* CreateSidebarButton(UIImage* image) {
  UIButtonConfiguration* configuration =
      [UIButtonConfiguration plainButtonConfiguration];
  configuration.image = image;
  configuration.contentInsets = NSDirectionalEdgeInsetsZero;
  // The tab grid is always dark.
  configuration.baseForegroundColor = UIColor.whiteColor;
  UIButton* button = [UIButton buttonWithConfiguration:configuration
                                         primaryAction:nil];
  button.translatesAutoresizingMaskIntoConstraints = NO;
  [NSLayoutConstraint activateConstraints:@[
    [button.widthAnchor constraintEqualToConstant:kButtonSize],
    [button.heightAnchor constraintEqualToConstant:kButtonSize],
  ]];
  return button;
}

// Whether the sidebar shows the overflow menu on `page`, like the top toolbar.
bool PageHasOverflowMenu(TabGridPage page) {
  switch (page) {
    case TabGridPageIncognitoTabs:
    case TabGridPageRegularTabs:
      return true;
    case TabGridPageTabGroups:
      return false;
  }
}

}  // namespace

// Done for the vertical sidebar, drawn as a tab count glyph: the count over
// a square symbol. Owns both subviews so `-updateConfiguration` drives
// enabled, highlight and dimmed styling for both together without fighting
// `UIButtonConfiguration`'s internal image view.
@interface TabGridVerticalSidebarDoneButton : UIButton

// The number of tabs shown.
@property(nonatomic, assign) NSUInteger tabCount;

@end

@implementation TabGridVerticalSidebarDoneButton {
  UIImageView* _symbolImageView;
  UILabel* _tabCountLabel;
}

- (instancetype)initWithFrame:(CGRect)frame {
  if ((self = [super initWithFrame:frame])) {
    UIButtonConfiguration* configuration =
        [UIButtonConfiguration plainButtonConfiguration];
    configuration.contentInsets = NSDirectionalEdgeInsetsZero;
    self.configuration = configuration;
    self.translatesAutoresizingMaskIntoConstraints = NO;
    [NSLayoutConstraint activateConstraints:@[
      [self.widthAnchor constraintEqualToConstant:kButtonSize],
      [self.heightAnchor constraintEqualToConstant:kButtonSize],
    ]];

    _symbolImageView = [[UIImageView alloc]
        initWithImage:SymbolTemplateWithPointSize(SymbolSquareNumber,
                                                  kTabCountSymbolPointSize)];
    _symbolImageView.translatesAutoresizingMaskIntoConstraints = NO;
    _symbolImageView.userInteractionEnabled = NO;
    [self addSubview:_symbolImageView];
    AddSameCenterConstraints(self, _symbolImageView);

    _tabCountLabel = [[UILabel alloc] init];
    _tabCountLabel.translatesAutoresizingMaskIntoConstraints = NO;
    _tabCountLabel.userInteractionEnabled = NO;
    _tabCountLabel.isAccessibilityElement = NO;
    _tabCountLabel.textAlignment = NSTextAlignmentCenter;
    // Shrinks wide counts to fit inside the square symbol, like the toolbar's
    // tab grid button.
    _tabCountLabel.adjustsFontSizeToFitWidth = YES;
    _tabCountLabel.minimumScaleFactor = 0.1;
    _tabCountLabel.baselineAdjustment = UIBaselineAdjustmentAlignCenters;
    [self addSubview:_tabCountLabel];
    AddSameCenterConstraints(self, _tabCountLabel);
    [NSLayoutConstraint activateConstraints:@[
      [_tabCountLabel.widthAnchor constraintEqualToConstant:kTabCountLabelSize],
      [_tabCountLabel.heightAnchor
          constraintEqualToConstant:kTabCountLabelSize],
    ]];

    [self updateTabCount];
    [self updateAppearance];
  }
  return self;
}

- (void)setTabCount:(NSUInteger)tabCount {
  if (_tabCount == tabCount) {
    return;
  }
  _tabCount = tabCount;
  [self updateTabCount];
}

#pragma mark - UIButton

- (void)updateConfiguration {
  [super updateConfiguration];
  [self updateAppearance];
}

#pragma mark - UIView

- (void)tintColorDidChange {
  [super tintColorDidChange];
  [self updateAppearance];
}

#pragma mark - Private

// Shows `tabCount`, and sets it as the accessibility value.
- (void)updateTabCount {
  _tabCountLabel.attributedText =
      TextForTabCount(static_cast<int>(self.tabCount), kTabCountFontSize);
  self.accessibilityValue = [NSNumberFormatter
      localizedStringFromNumber:@(self.tabCount)
                    numberStyle:NSNumberFormatterDecimalStyle];
}

// Updates the symbol and count color/alpha for enabled, highlighted and dimmed
// states.
- (void)updateAppearance {
  UIColor* color = self.enabled ? UIColor.whiteColor
                                : [UIColor colorNamed:kDisabledTintColor];
  _symbolImageView.tintColor = color;
  _tabCountLabel.textColor = color;
  BOOL dimmed = self.highlighted ||
                self.tintAdjustmentMode == UIViewTintAdjustmentModeDimmed;
  CGFloat alpha = (self.enabled && dimmed) ? kHighlightedAlpha : 1.0;
  _symbolImageView.alpha = alpha;
  _tabCountLabel.alpha = alpha;
}

@end

@implementation TabGridVerticalSidebarViewController {
  // Configuration received from the mediator, applied to the buttons once the
  // view loads.
  TabGridVerticalSidebarConfiguration _configuration;

  UIButton* _searchButton;
  TabGridNewTabButton* _newTabButton;
  TabGridVerticalSidebarDoneButton* _doneButton;
  UIButton* _overflowMenuButton;

  // The pill groups last passed to the view.
  NSArray<NSArray<UIView*>*>* _topGroups;
  NSArray<NSArray<UIView*>*>* _bottomGroups;
}

@dynamic view;
// Properties of `TabGridVerticalSidebarConsumer`, which aren't
// auto-synthesized.
@synthesize buttonsDelegate = _buttonsDelegate;
@synthesize mode = _mode;

- (instancetype)init {
  return [super initWithNibName:nil bundle:nil];
}

#pragma mark - UIViewController

- (void)loadView {
  VerticalSidebarView* view = [[VerticalSidebarView alloc]
      initWithFrame:CGRectZero
          touchMode:VerticalSidebarTouchMode::kPillsOnly];
  view.accessibilityIdentifier = kTabGridVerticalSidebarIdentifier;
  view.backgroundColor = [UIColor colorNamed:kGridBackgroundColor];
  // The tab grid is always dark.
  view.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  self.view = view;
}

- (void)viewDidLoad {
  [super viewDidLoad];

  _searchButton =
      CreateSidebarButton(SymbolWithPointSize(SymbolSearch, kSymbolPointSize));
  [_searchButton addTarget:self
                    action:@selector(searchButtonTapped:)
          forControlEvents:UIControlEventTouchUpInside];
  _searchButton.accessibilityIdentifier = kTabGridSearchButtonIdentifier;

  _newTabButton = [[TabGridNewTabButton alloc] initWithLargeSize:NO];
  _newTabButton.translatesAutoresizingMaskIntoConstraints = NO;
  [_newTabButton addTarget:self
                    action:@selector(newTabButtonTapped:)
          forControlEvents:UIControlEventTouchUpInside];

  _doneButton =
      [[TabGridVerticalSidebarDoneButton alloc] initWithFrame:CGRectZero];
  [_doneButton addTarget:self
                  action:@selector(doneButtonTapped:)
        forControlEvents:UIControlEventTouchUpInside];
  _doneButton.accessibilityIdentifier = kTabGridExitTabGridButtonIdentifier;
  // Without a title, Done needs an explicit label.
  _doneButton.accessibilityLabel =
      l10n_util::GetNSString(IDS_IOS_TAB_GRID_DONE_BUTTON);

  _overflowMenuButton =
      CreateSidebarButton(SymbolWithPointSize(SymbolMenu, kSymbolPointSize));
  _overflowMenuButton.showsMenuAsPrimaryAction = YES;
  _overflowMenuButton.accessibilityIdentifier =
      kTabGridOverflowMenuButtonIdentifier;

  [self applyButtonState];
  [self updateOverflowMenu];
  [self updateGroups];
}

#pragma mark - TabGridVerticalSidebarConsumer

- (void)setButtonsDelegate:(id<TabGridToolbarsGridDelegate>)buttonsDelegate {
  if (_buttonsDelegate == buttonsDelegate) {
    return;
  }
  _buttonsDelegate = buttonsDelegate;
  // The menu's actions go to the delegate it was made with.
  [self updateOverflowMenu];
}

- (void)setMode:(TabGridMode)mode {
  if (_mode == mode) {
    return;
  }
  _mode = mode;
  [self updateGroups];
}

- (void)applyConfiguration:
    (const TabGridVerticalSidebarConfiguration&)configuration {
  if (_configuration == configuration) {
    return;
  }
  const BOOL groupsChanged =
      _configuration.page != configuration.page ||
      _configuration.search_button_hidden != configuration.search_button_hidden;
  const BOOL menuChanged = _configuration.page != configuration.page ||
                           _configuration.select_tabs_action_enabled !=
                               configuration.select_tabs_action_enabled ||
                           _configuration.close_all_action_enabled !=
                               configuration.close_all_action_enabled ||
                           _configuration.close_other_tabs_enabled !=
                               configuration.close_other_tabs_enabled;
  _configuration = configuration;

  if (!self.viewLoaded) {
    return;
  }
  [self applyButtonState];
  if (menuChanged) {
    [self updateOverflowMenu];
  }
  if (groupsChanged) {
    [self updateGroups];
  }
}

#pragma mark - Private

// Applies the current `_configuration` to the loaded buttons.
- (void)applyButtonState {
  _searchButton.enabled = _configuration.search_button_enabled;
  _newTabButton.page = _configuration.page;
  _newTabButton.enabled = _configuration.new_tab_button_enabled;
  _doneButton.enabled = _configuration.done_button_enabled;
  _doneButton.tabCount = _configuration.tab_count;
  _overflowMenuButton.enabled = _configuration.overflow_menu_enabled;
}

// Rebuilds the overflow menu from the current configuration and delegate.
// Waits for the view to load.
- (void)updateOverflowMenu {
  if (!self.viewLoaded) {
    return;
  }
  _overflowMenuButton.menu = CreateTabGridOverflowMenu(
      _overflowMenuButton, self.buttonsDelegate, _configuration.page,
      _configuration.select_tabs_action_enabled,
      _configuration.close_all_action_enabled,
      _configuration.close_other_tabs_enabled);
}

// Gives the view the buttons available on the current page and mode, like in
// the toolbars: New Tab, Search and the overflow menu only in normal mode (the
// toolbars offer none of them in search mode), and no overflow menu on the Tab
// Groups page. Waits for the view to load.
- (void)updateGroups {
  if (!self.viewLoaded) {
    return;
  }
  NSMutableArray<NSArray<UIView*>*>* topGroups = [NSMutableArray array];
  NSMutableArray<NSArray<UIView*>*>* bottomGroups = [NSMutableArray array];
  if (self.mode == TabGridMode::kNormal) {
    if (!_configuration.search_button_hidden) {
      [topGroups addObject:@[ _searchButton ]];
    }
    [bottomGroups addObject:@[ _newTabButton, _doneButton ]];
    if (PageHasOverflowMenu(_configuration.page)) {
      [bottomGroups addObject:@[ _overflowMenuButton ]];
    }
  } else {
    [bottomGroups addObject:@[ _doneButton ]];
  }
  // Updating the view rebuilds its pills, so only when the groups change.
  if ([topGroups isEqualToArray:_topGroups] &&
      [bottomGroups isEqualToArray:_bottomGroups]) {
    return;
  }
  _topGroups = topGroups;
  _bottomGroups = bottomGroups;
  [self.view setTopGroups:_topGroups bottomGroups:_bottomGroups];
}

#pragma mark - Actions

- (void)searchButtonTapped:(UIButton*)sender {
  [self.buttonsDelegate searchButtonTapped:sender];
}

- (void)newTabButtonTapped:(UIButton*)sender {
  [self.buttonsDelegate newTabButtonTapped:sender];
}

- (void)doneButtonTapped:(UIButton*)sender {
  [self.buttonsDelegate exitTabGridButtonTapped:sender];
}

@end
