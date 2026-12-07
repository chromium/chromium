// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_panel_view_controller.h"

#import <UIKit/UIKit.h>

#import <optional>

#import "base/apple/foundation_util.h"
#import "base/uuid.h"
#import "components/saved_tab_groups/public/types.h"
#import "ios/chrome/browser/saved_tab_groups/ui/tab_group_removal_type.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_panel_item.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_panel_removal_commands.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

using tab_groups::SharingState;

// Fake `TabGroupsPanelRemovalCommands` handler recording the requested actions.
@interface FakeTabGroupsPanelRemovalHandler
    : NSObject <TabGroupsPanelRemovalCommands>

// Number of times an action has been requested.
@property(nonatomic, readonly) int requestCount;
// Action type of the last request, if any.
@property(nonatomic, readonly) std::optional<TabGroupRemovalType>
    lastRemovalType;
// Item of the last request.
@property(nonatomic, readonly) TabGroupsPanelItem* lastItem;
// Source view of the last request.
@property(nonatomic, readonly) UIView* lastSourceView;

@end

@implementation FakeTabGroupsPanelRemovalHandler

- (void)requestTabGroupRemoval:(TabGroupRemovalType)removalType
                          item:(TabGroupsPanelItem*)item
                    sourceView:(UIView*)sourceView {
  _requestCount++;
  _lastRemovalType = removalType;
  _lastItem = item;
  _lastSourceView = sourceView;
}

@end

// Exposes the context menu `UICollectionViewDelegate` method, to trigger it
// without going through the deprecated protocol declaration.
@interface TabGroupsPanelViewController (Testing)
- (UIContextMenuConfiguration*)collectionView:(UICollectionView*)collectionView
    contextMenuConfigurationForItemAtIndexPath:(NSIndexPath*)indexPath
                                         point:(CGPoint)point;
@end

class TabGroupsPanelViewControllerTest : public PlatformTest {
 protected:
  TabGroupsPanelViewControllerTest() {
    view_controller_ = [[TabGroupsPanelViewController alloc] init];
    fake_tab_groups_panel_removal_handler_ =
        [[FakeTabGroupsPanelRemovalHandler alloc] init];
    view_controller_.tabGroupsPanelRemovalHandler =
        fake_tab_groups_panel_removal_handler_;
    scoped_window_.Get().rootViewController = view_controller_;
    [view_controller_.view layoutIfNeeded];
  }

  // Returns the collection view displaying the items.
  UICollectionView* CollectionView() {
    return chrome_test_util::FindViewByClass<UICollectionView>(
        view_controller_.view);
  }

  // Displays a single saved tab group item with `sharing_state` and returns it.
  TabGroupsPanelItem* PopulateItem(SharingState sharing_state) {
    TabGroupsPanelItem* item = [[TabGroupsPanelItem alloc]
        initWithSavedTabGroupID:base::Uuid::GenerateRandomV4()
                   sharingState:sharing_state];
    [view_controller_ populateOutOfDateMessageItem:nil
                                  notificationItem:nil
                                     tabGroupItems:@[ item ]];
    [CollectionView() layoutIfNeeded];
    return item;
  }

  // Returns the actions of the context menu of the first item.
  NSArray<UIMenuElement*>* ContextMenuElements() {
    UICollectionView* collection_view = CollectionView();
    NSIndexPath* index_path = [NSIndexPath indexPathForItem:0 inSection:0];
    UIContextMenuConfiguration* configuration =
        [view_controller_ collectionView:collection_view
            contextMenuConfigurationForItemAtIndexPath:index_path
                                                 point:CGPointZero];
    UIContextMenuActionProvider action_provider =
        [configuration valueForKey:@"actionProvider"];
    return action_provider(@[]).children;
  }

  // Triggers the only context menu action of the first item, and checks that
  // `fake_tab_groups_panel_removal_handler_` received `expected_removal_type`
  // for `item`, from its cell.
  void TriggerContextMenuActionAndCheckRequest(
      TabGroupsPanelItem* item,
      TabGroupRemovalType expected_removal_type) {
    UIView* cell = [CollectionView()
        cellForItemAtIndexPath:[NSIndexPath indexPathForItem:0 inSection:0]];
    ASSERT_NE(nil, cell);

    NSArray<UIMenuElement*>* elements = ContextMenuElements();
    ASSERT_EQ(1u, elements.count);
    UIAction* action = base::apple::ObjCCastStrict<UIAction>(elements[0]);
    ASSERT_EQ(0, fake_tab_groups_panel_removal_handler_.requestCount);

    [action performWithSender:nil target:nil];

    EXPECT_EQ(1, fake_tab_groups_panel_removal_handler_.requestCount);
    EXPECT_EQ(expected_removal_type,
              fake_tab_groups_panel_removal_handler_.lastRemovalType);
    EXPECT_NSEQ(item, fake_tab_groups_panel_removal_handler_.lastItem);
    EXPECT_EQ(cell, fake_tab_groups_panel_removal_handler_.lastSourceView);
  }

  ScopedKeyWindow scoped_window_;
  TabGroupsPanelViewController* view_controller_;
  FakeTabGroupsPanelRemovalHandler* fake_tab_groups_panel_removal_handler_;
};

// Tests that the context menu of a non-shared group requests to delete it.
TEST_F(TabGroupsPanelViewControllerTest, ContextMenuDeletesNotSharedGroup) {
  TabGroupsPanelItem* item = PopulateItem(SharingState::kNotShared);
  TriggerContextMenuActionAndCheckRequest(item, TabGroupRemovalType::kDelete);
}

// Tests that the context menu of a shared group requests to leave it.
TEST_F(TabGroupsPanelViewControllerTest, ContextMenuLeavesSharedGroup) {
  TabGroupsPanelItem* item = PopulateItem(SharingState::kShared);
  TriggerContextMenuActionAndCheckRequest(item,
                                          TabGroupRemovalType::kLeaveShared);
}

// Tests that the context menu of a shared group owned by the user requests to
// delete it.
TEST_F(TabGroupsPanelViewControllerTest, ContextMenuDeletesOwnedSharedGroup) {
  TabGroupsPanelItem* item = PopulateItem(SharingState::kSharedAndOwned);
  TriggerContextMenuActionAndCheckRequest(item,
                                          TabGroupRemovalType::kDeleteShared);
}
