// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_mediator.h"

#import "ios/chrome/browser/menu/ui_bundled/action_factory.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_mode_holder.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_mode_observing.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_bottom_toolbar.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_page_control.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_configuration.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_grid_delegate.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_top_toolbar.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_vertical_sidebar_configuration.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_vertical_sidebar_consumer.h"

@interface TabGridToolbarsMediator () <TabGridModeObserving,
                                       WebStateListObserving>

@end

@implementation TabGridToolbarsMediator {
  // Configuration that provides all buttons to display.
  TabGridToolbarsConfiguration* _configuration;
  TabGridToolbarsConfiguration* _previousConfiguration;
  id<TabGridToolbarsGridDelegate> _buttonsDelegate;

  // Bridge for observing WebStateList events.
  std::unique_ptr<WebStateListObserverBridge> _webStateListObserver;

  // YES if buttons are disabled.
  BOOL _isDisabled;

  TabGridModeHolder* _modeHolder;
}

- (instancetype)initWithModeHolder:(TabGridModeHolder*)modeHolder {
  self = [super init];
  if (self) {
    CHECK(modeHolder);
    _webStateListObserver = std::make_unique<WebStateListObserverBridge>(self);
    _modeHolder = modeHolder;
    [_modeHolder addObserver:self];
  }
  return self;
}

#pragma mark - Public

- (void)disconnect {
  if (_webStateList) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
    _webStateListObserver.reset();
    _webStateList = nullptr;
  }

  [_modeHolder removeObserver:self];
  _modeHolder = nil;
}

#pragma mark - GridToolbarsMutator

- (void)setToolbarConfiguration:(TabGridToolbarsConfiguration*)configuration {
  if (_isDisabled) {
    // Handle page change during drag and drop.
    _previousConfiguration = configuration;
    return;
  }

  _configuration = configuration;

  self.topToolbarConsumer.page = configuration.page;
  self.bottomToolbarConsumer.page = configuration.page;

  // TODO(crbug.com/40273478): Add all buttons management.
  [self configureSelectionModeButtons];

  // Configures titles.
  self.topToolbarConsumer.selectedTabsCount = _configuration.selectedItemsCount;
  self.bottomToolbarConsumer.selectedTabsCount =
      _configuration.selectedItemsCount;
  [self.topToolbarConsumer
      configureSelectionButtonTitleSelectAll:_configuration.selectAllButton];

  [self.topToolbarConsumer
      setOverflowMenuEnabled:_configuration.overflowMenuButton];

  [self.bottomToolbarConsumer
      setNewTabButtonEnabled:_configuration.newTabButton];

  [self.topToolbarConsumer
      setExitTabGridButtonEnabled:_configuration.exitTabGridButton];
  [self.bottomToolbarConsumer
      setDoneButtonEnabled:_configuration.exitTabGridButton];

  [self.topToolbarConsumer setSearchButtonEnabled:_configuration.searchButton];

  [self.topToolbarConsumer
      setSearchButtonHidden:_configuration.searchButtonHidden];

  BOOL pageActionMenuButtonVisible = _configuration.pageActionMenuButtonVisible;
  [self.topToolbarConsumer
      setPageActionMenuButtonVisible:pageActionMenuButtonVisible];
  BOOL pageActionMenuButtonEnabled =
      pageActionMenuButtonVisible && _configuration.pageActionMenuButtonEnabled;
  [self.topToolbarConsumer
      setPageActionMenuButtonEnabled:pageActionMenuButtonEnabled];

  [self.topToolbarConsumer
      setSelectTabsActionEnabled:_configuration.selectTabsButton];

  [self.topToolbarConsumer
      setCloseAllActionEnabled:_configuration.closeAllButton];

  [self.topToolbarConsumer
      setCloseOtherTabsEnabled:_configuration.closeOtherTabsButton];

  [self applyConfigurationToVerticalSidebar];
}

- (void)setToolbarsButtonsDelegate:(id<TabGridToolbarsGridDelegate>)delegate {
  _buttonsDelegate = delegate;
  self.topToolbarConsumer.buttonsDelegate = delegate;
  self.bottomToolbarConsumer.buttonsDelegate = delegate;
  self.verticalSidebarConsumer.buttonsDelegate = delegate;
}

- (void)setButtonsEnabled:(BOOL)enabled {
  // Do not do anything if the state do not change.
  if (enabled != _isDisabled) {
    return;
  }

  if (enabled) {
    // Set the disabled boolean before modifying the toolbar configuration
    // because the configuration setup is skipped when disabled.
    _isDisabled = NO;
    [self setToolbarConfiguration:_previousConfiguration];
  } else {
    _previousConfiguration = _configuration;
    // Keep the current page, the tab count and Search's visibility, so that
    // disabling the buttons doesn't restyle New Tab or show or hide buttons.
    TabGridToolbarsConfiguration* disabledConfiguration =
        [TabGridToolbarsConfiguration
            disabledConfigurationForPage:_configuration
                                             ? _configuration.page
                                             : TabGridPageRegularTabs];
    disabledConfiguration.tabCount = _configuration.tabCount;
    disabledConfiguration.searchButtonHidden =
        _configuration.searchButtonHidden;
    [self setToolbarConfiguration:disabledConfiguration];
    // Set the disabled boolean after modifying the toolbar configuration
    // because the configuration setup is skipped when disabled.
    _isDisabled = YES;
  }
}

- (void)setIncognitoToolbarsBackgroundHidden:(BOOL)hidden {
  [self.topToolbarConsumer setIncognitoBackgroundHidden:hidden];
  [self.bottomToolbarConsumer setIncognitoBackgroundHidden:hidden];
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  if (webStateList->IsBatchInProgress()) {
    return;
  }

  CHECK_EQ(_webStateList, webStateList);
  switch (change.type()) {
    case WebStateListChange::Type::kDetach:
    case WebStateListChange::Type::kInsert: {
      [self updateTabCount:_webStateList->count()];
      break;
    }
    case WebStateListChange::Type::kReplace:
    case WebStateListChange::Type::kStatusOnly:
    case WebStateListChange::Type::kMove:
    case WebStateListChange::Type::kGroupCreate:
    case WebStateListChange::Type::kGroupVisualDataUpdate:
    case WebStateListChange::Type::kGroupMove:
    case WebStateListChange::Type::kGroupDelete:
      break;
  }
}

- (void)webStateListBatchOperationEnded:(WebStateList*)webStateList {
  DCHECK_EQ(_webStateList, webStateList);
  [self updateTabCount:_webStateList->count()];
}

#pragma mark - TabGridModeObserving

- (void)tabGridModeDidChange:(TabGridModeHolder*)modeHolder {
  self.topToolbarConsumer.mode = modeHolder.mode;
  self.bottomToolbarConsumer.mode = modeHolder.mode;
  self.verticalSidebarConsumer.mode = modeHolder.mode;
}

#pragma mark - Setters

- (void)setTopToolbarConsumer:(TabGridTopToolbar*)topToolbarConsumer {
  if (_topToolbarConsumer == topToolbarConsumer) {
    return;
  }
  _topToolbarConsumer = topToolbarConsumer;
  _topToolbarConsumer.mode = _modeHolder.mode;
}

- (void)setBottomToolbarConsumer:(TabGridBottomToolbar*)bottomToolbarConsumer {
  if (_bottomToolbarConsumer == bottomToolbarConsumer) {
    return;
  }
  _bottomToolbarConsumer = bottomToolbarConsumer;
  _bottomToolbarConsumer.mode = _modeHolder.mode;
}

- (void)setVerticalSidebarConsumer:
    (id<TabGridVerticalSidebarConsumer>)verticalSidebarConsumer {
  if (_verticalSidebarConsumer == verticalSidebarConsumer) {
    return;
  }
  _verticalSidebarConsumer = verticalSidebarConsumer;
  _verticalSidebarConsumer.mode = _modeHolder.mode;
  _verticalSidebarConsumer.buttonsDelegate = _buttonsDelegate;
  [self applyConfigurationToVerticalSidebar];
}

- (void)setWebStateList:(WebStateList*)webStateList {
  if (_webStateList) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
  }

  _webStateList = webStateList;

  if (_webStateList) {
    _webStateList->AddObserver(_webStateListObserver.get());
    [self updateTabCount:_webStateList->count()];
  }
}

#pragma mark - Private

// Updates the tab count of the `topToolbarConsumer`.
- (void)updateTabCount:(int)tabCount {
  self.topToolbarConsumer.pageControl.tabCount = tabCount;
}

// Helpers to configure all selection mode buttons.
- (void)configureSelectionModeButtons {
  [self.bottomToolbarConsumer
      setShareTabsButtonEnabled:_configuration.shareButton];

  [self.bottomToolbarConsumer setAddToButtonEnabled:_configuration.addToButton];
  if (_configuration.addToButton) {
    [self.bottomToolbarConsumer
        setAddToButtonMenu:_configuration.addToButtonMenu];
  }

  [self.bottomToolbarConsumer
      setCloseTabsButtonEnabled:_configuration.closeSelectedTabsButton];

  [self.topToolbarConsumer
      setSelectAllButtonEnabled:_configuration.selectAllButton ||
                                _configuration.deselectAllButton];
}

// Pushes `_configuration` to `verticalSidebarConsumer` in a single batched call
// so pill layout and menu construction never run on intermediate states.
- (void)applyConfigurationToVerticalSidebar {
  if (!_configuration || !self.verticalSidebarConsumer) {
    return;
  }
  TabGridVerticalSidebarConfiguration sidebarConfiguration;
  sidebarConfiguration.page = _configuration.page;
  sidebarConfiguration.search_button_enabled = _configuration.searchButton;
  sidebarConfiguration.search_button_hidden = _configuration.searchButtonHidden;
  sidebarConfiguration.new_tab_button_enabled = _configuration.newTabButton;
  sidebarConfiguration.done_button_enabled = _configuration.exitTabGridButton;
  sidebarConfiguration.tab_count = _configuration.tabCount;
  sidebarConfiguration.overflow_menu_enabled =
      _configuration.overflowMenuButton;
  sidebarConfiguration.select_tabs_action_enabled =
      _configuration.selectTabsButton;
  sidebarConfiguration.close_all_action_enabled = _configuration.closeAllButton;
  sidebarConfiguration.close_other_tabs_enabled =
      _configuration.closeOtherTabsButton;
  [self.verticalSidebarConsumer applyConfiguration:sidebarConfiguration];
}

@end
