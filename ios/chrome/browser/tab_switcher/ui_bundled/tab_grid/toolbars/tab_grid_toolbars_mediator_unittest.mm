// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_mediator.h"

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_mode_holder.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_configuration.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_grid_delegate.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_vertical_sidebar_configuration.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_vertical_sidebar_consumer.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

// Fake consumer recording the latest mode, delegate and batched configuration.
@interface FakeTabGridVerticalSidebarConsumer
    : NSObject <TabGridVerticalSidebarConsumer>
@property(nonatomic, readonly)
    TabGridVerticalSidebarConfiguration configuration;
@property(nonatomic, readonly) NSUInteger applyCount;
@end

@implementation FakeTabGridVerticalSidebarConsumer

// Properties of `TabGridVerticalSidebarConsumer`, which aren't
// auto-synthesized.
@synthesize buttonsDelegate = _buttonsDelegate;
@synthesize mode = _mode;

- (void)applyConfiguration:
    (const TabGridVerticalSidebarConfiguration&)configuration {
  _configuration = configuration;
  _applyCount++;
}

@end

namespace {

class TabGridToolbarsMediatorTest : public PlatformTest {
 protected:
  TabGridToolbarsMediatorTest()
      : mode_holder_([[TabGridModeHolder alloc] initWithTabGridState:nil]),
        mediator_(
            [[TabGridToolbarsMediator alloc] initWithModeHolder:mode_holder_]),
        sidebar_([[FakeTabGridVerticalSidebarConsumer alloc] init]) {}
  ~TabGridToolbarsMediatorTest() override { [mediator_ disconnect]; }

  TabGridModeHolder* mode_holder_;
  TabGridToolbarsMediator* mediator_;
  FakeTabGridVerticalSidebarConsumer* sidebar_;
};

// Tests that the vertical sidebar consumer gets the tab grid mode when set,
// and when it changes.
TEST_F(TabGridToolbarsMediatorTest, VerticalSidebarFollowsMode) {
  mode_holder_.mode = TabGridMode::kSearch;
  mediator_.verticalSidebarConsumer = sidebar_;
  EXPECT_EQ(TabGridMode::kSearch, sidebar_.mode);

  mode_holder_.mode = TabGridMode::kSelection;
  EXPECT_EQ(TabGridMode::kSelection, sidebar_.mode);
}

// Tests that the vertical sidebar consumer gets the toolbars configuration in
// one batched call, along with the buttons delegate.
TEST_F(TabGridToolbarsMediatorTest, VerticalSidebarGetsConfiguration) {
  mediator_.verticalSidebarConsumer = sidebar_;
  id<TabGridToolbarsGridDelegate> delegate =
      OCMProtocolMock(@protocol(TabGridToolbarsGridDelegate));
  [mediator_ setToolbarsButtonsDelegate:delegate];
  EXPECT_EQ(delegate, sidebar_.buttonsDelegate);

  TabGridToolbarsConfiguration* configuration =
      [[TabGridToolbarsConfiguration alloc]
          initWithPage:TabGridPageRegularTabs];
  configuration.searchButton = YES;
  configuration.searchButtonHidden = NO;
  configuration.newTabButton = YES;
  configuration.exitTabGridButton = NO;
  configuration.tabCount = 7;
  configuration.overflowMenuButton = YES;
  configuration.selectTabsButton = YES;
  configuration.closeAllButton = NO;
  configuration.closeOtherTabsButton = YES;
  [mediator_ setToolbarConfiguration:configuration];

  EXPECT_EQ(1u, sidebar_.applyCount);
  TabGridVerticalSidebarConfiguration expected;
  expected.page = TabGridPageRegularTabs;
  expected.search_button_enabled = true;
  expected.search_button_hidden = false;
  expected.new_tab_button_enabled = true;
  expected.done_button_enabled = false;
  expected.tab_count = 7;
  expected.overflow_menu_enabled = true;
  expected.select_tabs_action_enabled = true;
  expected.close_all_action_enabled = false;
  expected.close_other_tabs_enabled = true;
  EXPECT_EQ(expected, sidebar_.configuration);
}

// Tests that attaching the vertical sidebar consumer after the configuration
// and delegate were set still forwards them.
TEST_F(TabGridToolbarsMediatorTest, VerticalSidebarReceivesBufferedState) {
  id<TabGridToolbarsGridDelegate> delegate =
      OCMProtocolMock(@protocol(TabGridToolbarsGridDelegate));
  [mediator_ setToolbarsButtonsDelegate:delegate];
  TabGridToolbarsConfiguration* configuration =
      [[TabGridToolbarsConfiguration alloc]
          initWithPage:TabGridPageIncognitoTabs];
  configuration.tabCount = 5;
  [mediator_ setToolbarConfiguration:configuration];

  mediator_.verticalSidebarConsumer = sidebar_;
  EXPECT_EQ(delegate, sidebar_.buttonsDelegate);
  EXPECT_EQ(1u, sidebar_.applyCount);
  EXPECT_EQ(TabGridPageIncognitoTabs, sidebar_.configuration.page);
  EXPECT_EQ(5u, sidebar_.configuration.tab_count);
}

// Tests that disabling the buttons (e.g. during drag and drop) disables the
// vertical sidebar's while keeping the tab count, and that enabling them
// restores its configuration.
TEST_F(TabGridToolbarsMediatorTest, VerticalSidebarFollowsButtonsEnabled) {
  mediator_.verticalSidebarConsumer = sidebar_;
  TabGridToolbarsConfiguration* configuration =
      [[TabGridToolbarsConfiguration alloc]
          initWithPage:TabGridPageIncognitoTabs];
  configuration.newTabButton = YES;
  configuration.exitTabGridButton = YES;
  configuration.searchButtonHidden = YES;
  configuration.tabCount = 2;
  [mediator_ setToolbarConfiguration:configuration];

  // The page, Search's visibility and the tab count are kept, so that the
  // sidebar doesn't restyle New Tab or show Search during drag and drop.
  [mediator_ setButtonsEnabled:NO];
  EXPECT_EQ(TabGridPageIncognitoTabs, sidebar_.configuration.page);
  EXPECT_TRUE(sidebar_.configuration.search_button_hidden);
  EXPECT_FALSE(sidebar_.configuration.new_tab_button_enabled);
  EXPECT_FALSE(sidebar_.configuration.done_button_enabled);
  EXPECT_EQ(2u, sidebar_.configuration.tab_count);

  [mediator_ setButtonsEnabled:YES];
  EXPECT_EQ(TabGridPageIncognitoTabs, sidebar_.configuration.page);
  EXPECT_TRUE(sidebar_.configuration.new_tab_button_enabled);
  EXPECT_TRUE(sidebar_.configuration.done_button_enabled);
  EXPECT_EQ(2u, sidebar_.configuration.tab_count);
}

}  // namespace
