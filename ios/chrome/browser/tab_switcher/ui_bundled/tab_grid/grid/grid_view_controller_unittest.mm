// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/apple/foundation_util.h"
#import "base/numerics/safe_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/tab_groups/tab_group_color.h"
#import "components/tab_groups/tab_group_id.h"
#import "components/tab_groups/tab_group_visual_data.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group_range.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/rtl_geometry.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/ui/base_grid_mediator_items_provider.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/ui/base_grid_view_controller+Testing.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/ui/base_grid_view_controller+subclassing.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/ui/base_grid_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_cell.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_empty_state_view.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_item_identifier.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_layout.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_view_controller_mutator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/group_grid_cell.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_paging.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/tab_grid_transition_item.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/tab_grid_transition_layout.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_group_item.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_switcher_item.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/root_view_controller_test.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class BaseGridViewControllerTest : public RootViewControllerTest {
 public:
  BaseGridViewControllerTest()
      : identifier_a_(web::WebStateID::NewUnique()),
        identifier_b_(web::WebStateID::NewUnique()) {
    view_controller_ = [[BaseGridViewController alloc] init];
    // Load the view and notify its content will appear. This sets the data
    // source and loads the initial snapshot.
    [view_controller_ loadView];
    [view_controller_ contentWillAppearAnimated:NO];
    TabSwitcherItem* item_a =
        [[TabSwitcherItem alloc] initWithIdentifier:identifier_a_];
    TabSwitcherItem* item_b =
        [[TabSwitcherItem alloc] initWithIdentifier:identifier_b_];

    NSArray* items = @[
      [[GridItemIdentifier alloc] initWithTabItem:item_a],
      [[GridItemIdentifier alloc] initWithTabItem:item_b],
    ];
    [view_controller_ populateItems:items
             selectedItemIdentifier:[[GridItemIdentifier alloc]
                                        initWithTabItem:item_a]];
  }

 protected:
  // Attaches `view_controller_` as the root view controller and waits until at
  // least one cell is visible.
  [[nodiscard]] bool PresentGridAndWaitForVisibleCells() {
    SetRootViewController(view_controller_);

    return base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^bool {
          return view_controller_.collectionView.visibleCells.count > 0;
        });
  }

  // Returns the index path for the currently selected tab item in section 0.
  // Assumes `view_controller_.selectedIndex` is not `NSNotFound`.
  NSIndexPath* SelectedIndexPath() {
    return [NSIndexPath indexPathForItem:base::checked_cast<NSInteger>(
                                             view_controller_.selectedIndex)
                               inSection:0];
  }

  TabSwitcherItem* TabItemForIndex(NSInteger index) {
    GridDiffableDataSource* dataSource = view_controller_.diffableDataSource;
    return [dataSource
               itemIdentifierForIndexPath:[NSIndexPath indexPathForItem:index
                                                              inSection:0]]
        .tabSwitcherItem;
  }

  web::WebStateID IdentifierForIndex(NSInteger index) {
    return TabItemForIndex(index).identifier;
  }

  // Attaches `view_controller_` as the root view controller with a strict mock
  // mutator, and returns a cell whose tab the provider reports as actuated by
  // an actor task or not, depending on `is_actuated`.
  id SetUpCellForCloseButton(BOOL is_actuated) {
    close_button_item_ = [[GridItemIdentifier alloc]
        initWithTabItem:[[TabSwitcherItem alloc]
                            initWithIdentifier:identifier_a_]];
    id cell = OCMClassMock([GridCell class]);
    OCMStub([cell itemIdentifier]).andReturn(close_button_item_);
    provider_ = OCMProtocolMock(@protocol(BaseGridMediatorItemProvider));
    OCMStub([provider_ isItemActuated:close_button_item_])
        .andReturn(is_actuated);
    // The strict mock fails the test if the tab is closed when not expected.
    mutator_ = OCMStrictProtocolMock(@protocol(GridViewControllerMutator));
    view_controller_.gridProvider = provider_;
    view_controller_.mutator = mutator_;
    SetRootViewController(view_controller_);
    return cell;
  }

  // Returns the alert presented by `view_controller_`, waiting for it to be
  // presented, or nil if none is.
  UIAlertController* WaitForPresentedAlert() {
    if (!base::test::ios::WaitUntilConditionOrTimeout(
            base::test::ios::kWaitForUIElementTimeout, ^bool {
              return view_controller_.presentedViewController != nil;
            })) {
      return nil;
    }
    return base::apple::ObjCCast<UIAlertController>(
        view_controller_.presentedViewController);
  }

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  BaseGridViewController* view_controller_;
  // Set by `SetUpCellForCloseButton()`.
  GridItemIdentifier* close_button_item_;
  id provider_;
  id mutator_;
  const web::WebStateID identifier_a_;
  const web::WebStateID identifier_b_;
};

// Tests that the close button of a tab that no actor task is actuating closes
// the tab right away.
TEST_F(BaseGridViewControllerTest, CloseButtonClosesItem) {
  id cell = SetUpCellForCloseButton(/*is_actuated=*/NO);

  OCMExpect([mutator_ closeItemWithIdentifier:close_button_item_]);
  [view_controller_ closeButtonTappedForCell:cell];

  EXPECT_OCMOCK_VERIFY(mutator_);
  EXPECT_FALSE(view_controller_.presentedViewController);
}

// Tests that the close button of a tab that an actor task is actuating asks the
// user to confirm, and only closes the tab once they do.
TEST_F(BaseGridViewControllerTest, CloseButtonConfirmsClosingActuatedItem) {
  id cell = SetUpCellForCloseButton(/*is_actuated=*/YES);

  [view_controller_ closeButtonTappedForCell:cell];

  UIAlertController* alert = WaitForPresentedAlert();
  ASSERT_TRUE(alert);
  ASSERT_EQ(2u, alert.actions.count);

  OCMExpect([mutator_ closeItemWithIdentifier:close_button_item_]);
  UIAlertAction* end_task_action = alert.actions[0];
  void (^handler)(UIAlertAction*) = [end_task_action valueForKey:@"handler"];
  ASSERT_TRUE(handler);
  handler(end_task_action);

  EXPECT_OCMOCK_VERIFY(mutator_);
}

// Tests that dismissing the modals of the grid dismisses the alert asking the
// user to confirm closing an actuated tab, without closing the tab.
TEST_F(BaseGridViewControllerTest, DismissModalsDismissesCloseConfirmation) {
  id cell = SetUpCellForCloseButton(/*is_actuated=*/YES);
  [view_controller_ closeButtonTappedForCell:cell];
  ASSERT_TRUE(WaitForPresentedAlert());

  [view_controller_ dismissModals];

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return view_controller_.presentedViewController == nil;
      }));
}

// Tests that items are initialized.
TEST_F(BaseGridViewControllerTest, InitializeItems) {
  // Previously: The grid had 2 items and selectedIndex was 0.
  web::WebStateID newItemID = web::WebStateID::NewUnique();
  TabSwitcherItem* item =
      [[TabSwitcherItem alloc] initWithIdentifier:newItemID];
  [view_controller_
               populateItems:@[ [[GridItemIdentifier alloc]
                                 initWithTabItem:item] ]
      selectedItemIdentifier:[[GridItemIdentifier alloc] initWithTabItem:item]];
  EXPECT_EQ(newItemID, IdentifierForIndex(0));
  EXPECT_EQ(1U, [[view_controller_.diffableDataSource snapshot] numberOfItems]);
  EXPECT_EQ(0U, view_controller_.selectedIndex);
}

// Tests that an item is inserted.
TEST_F(BaseGridViewControllerTest, InsertItem) {
  // Previously: The grid had 2 items and selectedIndex was 0.
  web::WebStateID newItemID = web::WebStateID::NewUnique();
  TabSwitcherItem* item =
      [[TabSwitcherItem alloc] initWithIdentifier:newItemID];
  [view_controller_
                  insertItem:[[GridItemIdentifier alloc] initWithTabItem:item]
                beforeItemID:nil
      selectedItemIdentifier:[[GridItemIdentifier alloc] initWithTabItem:item]];
  EXPECT_EQ(3U, [[view_controller_.diffableDataSource snapshot] numberOfItems]);
  EXPECT_EQ(2U, view_controller_.selectedIndex);
}

// Tests that an item is removed.
TEST_F(BaseGridViewControllerTest, RemoveItem) {
  // Previously: The grid had 2 items and selectedIndex was 0.
  TabSwitcherItem* item_a =
      [[TabSwitcherItem alloc] initWithIdentifier:identifier_a_];
  TabSwitcherItem* item_b =
      [[TabSwitcherItem alloc] initWithIdentifier:identifier_b_];

  [view_controller_ removeItemWithIdentifier:[[GridItemIdentifier alloc]
                                                 initWithTabItem:item_a]
                      selectedItemIdentifier:[[GridItemIdentifier alloc]
                                                 initWithTabItem:item_b]];
  EXPECT_EQ(1U, [[view_controller_.diffableDataSource snapshot] numberOfItems]);
  EXPECT_EQ(0U, view_controller_.selectedIndex);
}

// Tests that an item is selected.
TEST_F(BaseGridViewControllerTest, SelectItem) {
  TabSwitcherItem* item_b =
      [[TabSwitcherItem alloc] initWithIdentifier:identifier_b_];
  // Previously: The grid had 2 items and selectedIndex was 0.
  [view_controller_ selectItemWithIdentifier:[[GridItemIdentifier alloc]
                                                 initWithTabItem:item_b]];
  EXPECT_EQ(1U, view_controller_.selectedIndex);
}

// Tests that when a nonexistent item is selected, the selected item index is
// NSNotFound
TEST_F(BaseGridViewControllerTest, SelectNonexistentItem) {
  TabSwitcherItem* item =
      [[TabSwitcherItem alloc] initWithIdentifier:web::WebStateID::NewUnique()];

  // Previously: The grid had 2 items and selectedIndex was 0.
  [view_controller_ selectItemWithIdentifier:[[GridItemIdentifier alloc]
                                                 initWithTabItem:item]];
  EXPECT_EQ(base::checked_cast<NSUInteger>(NSNotFound),
            view_controller_.selectedIndex);
}

// Tests that an item is replaced with a new identifier.
TEST_F(BaseGridViewControllerTest, ReplaceItem) {
  // Previously: The grid had 2 items and selectedIndex was 0.
  web::WebStateID newItemID = web::WebStateID::NewUnique();

  TabSwitcherItem* item_a =
      [[TabSwitcherItem alloc] initWithIdentifier:identifier_a_];
  TabSwitcherItem* item =
      [[TabSwitcherItem alloc] initWithIdentifier:newItemID];
  [view_controller_
              replaceItem:[[GridItemIdentifier alloc] initWithTabItem:item_a]
      withReplacementItem:[[GridItemIdentifier alloc] initWithTabItem:item]];
  EXPECT_EQ(newItemID, IdentifierForIndex(0));
}

// Tests that an item is replaced with same identifier.
TEST_F(BaseGridViewControllerTest, ReplaceItemSameIdentifier) {
  // This test requires that the collection view be placed on the screen.
  SetRootViewController(view_controller_);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return view_controller_.collectionView.visibleCells.count > 0;
      }));
  // Previously: The grid had 2 items and selectedIndex was 0.
  TabSwitcherItem* existingItem = TabItemForIndex(0);
  id mock_item = OCMPartialMock(existingItem);
  OCMStub([mock_item title]).andReturn(@"NEW-ITEM-TITLE");
  TabSwitcherItem* itemForReplace =
      [[TabSwitcherItem alloc] initWithIdentifier:identifier_a_];
  [view_controller_ replaceItem:[[GridItemIdentifier alloc]
                                    initWithTabItem:itemForReplace]
            withReplacementItem:[[GridItemIdentifier alloc]
                                    initWithTabItem:itemForReplace]];
  NSString* identifier_cell_a =
      [NSString stringWithFormat:@"%@0", kGridCellIdentifierPrefix];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        for (GridCell* cell in view_controller_.collectionView.visibleCells) {
          if ([cell.accessibilityIdentifier isEqual:identifier_cell_a]) {
            return [cell.title isEqual:@"NEW-ITEM-TITLE"];
          }
        }
        return false;
      }));
  EXPECT_EQ(identifier_a_, IdentifierForIndex(0));
}

// Tests that an item is not replaced if it doesn't exist.
TEST_F(BaseGridViewControllerTest, ReplaceItemNotFound) {
  // Previously: The grid had 2 items and selectedIndex was 0.
  web::WebStateID notFoundItemID = web::WebStateID::NewUnique();
  TabSwitcherItem* item =
      [[TabSwitcherItem alloc] initWithIdentifier:notFoundItemID];
  [view_controller_
              replaceItem:[[GridItemIdentifier alloc] initWithTabItem:item]
      withReplacementItem:[[GridItemIdentifier alloc] initWithTabItem:item]];
  EXPECT_NE(notFoundItemID, IdentifierForIndex(0));
  EXPECT_NE(notFoundItemID, IdentifierForIndex(1));
}

// Tests that the selected item is moved.
TEST_F(BaseGridViewControllerTest, MoveSelectedItem) {
  TabSwitcherItem* item_a =
      [[TabSwitcherItem alloc] initWithIdentifier:identifier_a_];
  // Previously: The grid had 2 items and selectedIndex was 0.
  [view_controller_ moveItem:[[GridItemIdentifier alloc] initWithTabItem:item_a]
                  beforeItem:nil];
  EXPECT_EQ(identifier_a_, IdentifierForIndex(1));
  EXPECT_EQ(1U, view_controller_.selectedIndex);
}

// Tests that a non-selected item is moved.
TEST_F(BaseGridViewControllerTest, MoveUnselectedItem) {
  TabSwitcherItem* item_a =
      [[TabSwitcherItem alloc] initWithIdentifier:identifier_a_];
  TabSwitcherItem* item_b =
      [[TabSwitcherItem alloc] initWithIdentifier:identifier_b_];
  // Previously: The grid had 2 items and selectedIndex was 0.
  [view_controller_
        moveItem:[[GridItemIdentifier alloc] initWithTabItem:item_b]
      beforeItem:[[GridItemIdentifier alloc] initWithTabItem:item_a]];
  EXPECT_EQ(identifier_a_, IdentifierForIndex(1));
  EXPECT_EQ(1U, view_controller_.selectedIndex);
}

// Tests that `replaceItem:withReplacementItem:` does not
// crash when updating an item that is scrolled offscreen.
TEST_F(BaseGridViewControllerTest, ReplaceScrolledOffScreenCell) {
  // This test requires that the collection view be placed on the screen.
  SetRootViewController(view_controller_);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        return view_controller_.collectionView.visibleCells.count > 0;
      }));
  GridDiffableDataSource* dataSource = view_controller_.diffableDataSource;
  // Keep adding items until we get an item that is offscreen. Since device
  // sizes may vary, this is better than creating a fixed number of items that
  // we think will overflow to offscreen items.
  NSUInteger visibleCellsCount =
      view_controller_.collectionView.visibleCells.count;
  while (visibleCellsCount >=
         static_cast<NSUInteger>([[dataSource snapshot] numberOfItems])) {
    web::WebStateID uniqueID = web::WebStateID::NewUnique();
    TabSwitcherItem* item =
        [[TabSwitcherItem alloc] initWithIdentifier:uniqueID];
    TabSwitcherItem* selectedItem =
        [[TabSwitcherItem alloc] initWithIdentifier:identifier_a_];
    [view_controller_
                    insertItem:[[GridItemIdentifier alloc] initWithTabItem:item]
                  beforeItemID:nil
        selectedItemIdentifier:[[GridItemIdentifier alloc]
                                   initWithTabItem:selectedItem]];
    // Spin the runloop to make sure that the visible cells are updated.
    base::test::ios::SpinRunLoopWithMinDelay(base::Milliseconds(1));
    visibleCellsCount = view_controller_.collectionView.visibleCells.count;
  }
  TabSwitcherItem* item_b =
      [[TabSwitcherItem alloc] initWithIdentifier:identifier_b_];
  // The last item ("B") is scrolled off screen.
  TabSwitcherItem* item =
      [[TabSwitcherItem alloc] initWithIdentifier:web::WebStateID::NewUnique()];
  // Do not crash due to cell being nil.
  [view_controller_
              replaceItem:[[GridItemIdentifier alloc] initWithTabItem:item_b]
      withReplacementItem:[[GridItemIdentifier alloc] initWithTabItem:item]];
}

// Tests that setting contentInsets translates physical left/right to
// directional leading/trailing respecting RTL.
TEST_F(BaseGridViewControllerTest, ContentInsetsRespectRTL) {
  GridLayout* grid_layout = base::apple::ObjCCastStrict<GridLayout>(
      view_controller_.collectionView.collectionViewLayout);
  ASSERT_TRUE(grid_layout);

  UIEdgeInsets insets = UIEdgeInsetsMake(10, 20, 30, 40);
  view_controller_.contentInsets = insets;

  EXPECT_EQ(view_controller_.collectionView.contentInset.top, 10);
  EXPECT_EQ(view_controller_.collectionView.contentInset.bottom, 30);
  const CGFloat expected_leading = UseRTLLayout() ? insets.right : insets.left;
  const CGFloat expected_trailing = UseRTLLayout() ? insets.left : insets.right;
  EXPECT_EQ(grid_layout.sectionInsets.leading, expected_leading);
  EXPECT_EQ(grid_layout.sectionInsets.trailing, expected_trailing);
}

// Tests that the empty state is laid out within the grid's safe area until
// `safeAreaHorizontalInsets` is set, and centers its content between those
// insets afterwards, even when the grid's own safe area is on the other side.
TEST_F(BaseGridViewControllerTest, EmptyStateFollowsSafeAreaHorizontalInsets) {
  // A grid safe area on the right, while the insets set below are on the left,
  // as when the grid's own safe area is out of date.
  static constexpr CGFloat kInset = 84;
  // Tolerance when comparing horizontal centers, to absorb pixel rounding.
  static constexpr CGFloat kCenterTolerance = 0.5;

  TabGridEmptyStateView* empty_state =
      [[TabGridEmptyStateView alloc] initWithPage:TabGridPageIncognitoTabs];
  view_controller_.emptyStateView = empty_state;
  view_controller_.additionalSafeAreaInsets = UIEdgeInsetsMake(0, 0, 0, kInset);
  SetRootViewController(view_controller_);
  [view_controller_.view layoutIfNeeded];

  UIView* background_view = view_controller_.collectionView.backgroundView;
  const CGFloat width = CGRectGetWidth(background_view.bounds);
  const UIEdgeInsets safe_area = background_view.safeAreaInsets;
  ASSERT_GE(safe_area.right, kInset);
  // The empty state may be scaled down while hidden, so its `frame` isn't
  // checked.
  EXPECT_DOUBLE_EQ(CGRectGetWidth(empty_state.bounds),
                   width - safe_area.left - safe_area.right);
  EXPECT_DOUBLE_EQ(empty_state.center.x,
                   (safe_area.left + width - safe_area.right) / 2);

  view_controller_.safeAreaHorizontalInsets = UIEdgeInsetsMake(0, kInset, 0, 0);
  [view_controller_.view layoutIfNeeded];

  EXPECT_DOUBLE_EQ(CGRectGetWidth(empty_state.bounds), width - kInset);
  EXPECT_DOUBLE_EQ(empty_state.center.x, (kInset + width) / 2);
  NSArray<UILabel*>* labels =
      chrome_test_util::FindViewsByClass<UILabel>(empty_state);
  ASSERT_GT(labels.count, 0u);
  for (UILabel* label in labels) {
    CGPoint center =
        [label convertPoint:CGPointMake(CGRectGetMidX(label.bounds),
                                        CGRectGetMidY(label.bounds))
                     toView:empty_state];
    EXPECT_NEAR(center.x, CGRectGetMidX(empty_state.bounds), kCenterTolerance)
        << label.text;
  }
}

// Tests that `dragInteractionEnabled` in `TabGridMode::kSelection` updates
// dynamically when `multipleScenesAvailable` changes.
TEST_F(BaseGridViewControllerTest,
       DragInteractionEnabledMultipleScenesAvailable) {
  [view_controller_ setTabGridMode:TabGridMode::kNormal];
  EXPECT_TRUE(view_controller_.collectionView.dragInteractionEnabled);

  [view_controller_ setTabGridMode:TabGridMode::kSelection];
  EXPECT_FALSE(view_controller_.collectionView.dragInteractionEnabled);

  [view_controller_ setMultipleScenesAvailable:YES];
  EXPECT_TRUE(view_controller_.collectionView.dragInteractionEnabled);

  [view_controller_ setMultipleScenesAvailable:NO];
  EXPECT_FALSE(view_controller_.collectionView.dragInteractionEnabled);
}

// Tests that `transitionLayout.activeCell` has a non-empty frame when the
// selected tab cell is visible on screen and becomes nil when deselected.
TEST_F(BaseGridViewControllerTest,
       TransitionLayoutActiveCellReflectsSelectionAndVisibility) {
  ASSERT_TRUE(PresentGridAndWaitForVisibleCells());

  TabGridTransitionItem* active_cell =
      view_controller_.transitionLayout.activeCell;
  ASSERT_NE(active_cell, nil);
  EXPECT_FALSE(CGRectIsEmpty(active_cell.originalFrame));

  [view_controller_ selectItemWithIdentifier:nil];
  EXPECT_EQ(view_controller_.transitionLayout.activeCell, nil);
}

// Tests that `transitionLayout.activeCell` returns nil when UIKit reports the
// selected index path in `indexPathsForVisibleItems` while
// `cellForItemAtIndexPath:` returns nil.
TEST_F(BaseGridViewControllerTest,
       TransitionLayoutActiveCellNilWhenVisibleIndexHasNilCell) {
  ASSERT_TRUE(PresentGridAndWaitForVisibleCells());
  ASSERT_NE(view_controller_.selectedIndex,
            base::checked_cast<NSUInteger>(NSNotFound));

  NSIndexPath* selected_index_path = SelectedIndexPath();
  ASSERT_TRUE([view_controller_.collectionView.indexPathsForVisibleItems
      containsObject:selected_index_path]);
  id collection_view_mock = OCMPartialMock(view_controller_.collectionView);
  OCMStub([collection_view_mock cellForItemAtIndexPath:selected_index_path])
      .andReturn(nil);

  EXPECT_EQ(view_controller_.transitionLayout.activeCell, nil);
  [collection_view_mock stopMocking];
}

// Tests that `transitionLayout.activeCell` returns nil when the selected
// visible cell has an empty `snapshotFrame`.
TEST_F(BaseGridViewControllerTest,
       TransitionLayoutActiveCellNilWhenSnapshotFrameIsEmpty) {
  ASSERT_TRUE(PresentGridAndWaitForVisibleCells());
  ASSERT_NE(view_controller_.selectedIndex,
            base::checked_cast<NSUInteger>(NSNotFound));

  GridCell* selected_cell =
      base::apple::ObjCCastStrict<GridCell>([view_controller_.collectionView
          cellForItemAtIndexPath:SelectedIndexPath()]);
  ASSERT_NE(selected_cell, nil);
  id cell_mock = OCMPartialMock(selected_cell);
  OCMStub([cell_mock snapshotFrame]).andReturn(CGRectZero);

  EXPECT_EQ(view_controller_.transitionLayout.activeCell, nil);
  [cell_mock stopMocking];
}

// Tests that `GroupGridCell` reflects `[gridProvider isItemActuated:]` on
// initial configuration and updates when the group item is reconfigured.
TEST_F(BaseGridViewControllerTest, GroupCellReflectsActuatedState) {
  TabGroup group(tab_groups::TabGroupId::GenerateNew(),
                 tab_groups::TabGroupVisualData(
                     u"Trip", tab_groups::TabGroupColorId::kBlue),
                 TabGroupRange(0, 2));

  TabGroupItem* group_item = [[TabGroupItem alloc] initWithTabGroup:&group];
  GridItemIdentifier* group_identifier =
      [[GridItemIdentifier alloc] initWithGroupItem:group_item];

  __block BOOL is_actuated = YES;
  id provider = OCMProtocolMock(@protocol(BaseGridMediatorItemProvider));
  OCMStub([provider isItemActuated:group_identifier])
      .andDo(^(NSInvocation* invocation) {
        [invocation setReturnValue:&is_actuated];
      });
  view_controller_.gridProvider = provider;

  [view_controller_ populateItems:@[ group_identifier ]
           selectedItemIdentifier:nil];
  ASSERT_TRUE(PresentGridAndWaitForVisibleCells());

  NSIndexPath* index_path = [NSIndexPath indexPathForItem:0 inSection:0];
  GroupGridCell* group_cell = base::apple::ObjCCastStrict<GroupGridCell>(
      [view_controller_.collectionView cellForItemAtIndexPath:index_path]);
  ASSERT_NE(group_cell, nil);
  EXPECT_TRUE(group_cell.underActorControl);

  is_actuated = NO;
  [view_controller_ replaceItem:group_identifier
            withReplacementItem:group_identifier];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^bool {
        GroupGridCell* updated_cell =
            base::apple::ObjCCastStrict<GroupGridCell>(
                [view_controller_.collectionView
                    cellForItemAtIndexPath:index_path]);
        return updated_cell && !updated_cell.underActorControl;
      }));
}
