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

namespace {

// Size of the tab grid on a folded iPhone Duo, in portrait.
constexpr CGSize kFoldedPortraitSize = {466, 678};
// Size of the tab grid on a folded iPhone Duo, in landscape.
constexpr CGSize kFoldedLandscapeSize = {678, 466};
// Width of the vertical bar column on a folded iPhone Duo.
constexpr CGFloat kVerticalBarWidth = 84;
// Bottom safe area inset on a folded iPhone Duo.
constexpr CGFloat kBottomSafeAreaInset = 34;
// Bottom content inset pushed by the tab grid on a folded iPhone Duo.
constexpr CGFloat kBottomContentInset = 94;
// Horizontal padding between a cell and the content area, on each side, in a
// compact horizontal size class.
constexpr CGFloat kCellHorizontalPadding = 16;
// Number of sections populated by `PopulateAllSections()`.
constexpr NSInteger kSectionCount = 3;
// Tolerance when comparing layout values.
constexpr CGFloat kLayoutTolerance = 1e-3;

}  // namespace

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

  // Populates the out-of-date message, notification, and tab groups sections.
  void PopulateAllSections() {
    TabGroupsPanelItem* out_of_date_item =
        [[TabGroupsPanelItem alloc] initWithOutOfDateMessage];
    TabGroupsPanelItem* notification_item =
        [[TabGroupsPanelItem alloc] initWithNotificationText:@"Notification"];
    TabGroupsPanelItem* group_item = [[TabGroupsPanelItem alloc]
        initWithSavedTabGroupID:base::Uuid::GenerateRandomV4()
                   sharingState:SharingState::kNotShared];
    [view_controller_ populateOutOfDateMessageItem:out_of_date_item
                                  notificationItem:notification_item
                                     tabGroupItems:@[ group_item ]];
  }

  // Resizes the window and view controller to `size`, applies
  // `additional_safe_area_insets` and `content_insets`, and forces layout.
  void ConfigureLayout(CGSize size,
                       UIEdgeInsets additional_safe_area_insets,
                       UIEdgeInsets content_insets) {
    UIWindow* window = scoped_window_.Get();
    // Use the compact layout, whose cells have a fixed horizontal padding.
    window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
    [window updateTraitsIfNeeded];
    CGRect bounds = CGRectMake(0, 0, size.width, size.height);
    window.frame = bounds;
    view_controller_.view.frame = bounds;
    view_controller_.additionalSafeAreaInsets = additional_safe_area_insets;
    view_controller_.contentInsets = content_insets;
    [view_controller_.view layoutIfNeeded];
    [CollectionView() layoutIfNeeded];
  }

  // Checks that the first cell in every section has `kCellHorizontalPadding` on
  // each side inside the content area bounded by `content_insets`.
  void ExpectSymmetricCellPaddingForAllSections(CGFloat container_width,
                                                UIEdgeInsets content_insets) {
    const CGFloat expected_content_width =
        container_width - content_insets.left - content_insets.right;
    UICollectionView* collection_view = CollectionView();
    for (NSInteger section = 0; section < kSectionCount; ++section) {
      SCOPED_TRACE(section);
      UICollectionViewCell* cell = [collection_view
          cellForItemAtIndexPath:[NSIndexPath indexPathForItem:0
                                                     inSection:section]];
      ASSERT_NE(nil, cell);
      const CGFloat left_padding =
          CGRectGetMinX(cell.frame) - content_insets.left;
      const CGFloat right_padding =
          (container_width - content_insets.right) - CGRectGetMaxX(cell.frame);
      EXPECT_NEAR(kCellHorizontalPadding, left_padding, kLayoutTolerance);
      EXPECT_NEAR(kCellHorizontalPadding, right_padding, kLayoutTolerance);
      EXPECT_NEAR(expected_content_width - 2 * kCellHorizontalPadding,
                  CGRectGetWidth(cell.frame), kLayoutTolerance);
    }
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

// Tests that all sections lay out cells with symmetric horizontal padding
// inside the content area when a right safe area inset and matching
// `contentInsets` are applied (e.g. Duo folded portrait).
TEST_F(TabGroupsPanelViewControllerTest,
       CellsHaveSymmetricPaddingWithRightSafeAreaAndContentInsets) {
  const UIEdgeInsets content_insets =
      UIEdgeInsetsMake(0, 0, kBottomContentInset, kVerticalBarWidth);

  PopulateAllSections();
  ConfigureLayout(
      kFoldedPortraitSize,
      UIEdgeInsetsMake(0, 0, kBottomSafeAreaInset, kVerticalBarWidth),
      content_insets);

  ExpectSymmetricCellPaddingForAllSections(kFoldedPortraitSize.width,
                                           content_insets);
}

// Tests that all sections lay out cells with symmetric horizontal padding
// inside the content area when a left safe area inset and matching
// `contentInsets` are applied (e.g. Duo folded landscape).
TEST_F(TabGroupsPanelViewControllerTest,
       CellsHaveSymmetricPaddingWithLeftSafeAreaAndContentInsets) {
  const UIEdgeInsets content_insets =
      UIEdgeInsetsMake(0, kVerticalBarWidth, kBottomContentInset, 0);

  PopulateAllSections();
  ConfigureLayout(
      kFoldedLandscapeSize,
      UIEdgeInsetsMake(0, kVerticalBarWidth, kBottomSafeAreaInset, 0),
      content_insets);

  ExpectSymmetricCellPaddingForAllSections(kFoldedLandscapeSize.width,
                                           content_insets);
}
