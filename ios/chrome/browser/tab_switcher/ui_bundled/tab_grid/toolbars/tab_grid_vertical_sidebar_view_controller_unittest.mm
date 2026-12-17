// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_vertical_sidebar_view_controller.h"

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_button_style.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_paging.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_grid_delegate.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_vertical_sidebar_configuration.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

class TabGridVerticalSidebarViewControllerTest : public PlatformTest {
 protected:
  TabGridVerticalSidebarViewControllerTest()
      : view_controller_([[TabGridVerticalSidebarViewController alloc] init]) {
    view_controller_.buttonsDelegate = buttons_delegate_;
  }

  // Loads and lays out the sidebar view at a folded Duo column's size.
  UIView* LoadView() {
    UIView* view = view_controller_.view;
    view.frame = CGRectMake(0, 0, 84, 678);
    [view layoutIfNeeded];
    return view;
  }

  // Returns whether the view shows Search and the overflow menu.
  bool HasSearch() {
    return chrome_test_util::FindViewById(view_controller_.view,
                                          kTabGridSearchButtonIdentifier);
  }
  bool HasOverflowMenu() {
    return chrome_test_util::FindViewById(view_controller_.view,
                                          kTabGridOverflowMenuButtonIdentifier);
  }

  id<TabGridToolbarsGridDelegate> buttons_delegate_ =
      OCMProtocolMock(@protocol(TabGridToolbarsGridDelegate));
  TabGridVerticalSidebarViewController* view_controller_;
};

// Tests that the sidebar shows Search, New Tab, Done and the overflow menu in
// normal mode, with their accessibility identifiers and consistent 38x38
// button bounds.
TEST_F(TabGridVerticalSidebarViewControllerTest, ShowsButtons) {
  TabGridVerticalSidebarConfiguration configuration;
  configuration.page = TabGridPageRegularTabs;
  [view_controller_ applyConfiguration:configuration];
  UIView* view = LoadView();
  EXPECT_NSEQ(kTabGridVerticalSidebarIdentifier, view.accessibilityIdentifier);
  EXPECT_TRUE(HasSearch());
  EXPECT_TRUE(HasOverflowMenu());
  UIButton* search_button = chrome_test_util::FindViewById<UIButton>(
      view, kTabGridSearchButtonIdentifier);
  UIButton* new_tab_button = chrome_test_util::FindViewById<UIButton>(
      view, kTabGridNewTabButtonIdentifier);
  UIButton* done_button = chrome_test_util::FindViewById<UIButton>(
      view, kTabGridExitTabGridButtonIdentifier);
  UIButton* overflow_menu_button = chrome_test_util::FindViewById<UIButton>(
      view, kTabGridOverflowMenuButtonIdentifier);
  ASSERT_NE(nil, search_button);
  ASSERT_NE(nil, new_tab_button);
  ASSERT_NE(nil, done_button);
  ASSERT_NE(nil, overflow_menu_button);
  for (UIButton* button in
       @[ search_button, new_tab_button, done_button, overflow_menu_button ]) {
    EXPECT_EQ(38.0, CGRectGetWidth(button.bounds));
    EXPECT_EQ(38.0, CGRectGetHeight(button.bounds));
  }
  EXPECT_TRUE(overflow_menu_button.showsMenuAsPrimaryAction);
  EXPECT_NE(nil, overflow_menu_button.menu);
}

// Tests that, like the toolbars, search and selection modes take New Tab,
// Search and the overflow menu out of the sidebar, the Tab Groups page has no
// overflow menu, and hidden Search isn't shown, while Done stays.
TEST_F(TabGridVerticalSidebarViewControllerTest, ButtonsFollowPageAndMode) {
  TabGridVerticalSidebarConfiguration configuration;
  configuration.page = TabGridPageRegularTabs;
  [view_controller_ applyConfiguration:configuration];
  UIView* view = LoadView();
  UIView* new_tab_button =
      chrome_test_util::FindViewById(view, kTabGridNewTabButtonIdentifier);
  UIView* done_button =
      chrome_test_util::FindViewById(view, kTabGridExitTabGridButtonIdentifier);
  UIView* search_button =
      chrome_test_util::FindViewById(view, kTabGridSearchButtonIdentifier);

  for (TabGridMode mode : {TabGridMode::kSearch, TabGridMode::kSelection}) {
    view_controller_.mode = mode;
    EXPECT_FALSE(HasSearch());
    EXPECT_FALSE(HasOverflowMenu());
    EXPECT_FALSE([new_tab_button isDescendantOfView:view]);
    EXPECT_TRUE([done_button isDescendantOfView:view]);
  }
  view_controller_.mode = TabGridMode::kNormal;
  EXPECT_TRUE(HasSearch());
  EXPECT_TRUE(HasOverflowMenu());
  // The same buttons come back.
  EXPECT_EQ(search_button, chrome_test_util::FindViewById(
                               view, kTabGridSearchButtonIdentifier));

  configuration.page = TabGridPageTabGroups;
  [view_controller_ applyConfiguration:configuration];
  EXPECT_TRUE(HasSearch());
  EXPECT_FALSE(HasOverflowMenu());
  configuration.page = TabGridPageIncognitoTabs;
  [view_controller_ applyConfiguration:configuration];
  EXPECT_TRUE(HasOverflowMenu());

  configuration.search_button_hidden = true;
  [view_controller_ applyConfiguration:configuration];
  EXPECT_FALSE(HasSearch());
  configuration.search_button_hidden = false;
  [view_controller_ applyConfiguration:configuration];
  EXPECT_TRUE(HasSearch());
}

// Tests that Search and the overflow menu are pills at the top, above a New Tab
// and Done pill at the bottom, and that New Tab is labeled for the page.
TEST_F(TabGridVerticalSidebarViewControllerTest,
       PutsSearchAndOverflowAtTopAndNewTabWithDoneAtBottom) {
  TabGridVerticalSidebarConfiguration configuration;
  configuration.page = TabGridPageRegularTabs;
  [view_controller_ applyConfiguration:configuration];
  UIView* view = LoadView();
  UIView* search_button =
      chrome_test_util::FindViewById(view, kTabGridSearchButtonIdentifier);
  UIView* overflow_menu_button = chrome_test_util::FindViewById(
      view, kTabGridOverflowMenuButtonIdentifier);
  UIView* new_tab_button =
      chrome_test_util::FindViewById(view, kTabGridNewTabButtonIdentifier);
  UIView* done_button =
      chrome_test_util::FindViewById(view, kTabGridExitTabGridButtonIdentifier);
  ASSERT_NE(nil, search_button);
  ASSERT_NE(nil, overflow_menu_button);
  ASSERT_NE(nil, new_tab_button);
  ASSERT_NE(nil, done_button);

  // Returns `button`'s vertical center in the sidebar.
  CGFloat (^center_y)(UIView*) = ^CGFloat(UIView* button) {
    return CGRectGetMidY([button convertRect:button.bounds toView:view]);
  };
  // Without a window, the sidebar has no system bar region to stack its pills
  // in, so only their order is checked.
  EXPECT_LT(center_y(search_button), center_y(overflow_menu_button));
  EXPECT_LT(center_y(overflow_menu_button), center_y(new_tab_button));
  EXPECT_LT(center_y(new_tab_button), center_y(done_button));
  // Each top button has its own pill, while New Tab and Done share one.
  UIVisualEffectView* (^pill)(UIView*) = ^UIVisualEffectView*(UIView* button) {
    for (UIView* ancestor = button.superview; ancestor;
         ancestor = ancestor.superview) {
      if (UIVisualEffectView* pill_view =
              base::apple::ObjCCast<UIVisualEffectView>(ancestor)) {
        return pill_view;
      }
    }
    return nil;
  };
  UIVisualEffectView* overflow_pill = pill(overflow_menu_button);
  UIVisualEffectView* new_tab_pill = pill(new_tab_button);
  ASSERT_NE(nil, new_tab_pill);
  EXPECT_NE(pill(search_button), overflow_pill);
  EXPECT_NE(overflow_pill, new_tab_pill);
  EXPECT_EQ(new_tab_pill, pill(done_button));

  configuration.page = TabGridPageTabGroups;
  [view_controller_ applyConfiguration:configuration];
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_TAB_GRID_CREATE_NEW_TAB_GROUP),
              new_tab_button.accessibilityLabel);
}

// Tests that the sidebar keeps its pills while the available buttons don't
// change, as rebuilding them would restart their glass effects.
TEST_F(TabGridVerticalSidebarViewControllerTest, KeepsPillsWhenUnchanged) {
  TabGridVerticalSidebarConfiguration configuration;
  configuration.page = TabGridPageRegularTabs;
  [view_controller_ applyConfiguration:configuration];
  UIView* view = LoadView();
  UIView* search_button =
      chrome_test_util::FindViewById(view, kTabGridSearchButtonIdentifier);
  UIView* pill = search_button.superview;
  ASSERT_NE(nil, pill);

  configuration.close_all_action_enabled = true;
  configuration.tab_count = 2;
  [view_controller_ applyConfiguration:configuration];
  EXPECT_EQ(pill, search_button.superview);
}

// Tests that the configuration received before the view loads applies to the
// buttons it makes, and the one received after updates them.
TEST_F(TabGridVerticalSidebarViewControllerTest, AppliesState) {
  TabGridVerticalSidebarConfiguration configuration;
  configuration.page = TabGridPageIncognitoTabs;
  configuration.search_button_enabled = true;
  configuration.new_tab_button_enabled = true;
  configuration.done_button_enabled = false;
  configuration.overflow_menu_enabled = true;
  configuration.tab_count = 3;
  [view_controller_ applyConfiguration:configuration];
  ASSERT_FALSE(view_controller_.viewLoaded);

  UIView* view = LoadView();
  UIButton* search_button = chrome_test_util::FindViewById<UIButton>(
      view, kTabGridSearchButtonIdentifier);
  UIButton* new_tab_button = chrome_test_util::FindViewById<UIButton>(
      view, kTabGridNewTabButtonIdentifier);
  UIButton* done_button = chrome_test_util::FindViewById<UIButton>(
      view, kTabGridExitTabGridButtonIdentifier);
  UIButton* overflow_menu_button = chrome_test_util::FindViewById<UIButton>(
      view, kTabGridOverflowMenuButtonIdentifier);
  EXPECT_TRUE(search_button.enabled);
  EXPECT_TRUE(new_tab_button.enabled);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_TAB_GRID_CREATE_NEW_INCOGNITO_TAB),
              new_tab_button.accessibilityLabel);
  EXPECT_FALSE(done_button.enabled);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_TAB_GRID_DONE_BUTTON),
              done_button.accessibilityLabel);
  EXPECT_NSEQ(@"3", done_button.accessibilityValue);
  EXPECT_TRUE(overflow_menu_button.enabled);

  configuration.page = TabGridPageRegularTabs;
  configuration.search_button_enabled = false;
  configuration.new_tab_button_enabled = false;
  configuration.done_button_enabled = true;
  configuration.overflow_menu_enabled = false;
  configuration.tab_count = 4;
  [view_controller_ applyConfiguration:configuration];
  EXPECT_FALSE(search_button.enabled);
  EXPECT_FALSE(new_tab_button.enabled);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_TAB_GRID_CREATE_NEW_TAB),
              new_tab_button.accessibilityLabel);
  EXPECT_TRUE(done_button.enabled);
  EXPECT_NSEQ(@"4", done_button.accessibilityValue);
  EXPECT_FALSE(overflow_menu_button.enabled);
}

// Tests that the overflow menu follows the available actions, page and buttons
// delegate.
TEST_F(TabGridVerticalSidebarViewControllerTest, OverflowMenuFollowsActions) {
  TabGridVerticalSidebarConfiguration configuration;
  configuration.page = TabGridPageIncognitoTabs;
  [view_controller_ applyConfiguration:configuration];
  UIButton* overflow_menu_button = chrome_test_util::FindViewById<UIButton>(
      LoadView(), kTabGridOverflowMenuButtonIdentifier);
  NSUInteger item_count = overflow_menu_button.menu.children.count;

  configuration.select_tabs_action_enabled = true;
  [view_controller_ applyConfiguration:configuration];
  EXPECT_EQ(item_count + 1, overflow_menu_button.menu.children.count);
  configuration.close_all_action_enabled = true;
  [view_controller_ applyConfiguration:configuration];
  EXPECT_EQ(item_count + 2, overflow_menu_button.menu.children.count);
  configuration.close_other_tabs_enabled = true;
  [view_controller_ applyConfiguration:configuration];
  EXPECT_EQ(item_count + 3, overflow_menu_button.menu.children.count);
  // Delete Browsing Data is only on the Regular page.
  configuration.page = TabGridPageRegularTabs;
  [view_controller_ applyConfiguration:configuration];
  EXPECT_EQ(item_count + 4, overflow_menu_button.menu.children.count);

  UIMenu* menu = overflow_menu_button.menu;
  view_controller_.buttonsDelegate =
      OCMProtocolMock(@protocol(TabGridToolbarsGridDelegate));
  EXPECT_NE(menu, overflow_menu_button.menu);
}

// Tests that the buttons send their actions to the buttons delegate, Done
// keeping the toolbars' Done path.
TEST_F(TabGridVerticalSidebarViewControllerTest, DispatchesActions) {
  TabGridVerticalSidebarConfiguration configuration;
  configuration.page = TabGridPageRegularTabs;
  configuration.search_button_enabled = true;
  configuration.new_tab_button_enabled = true;
  configuration.done_button_enabled = true;
  [view_controller_ applyConfiguration:configuration];
  UIView* view = LoadView();
  UIButton* search_button = chrome_test_util::FindViewById<UIButton>(
      view, kTabGridSearchButtonIdentifier);
  UIButton* new_tab_button = chrome_test_util::FindViewById<UIButton>(
      view, kTabGridNewTabButtonIdentifier);
  UIButton* done_button = chrome_test_util::FindViewById<UIButton>(
      view, kTabGridExitTabGridButtonIdentifier);
  ASSERT_NE(nil, search_button);
  ASSERT_NE(nil, new_tab_button);
  ASSERT_NE(nil, done_button);

  OCMExpect([buttons_delegate_ searchButtonTapped:search_button]);
  OCMExpect([buttons_delegate_ newTabButtonTapped:new_tab_button]);
  OCMExpect([buttons_delegate_ exitTabGridButtonTapped:done_button]);
  for (UIButton* button in @[ search_button, new_tab_button, done_button ]) {
    [button sendActionsForControlEvents:UIControlEventTouchUpInside];
  }
  EXPECT_OCMOCK_VERIFY((id)buttons_delegate_);
}

// Tests that Done's tab count label updates with the count and is not a
// separate accessibility element, and that both the symbol and count label
// follow enabled tint, stay opaque while highlighted, and dim when the tint
// adjustment mode is dimmed.
TEST_F(TabGridVerticalSidebarViewControllerTest,
       DoneButtonAppearanceFollowsState) {
  TabGridVerticalSidebarConfiguration configuration;
  configuration.done_button_enabled = true;
  configuration.tab_count = 12;
  [view_controller_ applyConfiguration:configuration];
  UIButton* done_button = chrome_test_util::FindViewById<UIButton>(
      LoadView(), kTabGridExitTabGridButtonIdentifier);
  UILabel* label = chrome_test_util::FindViewByClass<UILabel>(done_button);
  ASSERT_NE(nil, label);
  EXPECT_FALSE(label.isAccessibilityElement);
  EXPECT_EQ(NSTextAlignmentCenter, label.textAlignment);
  EXPECT_NSEQ(@"12", label.text);
  ASSERT_GT(label.attributedText.length, 0u);
  UIFont* font = [label.attributedText attribute:NSFontAttributeName
                                         atIndex:0
                                  effectiveRange:nullptr];
  EXPECT_EQ(kVerticalSidebarTabCountFontSize, font.pointSize);
  // The tab grid is always dark.
  UITraitCollection* dark = [UITraitCollection
      traitCollectionWithUserInterfaceStyle:UIUserInterfaceStyleDark];
  EXPECT_NSEQ(
      [VerticalSidebarSymbolColor() resolvedColorWithTraitCollection:dark],
      [label.textColor resolvedColorWithTraitCollection:dark]);

  configuration.done_button_enabled = false;
  [view_controller_ applyConfiguration:configuration];
  [done_button updateConfiguration];
  EXPECT_NSEQ([VerticalSidebarDisabledSymbolColor()
                  resolvedColorWithTraitCollection:dark],
              [label.textColor resolvedColorWithTraitCollection:dark]);

  configuration.done_button_enabled = true;
  [view_controller_ applyConfiguration:configuration];
  UIImageView* symbol_view =
      chrome_test_util::FindViewByClass<UIImageView>(done_button);
  ASSERT_NE(nil, symbol_view);
  done_button.highlighted = YES;
  [done_button updateConfiguration];
  EXPECT_DOUBLE_EQ(1.0, symbol_view.alpha);
  EXPECT_DOUBLE_EQ(1.0, label.alpha);

  done_button.highlighted = NO;
  done_button.tintAdjustmentMode = UIViewTintAdjustmentModeDimmed;
  // `UIView.alpha` is backed by `CALayer.opacity` (32-bit float).
  EXPECT_FLOAT_EQ(0.4f, symbol_view.alpha);
  EXPECT_FLOAT_EQ(0.4f, label.alpha);
}

}  // namespace
