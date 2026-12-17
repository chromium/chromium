// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_utils.h"

#import "ios/chrome/browser/menu/ui_bundled/action_factory.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_grid_delegate.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

UIView* CreateTabGridScrolledToEdgeBackground() {
  UIView* scrolledToEdgeBackground = [[UIView alloc] init];
  scrolledToEdgeBackground.backgroundColor =
      [UIColor colorNamed:kGridBackgroundColor];

  return scrolledToEdgeBackground;
}

UIView* CreateTabGridOverContentBackground() {
  UIBlurEffect* effect = [UIBlurEffect
      effectWithStyle:UIBlurEffectStyleSystemUltraThinMaterialLight];

  UIVisualEffectView* visualEffectView =
      [[UIVisualEffectView alloc] initWithEffect:effect];
  UIView* background = [[UIView alloc] init];
  background.backgroundColor = [UIColor colorWithWhite:0
                                                 alpha:kToolbarBackgroundAlpha];
  background.translatesAutoresizingMaskIntoConstraints = NO;
  [visualEffectView.contentView addSubview:background];
  AddSameConstraints(visualEffectView, background);

  return visualEffectView;
}

NSString* TabGridNewTabButtonAccessibilityLabel(TabGridPage page) {
  switch (page) {
    case TabGridPageIncognitoTabs:
      return l10n_util::GetNSString(IDS_IOS_TAB_GRID_CREATE_NEW_INCOGNITO_TAB);
    case TabGridPageRegularTabs:
      return l10n_util::GetNSString(IDS_IOS_TAB_GRID_CREATE_NEW_TAB);
    case TabGridPageTabGroups:
      return l10n_util::GetNSString(IDS_IOS_TAB_GRID_CREATE_NEW_TAB_GROUP);
  }
}

UIMenu* CreateTabGridOverflowMenu(UIButton* button,
                                  id<TabGridToolbarsGridDelegate> delegate,
                                  TabGridPage page,
                                  BOOL select_tabs_action_enabled,
                                  BOOL close_all_action_enabled,
                                  BOOL close_other_tabs_enabled) {
  NSMutableArray<UIMenuElement*>* menu_elements = [[NSMutableArray alloc] init];

  ActionFactory* action_factory = [[ActionFactory alloc]
      initWithScenario:kMenuScenarioHistogramTabGridEdit];
  __weak id<TabGridToolbarsGridDelegate> weak_delegate = delegate;

  [menu_elements
      addObject:[action_factory actionToCreateEmptyTabGroupWithBlock:^{
        [weak_delegate createNewTabGroupButtonTapped:nil];
      }]];

  // Only display the Select Tabs action if there are tabs.
  if (select_tabs_action_enabled) {
    [menu_elements addObject:[action_factory actionToSelectTabsWithBlock:^{
                     [weak_delegate selectTabsButtonTapped:nil];
                   }]];
  }

  // Only display the Close All Tabs button if there are open tabs or groups.
  if (close_all_action_enabled) {
    // The button owns the menu.
    __weak UIButton* weak_button = button;
    [menu_elements addObject:[action_factory actionToCloseAllTabsWithBlock:^{
                     [weak_delegate closeAllButtonTapped:weak_button];
                   }]];
  }

  if (close_other_tabs_enabled) {
    UIAction* close_other_tabs_action =
        [action_factory actionToCloseAllOtherTabsWithBlock:^{
          [weak_delegate closeOtherTabsButtonTapped:nil];
        }];
    UIMenu* close_other_menu =
        [UIMenu menuWithTitle:@""
                        image:nil
                   identifier:nil
                      options:UIMenuOptionsDisplayInline
                     children:@[ close_other_tabs_action ]];
    [menu_elements addObject:close_other_menu];
  }

  if (page == TabGridPageRegularTabs) {
    [menu_elements
        addObject:[action_factory actionToDeleteBrowsingDataWithBlock:^{
          [weak_delegate deleteBrowsingDataButtonTapped:nil];
        }]];
  }

  return [UIMenu menuWithChildren:menu_elements];
}
