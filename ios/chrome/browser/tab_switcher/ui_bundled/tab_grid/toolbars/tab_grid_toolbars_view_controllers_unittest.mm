// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/apple/foundation_util.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/keyboard/ui_bundled/UIKeyCommand+Chrome.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_bottom_toolbar.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_grid_delegate.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_top_toolbar.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"

class TabGridToolbarsViewControllersTest : public PlatformTest {
 protected:
  TabGridToolbarsViewControllersTest() {
    top_toolbar_ = [[TabGridTopToolbar alloc] initWithLayoutGuideCenter:nil];
    bottom_toolbar_ = [[TabGridBottomToolbar alloc] initWithFrame:CGRectZero];
  }
  ~TabGridToolbarsViewControllersTest() override {}

  // Checks if the given `toolbar` objet can perform the `action` with the given
  // `sender`.
  bool CanPerform(NSString* action, id sender, UIResponder* toolbar) {
    return [toolbar canPerformAction:NSSelectorFromString(action)
                          withSender:sender];
  }

  // Checks that both view controllers can perform the `action` with the given
  // `sender`.
  bool CanPerform(NSString* action, id sender) {
    return CanPerform(action, sender, top_toolbar_) &&
           CanPerform(action, sender, bottom_toolbar_);
  }

  // Checks that both view controllers can perform the `action`. The sender is
  // set to nil when performing this check.
  bool CanPerform(NSString* action) { return CanPerform(action, nil); }

  // Checks is the given `toolbar` object register the correct `user_action`
  // after performing the `action`.
  void ExpectUMA(NSString* action,
                 const std::string& user_action,
                 NSObject* toolbar) {
    user_action_tester_.ResetCounts();
    ASSERT_EQ(user_action_tester_.GetActionCount(user_action), 0);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Warc-performSelector-leaks"
    [toolbar performSelector:NSSelectorFromString(action)];
#pragma clang diagnostic pop
    EXPECT_EQ(user_action_tester_.GetActionCount(user_action), 1)
        << action << " Failed.";
  }

  // Checks both toolbars user action registration.
  void ExpectUMA(NSString* action, const std::string& user_action) {
    ExpectUMA(action, user_action, top_toolbar_);
    ExpectUMA(action, user_action, bottom_toolbar_);
  }

  base::test::TaskEnvironment task_environment_;
  base::UserActionTester user_action_tester_;
  TabGridTopToolbar* top_toolbar_;
  TabGridBottomToolbar* bottom_toolbar_;
};

// Checks that toolbars implements the following actions.
TEST_F(TabGridToolbarsViewControllersTest, TopToolbarsImplementsActions) {
  // Load the view.
  std::ignore = top_toolbar_;
  [top_toolbar_ keyCommand_closeAll];
  [top_toolbar_ keyCommand_find];
  [top_toolbar_ keyCommand_close];
}

// Checks that toolbars implements the following actions.
TEST_F(TabGridToolbarsViewControllersTest, BottomToolbarsImplementsActions) {
  // Load the view.
  std::ignore = bottom_toolbar_;
  [bottom_toolbar_ keyCommand_closeAll];
  [bottom_toolbar_ keyCommand_close];
}

// Checks that metrics are correctly reported in toolbars.
TEST_F(TabGridToolbarsViewControllersTest, Metrics) {
  // Load the views.
  std::ignore = top_toolbar_;
  std::ignore = bottom_toolbar_;
  ExpectUMA(@"keyCommand_closeAll", "MobileKeyCommandCloseAll");
  ExpectUMA(@"keyCommand_close", kMobileKeyCommandClose);

  // Check only top toolbar.
  ExpectUMA(@"keyCommand_find", "MobileKeyCommandSearchTabs", top_toolbar_);
}

// Checks that the ESC keyboard shortcut is always possible.
TEST_F(TabGridToolbarsViewControllersTest, CanPerform_Close) {
  EXPECT_TRUE(CanPerform(@"keyCommand_close"));
}

// This test ensure 2 things:
// * the key command find is available top toolbar only,
// * the key command associated title is correct.
TEST_F(TabGridToolbarsViewControllersTest, ValidateCommand_find) {
  EXPECT_FALSE(CanPerform(@"keyCommand_find", nil, bottom_toolbar_));
  EXPECT_TRUE(CanPerform(@"keyCommand_find", nil, top_toolbar_));
  id findTarget = [top_toolbar_ targetForAction:@selector(keyCommand_find)
                                     withSender:nil];
  EXPECT_EQ(findTarget, top_toolbar_);

  // Ensures that the title is correct.
  for (UIKeyCommand* command in top_toolbar_.keyCommands) {
    [top_toolbar_ validateCommand:command];
    if (command.action == @selector(keyCommand_find)) {
      EXPECT_NSEQ(
          command.discoverabilityTitle,
          l10n_util::GetNSStringWithFixup(IDS_IOS_KEYBOARD_SEARCH_TABS));
    }
  }
}

// Tests that top toolbar button visibility matches the current mode and page.
TEST_F(TabGridToolbarsViewControllersTest, TopToolbarButtonVisibility) {
  UIButton* search_button = [top_toolbar_ valueForKey:@"searchButton"];
  UIButton* overflow_button = [top_toolbar_ valueForKey:@"overflowMenuButton"];
  UISearchBar* search_bar = [top_toolbar_ valueForKey:@"searchBar"];
  UIButton* select_all_button = [top_toolbar_ valueForKey:@"selectAllButton"];

  top_toolbar_.mode = TabGridMode::kNormal;
  top_toolbar_.page = TabGridPageRegularTabs;
  EXPECT_FALSE(search_button.hidden);
  EXPECT_FALSE(overflow_button.hidden);
  EXPECT_TRUE(search_bar.hidden);
  EXPECT_TRUE(select_all_button.hidden);

  top_toolbar_.page = TabGridPageTabGroups;
  EXPECT_TRUE(overflow_button.hidden);
  EXPECT_FALSE(search_button.hidden);

  top_toolbar_.mode = TabGridMode::kSearch;
  EXPECT_TRUE(search_button.hidden);
  EXPECT_TRUE(overflow_button.hidden);
  EXPECT_FALSE(search_bar.hidden);

  top_toolbar_.mode = TabGridMode::kSelection;
  EXPECT_TRUE(search_bar.hidden);
  EXPECT_FALSE(select_all_button.hidden);
  EXPECT_TRUE(overflow_button.hidden);
}

// Tests that the top toolbar's overflow menu is rebuilt for a new buttons
// delegate, as its actions go to the delegate it was made with.
TEST_F(TabGridToolbarsViewControllersTest,
       TopToolbarOverflowMenuFollowsDelegate) {
  UIButton* overflow_menu_button = nil;
  for (UIView* element in top_toolbar_.accessibilityElements) {
    if ([element.accessibilityIdentifier
            isEqualToString:kTabGridOverflowMenuButtonIdentifier]) {
      overflow_menu_button = base::apple::ObjCCastStrict<UIButton>(element);
    }
  }
  ASSERT_NE(nil, overflow_menu_button);
  UIMenu* menu = overflow_menu_button.menu;
  ASSERT_NE(nil, menu);

  // Held strongly, as `buttonsDelegate` is weak.
  id<TabGridToolbarsGridDelegate> delegate =
      OCMProtocolMock(@protocol(TabGridToolbarsGridDelegate));
  top_toolbar_.buttonsDelegate = delegate;
  UIMenu* new_menu = overflow_menu_button.menu;
  ASSERT_NE(menu, new_menu);
  ASSERT_EQ(menu.children.count, new_menu.children.count);

  // The first action creates a tab group, and goes to the new delegate.
  UIAction* create_group_action =
      base::apple::ObjCCastStrict<UIAction>(new_menu.children.firstObject);
  OCMExpect([delegate createNewTabGroupButtonTapped:nil]);
  [create_group_action performWithSender:nil target:nil];
  EXPECT_OCMOCK_VERIFY((id)delegate);
}
