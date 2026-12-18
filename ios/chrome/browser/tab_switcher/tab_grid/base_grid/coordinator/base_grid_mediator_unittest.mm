// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/coordinator/base_grid_mediator.h"

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#import <algorithm>
#import <memory>

#import "base/apple/foundation_util.h"
#import "base/barrier_closure.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_timeouts.h"
#import "base/time/time.h"
#import "components/commerce/core/commerce_feature_list.h"
#import "components/saved_tab_groups/public/saved_tab_group.h"
#import "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#import "components/saved_tab_groups/test_support/mock_tab_group_sync_service.h"
#import "components/tab_groups/tab_group_id.h"
#import "components/tab_groups/tab_group_visual_data.h"
#import "ios/chrome/browser/commerce/model/shopping_persisted_data_tab_helper.h"
#import "ios/chrome/browser/drag_and_drop/model/drag_item_util.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/main/model/browser_web_state_list_delegate.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_service.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/share_kit/model/test_share_kit_service.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_utils.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/web_state_list_builder_from_description.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/snapshots/model/model_swift.h"
#import "ios/chrome/browser/snapshots/model/snapshot_browser_agent.h"
#import "ios/chrome/browser/snapshots/model/snapshot_id.h"
#import "ios/chrome/browser/snapshots/model/snapshot_id_wrapper.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_collection_drag_drop_metrics.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_item_identifier.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_mediator_test.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/incognito/incognito_grid_mediator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/regular/regular_grid_mediator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/selected_grid_items.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_mode_holder.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbars_configuration.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/test/fake_tab_grid_toolbars_mediator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_group_item.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_switcher_item.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/test/drag_drop_test_util.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/test/fake_drop_placeholder_context.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/test/fake_tab_collection_consumer.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/web_state_tab_switcher_item.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"

using tab_groups::SavedTabGroup;
using tab_groups::SavedTabGroupTab;
using tab_groups::TabGroupId;
using testing::_;

namespace {

// URL to be used for drag and drop tests.
const char kDraggedUrl[] = "https://dragged_url.com";

// BaseGridMediatorTest is parameterized on this enum to test all children
// mediator.
enum GridMediatorType { TEST_REGULAR_MEDIATOR, TEST_INCOGNITO_MEDIATOR };

const char kHasPriceDropUserAction[] = "Commerce.TabGridSwitched.HasPriceDrop";
const char kHasNoPriceDropUserAction[] = "Commerce.TabGridSwitched.NoPriceDrop";

}  // namespace

@interface BaseGridMediator (Test) <SnapshotStorageObserver>
@end

class BaseGridMediatorTest
    : public GridMediatorTestClass,
      public ::testing::WithParamInterface<GridMediatorType> {
 public:
  BaseGridMediatorTest() {}
  ~BaseGridMediatorTest() override {}

  void SetUp() override {
    GridMediatorTestClass::SetUp();
    mode_holder_ = [[TabGridModeHolder alloc] initWithTabGridState:nil];
    if (GetParam() == TEST_INCOGNITO_MEDIATOR) {
      mediator_ =
          [[IncognitoGridMediator alloc] initWithModeHolder:mode_holder_];
    } else {
      share_kit_service_ = std::make_unique<TestShareKitService>(
          nullptr, nullptr, nullptr, tab_group_service_);

      mediator_ = [[RegularGridMediator alloc]
           initWithModeHolder:mode_holder_
          tabGroupSyncService:tab_group_sync_service_.get()
              shareKitService:share_kit_service_.get()
             messagingService:nil];
    }
    mediator_.consumer = consumer_;
    mediator_.browser = browser_.get();
    mediator_.toolbarsMutator = fake_toolbars_mediator_;
    [mediator_ currentlySelectedGrid:YES];
  }

  void TearDown() override {
    [mediator_ disconnect];
    GridMediatorTestClass::TearDown();
  }

  // Checks that the drag item origin metric is logged in UMA.
  void ExpectThatDragItemOriginMetricLogged(DragItemOrigin origin,
                                            int count = 1) {
    histogram_tester_.ExpectUniqueSample(kUmaGridViewDragOrigin, origin, count);
  }

 protected:
  std::unique_ptr<ShareKitService> share_kit_service_;
  BaseGridMediator* mediator_;
  base::HistogramTester histogram_tester_;
  TabGridModeHolder* mode_holder_;
};

// Variation on BaseGridMediatorTest which enable PriceDropIndicatorsFlag.
class BaseGridMediatorWithPriceDropIndicatorsTest
    : public BaseGridMediatorTest {
 protected:
  void SetFakePriceDrop(web::WebState* web_state) {
    ShoppingPersistedDataTabHelper::PriceDrop price_drop;
    price_drop.current_price = @"$5";
    price_drop.previous_price = @"$10";
    price_drop.url = web_state->GetLastCommittedURL();
    price_drop.timestamp = base::Time::Now();
    ShoppingPersistedDataTabHelper::FromWebState(web_state)
        ->SetPriceDropForTesting(
            std::make_unique<ShoppingPersistedDataTabHelper::PriceDrop>(
                std::move(price_drop)));
  }
};

#pragma mark - Consumer tests

// Tests drag and dropping an item that has been closed.
TEST_P(BaseGridMediatorTest, DragAndDropClosedItem) {
  std::unique_ptr<web::FakeWebState> web_state =
      CreateFakeWebStateWithURL(GURL("https://google.com"));
  web::WebState* web_state_ptr = web_state.get();
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state), WebStateList::InsertionParams::AtIndex(1));

  mode_holder_.mode = TabGridMode::kSelection;
  [mediator_
      addToSelectionItemID:[GridItemIdentifier tabIdentifier:web_state_ptr]];

  browser_->GetWebStateList()->CloseWebStateAt(
      1, WebStateList::ClosingReason::kUserAction);
  EXPECT_EQ(0UL, [mediator_ allSelectedDragItems].count);
}

// Tests that the consumer is populated after the tab model is set on the
// mediator.
TEST_P(BaseGridMediatorTest, ConsumerPopulateItems) {
  EXPECT_EQ(3UL, consumer_.items.size());
  EXPECT_EQ(original_selected_identifier_,
            consumer_.selectedItem.tabSwitcherItem.identifier);
}

// Tests that the consumer is notified when a web state is inserted.
TEST_P(BaseGridMediatorTest, ConsumerInsertItem) {
  ASSERT_EQ(3UL, consumer_.items.size());
  std::unique_ptr<web::FakeWebState> web_state =
      CreateFakeWebStateWithURL(GURL());
  web::WebStateID item_identifier = web_state.get()->GetUniqueIdentifier();
  browser_->GetWebStateList()->InsertWebState(
      std::move(web_state), WebStateList::InsertionParams::AtIndex(1));
  EXPECT_EQ(4UL, consumer_.items.size());
  // The same ID should be selected after the insertion, since the new web state
  // wasn't selected.
  EXPECT_EQ(original_selected_identifier_,
            consumer_.selectedItem.tabSwitcherItem.identifier);
  EXPECT_EQ(item_identifier, consumer_.items[1]);
  EXPECT_FALSE(std::ranges::contains(original_identifiers_, item_identifier));
}

// Tests that the consumer is notified when a web state is removed.
// The selected web state at index 1 is removed. The web state originally
// at index 2 should be the new selected item.
TEST_P(BaseGridMediatorTest, ConsumerRemoveItem) {
  browser_->GetWebStateList()->CloseWebStateAt(
      1, WebStateList::ClosingReason::kDefault);
  EXPECT_EQ(2UL, consumer_.items.size());
  // Expect that a different web state is selected now.
  EXPECT_NE(original_selected_identifier_,
            consumer_.selectedItem.tabSwitcherItem.identifier);
}

// Tests that the consumer is notified when the active web state is changed.
TEST_P(BaseGridMediatorTest, ConsumerUpdateSelectedItem) {
  EXPECT_EQ(original_selected_identifier_,
            consumer_.selectedItem.tabSwitcherItem.identifier);
  browser_->GetWebStateList()->ActivateWebStateAt(2);
  EXPECT_EQ(
      browser_->GetWebStateList()->GetWebStateAt(2)->GetUniqueIdentifier(),
      consumer_.selectedItem.tabSwitcherItem.identifier);
}

// Tests that the consumer is notified when a web state is replaced.
// The selected item is replaced, so the new selected item id should be the
// id of the new item.
TEST_P(BaseGridMediatorTest, ConsumerReplaceItem) {
  std::unique_ptr<web::FakeWebState> new_web_state =
      CreateFakeWebStateWithURL(GURL());
  web::WebStateID new_item_identifier = new_web_state->GetUniqueIdentifier();
  @autoreleasepool {
    browser_->GetWebStateList()->ReplaceWebStateAt(1, std::move(new_web_state));
  }
  EXPECT_EQ(3UL, consumer_.items.size());
  EXPECT_EQ(new_item_identifier,
            consumer_.selectedItem.tabSwitcherItem.identifier);
  EXPECT_EQ(new_item_identifier, consumer_.items[1]);
  EXPECT_FALSE(
      std::ranges::contains(original_identifiers_, new_item_identifier));
}

// Tests that the consumer is notified when a web state is moved.
TEST_P(BaseGridMediatorTest, ConsumerMoveItem) {
  web::WebStateID item1 = consumer_.items[1];
  web::WebStateID item2 = consumer_.items[2];
  browser_->GetWebStateList()->MoveWebStateAt(1, 2);
  EXPECT_EQ(item1, consumer_.items[2]);
  EXPECT_EQ(item2, consumer_.items[1]);
}

#pragma mark - Command tests

// Tests that the active index is updated when `-selectItemWithID:` is called.
// Tests that the consumer's selected index is updated.
TEST_P(BaseGridMediatorTest, SelectItemCommand) {
  // Previous selected index is 1.
  web::WebStateID identifier =
      browser_->GetWebStateList()->GetWebStateAt(2)->GetUniqueIdentifier();
  [mediator_ selectItemWithID:identifier
                  pinnedState:WebStateSearchCriteria::PinnedState::kNonPinned
       isFirstActionOnTabGrid:NO];
  EXPECT_EQ(2, browser_->GetWebStateList()->active_index());
  EXPECT_EQ(identifier, consumer_.selectedItem.tabSwitcherItem.identifier);
}

// Tests that the active index is updated when `-selectItemWithID:` is called.
// Tests that the consumer's selected index is updated with pinned state.
TEST_P(BaseGridMediatorTest, SelectPinnedItemCommand) {
  if (GetParam() == TEST_INCOGNITO_MEDIATOR || !IsPinnedTabsEnabled()) {
    // Test only available in non-incognito when pinned tabs are enabled.
    return;
  }
  WebStateList* web_state_list = browser_->GetWebStateList();
  web::WebStateID identifier_0 =
      web_state_list->GetWebStateAt(0)->GetUniqueIdentifier();
  web::WebStateID identifier_1 =
      web_state_list->GetWebStateAt(1)->GetUniqueIdentifier();
  web::WebStateID identifier_2 =
      web_state_list->GetWebStateAt(2)->GetUniqueIdentifier();
  [mediator_ setPinState:YES forItemWithID:identifier_0];
  ASSERT_EQ(1, browser_->GetWebStateList()->active_index());
  ASSERT_EQ(identifier_1, consumer_.selectedItem.tabSwitcherItem.identifier);

  [mediator_ selectItemWithID:identifier_0
                  pinnedState:WebStateSearchCriteria::PinnedState::kPinned
       isFirstActionOnTabGrid:NO];

  EXPECT_EQ(0, browser_->GetWebStateList()->active_index());
  EXPECT_EQ(identifier_0, consumer_.selectedItem.tabSwitcherItem.identifier);

  [mediator_ selectItemWithID:identifier_2
                  pinnedState:WebStateSearchCriteria::PinnedState::kNonPinned
       isFirstActionOnTabGrid:NO];

  EXPECT_EQ(2, browser_->GetWebStateList()->active_index());
  EXPECT_EQ(identifier_2, consumer_.selectedItem.tabSwitcherItem.identifier);

  // Selecting the pinned one with pinnedState::kNonPinned fails.
  [mediator_ selectItemWithID:identifier_0
                  pinnedState:WebStateSearchCriteria::PinnedState::kNonPinned
       isFirstActionOnTabGrid:NO];

  EXPECT_EQ(2, browser_->GetWebStateList()->active_index());
  EXPECT_EQ(identifier_2, consumer_.selectedItem.tabSwitcherItem.identifier);
}

// Tests the pinned tab command.
TEST_P(BaseGridMediatorTest, PinItemCommand) {
  if (GetParam() == TEST_INCOGNITO_MEDIATOR || !IsPinnedTabsEnabled()) {
    // Test only available in non-incognito when pinned tabs are enabled.
    return;
  }
  WebStateList* web_state_list = browser_->GetWebStateList();
  // At first the second web state is active.
  ASSERT_EQ(1, web_state_list->active_index());
  ASSERT_EQ(0, web_state_list->pinned_tabs_count());

  web::WebStateID selected_identifier =
      web_state_list->GetWebStateAt(1)->GetUniqueIdentifier();
  web::WebStateID identifier =
      web_state_list->GetWebStateAt(2)->GetUniqueIdentifier();

  [mediator_ setPinState:YES forItemWithID:identifier];

  // The pinned web state moved to the first position, moving the others.
  EXPECT_EQ(1, web_state_list->pinned_tabs_count());
  EXPECT_EQ(2, web_state_list->active_index());
  EXPECT_EQ(selected_identifier,
            consumer_.selectedItem.tabSwitcherItem.identifier);

  [mediator_ setPinState:NO forItemWithID:identifier];

  // The pinned web state moves back to the end of the WebStateList.
  EXPECT_EQ(0, web_state_list->pinned_tabs_count());
  EXPECT_EQ(1, web_state_list->active_index());
  EXPECT_EQ(selected_identifier,
            consumer_.selectedItem.tabSwitcherItem.identifier);
}

// Tests that the WebStateList count is decremented when
// `-closeItemWithID:` is called.
// Tests that the consumer's item count is also decremented.
TEST_P(BaseGridMediatorTest, CloseItemCommand) {
  // Previously there were 3 items.
  web::WebStateID identifier =
      browser_->GetWebStateList()->GetWebStateAt(0)->GetUniqueIdentifier();
  [mediator_ closeItemWithID:identifier];
  EXPECT_EQ(2, browser_->GetWebStateList()->count());
  EXPECT_EQ(2UL, consumer_.items.size());
}

// Tests that only the tabs that an actor task is actuating are reported as
// actuated, so that the user is asked to confirm closing them.
TEST_P(BaseGridMediatorTest, IsItemActuated) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  web::WebState* actuated_web_state = web_state_list->GetWebStateAt(0);
  ActorTabHelper::CreateForWebState(actuated_web_state);
  ActorTabHelper::FromWebState(actuated_web_state)
      ->SetControlState(actor::ActorControlState::kActorControlled);
  // The task of this tab is paused.
  web::WebState* paused_web_state = web_state_list->GetWebStateAt(1);
  ActorTabHelper::CreateForWebState(paused_web_state);
  ActorTabHelper::FromWebState(paused_web_state)
      ->SetControlState(actor::ActorControlState::kUserControlled);
  web::WebState* other_web_state = web_state_list->GetWebStateAt(2);

  EXPECT_TRUE([mediator_
      isItemActuated:[GridItemIdentifier tabIdentifier:actuated_web_state]]);
  EXPECT_FALSE([mediator_
      isItemActuated:[GridItemIdentifier tabIdentifier:paused_web_state]]);
  EXPECT_FALSE([mediator_
      isItemActuated:[GridItemIdentifier tabIdentifier:other_web_state]]);
}

// Tests that when `-addNewItem` is called, the WebStateList count is
// incremented, the `active_index` is at the end of WebStateList, the new
// web state has no opener, and the URL is the New Tab Page.
// Tests that the consumer has added an item with the correct identifier.
TEST_P(BaseGridMediatorTest, AddNewItemAtEndCommand) {
  // Previously there were 3 items and the selected index was 1.
  [mediator_ addNewItem];
  EXPECT_EQ(4, browser_->GetWebStateList()->count());
  EXPECT_EQ(3, browser_->GetWebStateList()->active_index());
  web::WebState* web_state = browser_->GetWebStateList()->GetWebStateAt(3);
  ASSERT_TRUE(web_state);
  EXPECT_EQ(web_state->GetBrowserState(), profile_.get());
  EXPECT_FALSE(web_state->HasOpener());
  // The URL of pending item (i.e. kChromeUINewTabURL) will not be returned
  // here because WebState doesn't load the URL until it's visible and
  // NavigationManager::GetVisibleURL requires WebState::IsLoading to be true
  // to return pending item's URL.
  EXPECT_EQ("", web_state->GetVisibleURL().spec());
  web::WebStateID identifier = web_state->GetUniqueIdentifier();
  EXPECT_FALSE(std::ranges::contains(original_identifiers_, identifier));
  // Consumer checks.
  EXPECT_EQ(4UL, consumer_.items.size());
  EXPECT_EQ(identifier, consumer_.selectedItem.tabSwitcherItem.identifier);
  EXPECT_EQ(identifier, consumer_.items[3]);
}

// Tests that `-addNewItem` is a no-op if the mediator's browser
// is nullptr.
TEST_P(BaseGridMediatorTest, AddNewItemWithNoBrowserCommand) {
  mediator_.browser = nullptr;
  ASSERT_EQ(3, browser_->GetWebStateList()->count());
  ASSERT_EQ(1, browser_->GetWebStateList()->active_index());
  [mediator_ addNewItem];
  EXPECT_EQ(3, browser_->GetWebStateList()->count());
  EXPECT_EQ(1, browser_->GetWebStateList()->active_index());
  mediator_.browser = browser_.get();
}

// Tests that when `-searchItemsWithText:` is called, there is no change in the
// items in WebStateList and the correct items are populated by the consumer.
TEST_P(BaseGridMediatorTest, SearchItemsWithTextCommand) {
  // Capture ordered original IDs.
  std::vector<web::WebStateID> pre_search_ids;
  for (int i = 0; i < 3; i++) {
    web::WebState* web_state = browser_->GetWebStateList()->GetWebStateAt(i);
    pre_search_ids.push_back(web_state->GetUniqueIdentifier());
  }
  web::WebStateID expected_result_identifier =
      browser_->GetWebStateList()->GetWebStateAt(2)->GetUniqueIdentifier();

  [mediator_ searchItemsWithText:@"hello"];

  // Only one result should be found.
  EXPECT_TRUE(WaitForConsumerUpdates(1UL));
  EXPECT_EQ(expected_result_identifier, consumer_.items[0]);

  // Web states count should not change.
  EXPECT_EQ(3, browser_->GetWebStateList()->count());
  // Active index should not change.
  EXPECT_EQ(1, browser_->GetWebStateList()->active_index());
  // The order of the items should be the same.
  for (int i = 0; i < 3; i++) {
    web::WebState* web_state = browser_->GetWebStateList()->GetWebStateAt(i);
    ASSERT_TRUE(web_state);
    web::WebStateID identifier = web_state->GetUniqueIdentifier();
    EXPECT_EQ(identifier, pre_search_ids[i]);
  }
}

// Tests that after `-searchItemsWithText:` is called, then call
// `-selectItemWithID:` with a pinned item's id, and tests that the consumer's
// selected index is updated with pinned state.
TEST_P(BaseGridMediatorTest, SearchPinnedItemsWithTextCommandAndSelect) {
  if (GetParam() == TEST_INCOGNITO_MEDIATOR || !IsPinnedTabsEnabled()) {
    // Test only available in non-incognito when pinned tabs are enabled.
    return;
  }
  WebStateList* web_state_list = browser_->GetWebStateList();
  web::WebStateID identifier_1 =
      web_state_list->GetWebStateAt(1)->GetUniqueIdentifier();
  web::WebStateID identifier_2 =
      web_state_list->GetWebStateAt(2)->GetUniqueIdentifier();
  [mediator_ setPinState:YES forItemWithID:identifier_2];
  // The pinned web state moved to the first position, moving the others.
  ASSERT_EQ(2, browser_->GetWebStateList()->active_index());
  ASSERT_EQ(identifier_1, consumer_.selectedItem.tabSwitcherItem.identifier);

  [mediator_ searchItemsWithText:@"hello"];

  // Only one result should be found.
  EXPECT_TRUE(WaitForConsumerUpdates(1UL));
  EXPECT_EQ(identifier_2, consumer_.items[0]);

  // Select the search one with pinnedState::kAny
  [mediator_ selectItemWithID:identifier_2
                  pinnedState:WebStateSearchCriteria::PinnedState::kAny
       isFirstActionOnTabGrid:NO];

  EXPECT_EQ(0, browser_->GetWebStateList()->active_index());
  EXPECT_EQ(identifier_2, consumer_.selectedItem.tabSwitcherItem.identifier);
}

// Tests that when `-resetToAllItems:` is called, the consumer gets all the
// items from items in WebStateList and correct item selected.
TEST_P(BaseGridMediatorTest, resetToAllItems) {
  ASSERT_EQ(3, browser_->GetWebStateList()->count());
  ASSERT_EQ(3UL, consumer_.items.size());

  [mediator_ searchItemsWithText:@"hello"];
  // Only 1 result is in the consumer after the search is done.
  ASSERT_TRUE(WaitForConsumerUpdates(1UL));

  [mediator_ resetToAllItems];
  // consumer should revert back to have the items from the webstate list.
  ASSERT_TRUE(WaitForConsumerUpdates(3UL));
  // Active index should not change.
  EXPECT_EQ(original_selected_identifier_,
            consumer_.selectedItem.tabSwitcherItem.identifier);

  // The order of the items on the consumer be the exact same order as the in
  // WebStateList.
  for (int i = 0; i < 3; i++) {
    web::WebState* web_state = browser_->GetWebStateList()->GetWebStateAt(i);
    ASSERT_TRUE(web_state);
    web::WebStateID identifier = web_state->GetUniqueIdentifier();
    EXPECT_EQ(identifier, consumer_.items[i]);
  }
}

TEST_P(BaseGridMediatorWithPriceDropIndicatorsTest,
       TestSelectItemWithNoPriceDrop) {
  web::WebState* web_state_to_select =
      browser_->GetWebStateList()->GetWebStateAt(2);
  // No need to set a null price drop - it will be null by default.
  [mediator_ selectItemWithID:web_state_to_select->GetUniqueIdentifier()
                  pinnedState:WebStateSearchCriteria::PinnedState::kNonPinned
       isFirstActionOnTabGrid:NO];

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, /*run_message_loop=*/true,
      ^bool {
        return 1 == user_action_tester_.GetActionCount(
                        kHasNoPriceDropUserAction) &&
               0 == user_action_tester_.GetActionCount(kHasPriceDropUserAction);
      }));
}

TEST_P(BaseGridMediatorWithPriceDropIndicatorsTest,
       TestSelectItemWithPriceDrop) {
  web::WebState* web_state_to_select =
      browser_->GetWebStateList()->GetWebStateAt(2);
  // Add a fake price drop.
  SetFakePriceDrop(web_state_to_select);
  [mediator_ selectItemWithID:web_state_to_select->GetUniqueIdentifier()
                  pinnedState:WebStateSearchCriteria::PinnedState::kNonPinned
       isFirstActionOnTabGrid:NO];
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^bool {
        return 1 == user_action_tester_.GetActionCount(
                        kHasPriceDropUserAction) &&
               0 == user_action_tester_.GetActionCount(
                        kHasNoPriceDropUserAction);
      }));
}

// Ensures that when there is web states in normal mode, the toolbar
// configuration is correct.
TEST_P(BaseGridMediatorTest, TestToolbarsNormalModeWithWebstates) {
  EXPECT_EQ(3UL, consumer_.items.size());
  // Force the toolbar configuration by setting the view as currently selected.
  [mediator_ currentlySelectedGrid:YES];
  EXPECT_TRUE(fake_toolbars_mediator_.configuration.closeAllButton);
  EXPECT_TRUE(fake_toolbars_mediator_.configuration.exitTabGridButton);
  EXPECT_TRUE(fake_toolbars_mediator_.configuration.newTabButton);
  EXPECT_TRUE(fake_toolbars_mediator_.configuration.searchButton);
  EXPECT_TRUE(fake_toolbars_mediator_.configuration.selectTabsButton);

  EXPECT_FALSE(fake_toolbars_mediator_.configuration.deselectAllButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.selectAllButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.addToButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.closeSelectedTabsButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.shareButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.cancelSearchButton);
}

// Ensures that selection button are correctly enabled when pushing select tab
// button.
TEST_P(BaseGridMediatorTest, TestToolbarsSelectionModeWithoutSelection) {
  EXPECT_EQ(3UL, consumer_.items.size());
  [mediator_ selectTabsButtonTapped:nil];

  EXPECT_TRUE(fake_toolbars_mediator_.configuration.selectAllButton);
  EXPECT_EQ(0u, fake_toolbars_mediator_.configuration.selectedItemsCount);

  EXPECT_FALSE(fake_toolbars_mediator_.configuration.closeAllButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.exitTabGridButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.newTabButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.searchButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.selectTabsButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.deselectAllButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.addToButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.closeSelectedTabsButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.shareButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.cancelSearchButton);
}

// Ensures that selection button are correctly enabled when pushing select tab
// button and the user selected one tab.
TEST_P(BaseGridMediatorTest, TestToolbarsSelectionModeWithSelection) {
  EXPECT_EQ(3UL, consumer_.items.size());
  [mediator_ selectTabsButtonTapped:nil];

  // Simulate a user who tapped on a tab.
  [mediator_ userTappedOnItemID:[GridItemIdentifier
                                    tabIdentifier:browser_->GetWebStateList()
                                                      ->GetWebStateAt(1)]];

  EXPECT_TRUE(fake_toolbars_mediator_.configuration.selectAllButton);
  EXPECT_EQ(1u, fake_toolbars_mediator_.configuration.selectedItemsCount);
  EXPECT_TRUE(fake_toolbars_mediator_.configuration.closeSelectedTabsButton);
  EXPECT_TRUE(fake_toolbars_mediator_.configuration.shareButton);
  EXPECT_TRUE(fake_toolbars_mediator_.configuration.addToButton);

  EXPECT_FALSE(fake_toolbars_mediator_.configuration.closeAllButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.exitTabGridButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.newTabButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.searchButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.selectTabsButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.deselectAllButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.cancelSearchButton);
}

// Test that the Exit Tab Grid button is disabled when in search mode.
TEST_P(BaseGridMediatorTest, TestToolbarsSearchModeWithWebstates) {
  EXPECT_EQ(3UL, consumer_.items.size());
  [mediator_ searchButtonTapped:nil];

  EXPECT_FALSE(fake_toolbars_mediator_.configuration.exitTabGridButton);
}

// Tests that no updates to the toolbars happen when the mediator is not
// selected.
TEST_P(BaseGridMediatorTest, NoToolbarUpdateNotSelected) {
  EXPECT_EQ(3UL, consumer_.items.size());
  [mediator_ selectTabsButtonTapped:nil];

  EXPECT_TRUE(fake_toolbars_mediator_.configuration.selectAllButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.closeSelectedTabsButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.shareButton);

  [mediator_ currentlySelectedGrid:NO];

  // Simulate a user who tapped on a tab.
  [mediator_ userTappedOnItemID:[GridItemIdentifier
                                    tabIdentifier:browser_->GetWebStateList()
                                                      ->GetWebStateAt(1)]];

  // No update on the configuration as the mediator is no longer selected.
  EXPECT_TRUE(fake_toolbars_mediator_.configuration.selectAllButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.closeSelectedTabsButton);
  EXPECT_FALSE(fake_toolbars_mediator_.configuration.shareButton);
}

// Tests selecting a NTP with no existing groups. The option to add to a group
// should be presented, the others would be disabled.
TEST_P(BaseGridMediatorTest, NTPSelectedWithoutGroup) {
  ASSERT_EQ(3UL, consumer_.items.size());
  browser_->GetWebStateList()->InsertWebState(
      CreateFakeWebStateWithURL(GURL("about:newtab")));
  ASSERT_EQ(4UL, consumer_.items.size());

  [mediator_ selectTabsButtonTapped:nil];

  // Simulate a user who tapped on the NTP.
  [mediator_ userTappedOnItemID:[GridItemIdentifier
                                    tabIdentifier:browser_->GetWebStateList()
                                                      ->GetWebStateAt(3)]];

  TabGridToolbarsConfiguration* configuration =
      fake_toolbars_mediator_.configuration;
  EXPECT_TRUE(configuration.selectAllButton);
  EXPECT_EQ(1u, configuration.selectedItemsCount);
  EXPECT_TRUE(configuration.closeSelectedTabsButton);
  EXPECT_TRUE(configuration.addToButton);

  EXPECT_FALSE(configuration.shareButton);
  EXPECT_FALSE(configuration.closeAllButton);
  EXPECT_FALSE(configuration.newTabButton);
  EXPECT_FALSE(configuration.searchButton);
  EXPECT_FALSE(configuration.selectTabsButton);
  EXPECT_FALSE(configuration.deselectAllButton);
  EXPECT_FALSE(configuration.cancelSearchButton);

  ASSERT_EQ(3u, configuration.addToButtonMenu.children.count);
  // Add to bookmark/reading list are disabled as it is a NTP.
  UIMenuElement* addToBookmark = configuration.addToButtonMenu.children[1];
  EXPECT_EQ(UIMenuElementAttributesDisabled,
            base::apple::ObjCCast<UIAction>(addToBookmark).attributes);
  UIMenuElement* addToReadingList = configuration.addToButtonMenu.children[1];
  EXPECT_EQ(UIMenuElementAttributesDisabled,
            base::apple::ObjCCast<UIAction>(addToReadingList).attributes);

  // Even if there is a single option, it is displayed as an inlined menu.
  UIMenuElement* addToGroupElement = configuration.addToButtonMenu.children[0];
  ASSERT_TRUE([addToGroupElement isKindOfClass:UIMenu.class]);

  UIMenu* addToGroupMenu = base::apple::ObjCCast<UIMenu>(addToGroupElement);
  ASSERT_EQ(1u, addToGroupMenu.children.count);

  UIMenuElement* addToGroup = addToGroupMenu.children[0];
  EXPECT_TRUE([addToGroup isKindOfClass:UIAction.class]);

  EXPECT_NSEQ(l10n_util::GetPluralNSStringF(
                  IDS_IOS_CONTENT_CONTEXT_ADDTABTONEWTABGROUP, 1),
              addToGroup.title);
}

// Tests selecting a tab with one existing group.
TEST_P(BaseGridMediatorTest, SelectedTabWithGroup) {
  EXPECT_EQ(3UL, consumer_.items.size());

  [mediator_ selectTabsButtonTapped:nil];
  browser_->GetWebStateList()->CreateGroup(
      {1},
      tab_groups::TabGroupVisualData(u"My group",
                                     tab_groups::TabGroupColorId::kBlue),
      TabGroupId::GenerateNew());

  // Simulate a user who tapped on a tab.
  [mediator_ userTappedOnItemID:[GridItemIdentifier
                                    tabIdentifier:browser_->GetWebStateList()
                                                      ->GetWebStateAt(2)]];

  TabGridToolbarsConfiguration* configuration =
      fake_toolbars_mediator_.configuration;
  EXPECT_TRUE(configuration.selectAllButton);
  EXPECT_EQ(1u, configuration.selectedItemsCount);
  EXPECT_TRUE(configuration.closeSelectedTabsButton);
  EXPECT_TRUE(configuration.addToButton);
  EXPECT_TRUE(configuration.shareButton);

  EXPECT_FALSE(configuration.closeAllButton);
  EXPECT_FALSE(configuration.newTabButton);
  EXPECT_FALSE(configuration.searchButton);
  EXPECT_FALSE(configuration.selectTabsButton);
  EXPECT_FALSE(configuration.deselectAllButton);
  EXPECT_FALSE(configuration.cancelSearchButton);

  ASSERT_EQ(3u, configuration.addToButtonMenu.children.count);
  // Even if there is a single option, it is displayed as an inlined menu.
  UIMenuElement* addToGroupElement = configuration.addToButtonMenu.children[0];
  ASSERT_TRUE([addToGroupElement isKindOfClass:UIMenu.class]);

  UIMenu* addToGroupMenu = base::apple::ObjCCast<UIMenu>(addToGroupElement);
  ASSERT_EQ(1u, addToGroupMenu.children.count);

  UIMenuElement* addToGroupSubmenuElement = addToGroupMenu.children[0];
  ASSERT_TRUE([addToGroupSubmenuElement isKindOfClass:UIMenu.class]);
  UIMenu* addToGroupSubmenu =
      base::apple::ObjCCast<UIMenu>(addToGroupSubmenuElement);
  EXPECT_NSEQ(l10n_util::GetPluralNSStringF(
                  IDS_IOS_CONTENT_CONTEXT_ADDTABTOTABGROUP, 1),
              addToGroupSubmenu.title);
  ASSERT_EQ(2u, addToGroupSubmenu.children.count);

  UIMenuElement* addToGroup = addToGroupSubmenu.children[0];
  EXPECT_TRUE([addToGroup isKindOfClass:UIAction.class]);
  EXPECT_NSEQ(l10n_util::GetNSString(
                  IDS_IOS_CONTENT_CONTEXT_ADDTABTONEWTABGROUP_SUBMENU),
              addToGroup.title);

  UIMenuElement* groupsElement = addToGroupSubmenu.children[1];
  ASSERT_TRUE([groupsElement isKindOfClass:UIMenu.class]);
  UIMenu* groups = base::apple::ObjCCast<UIMenu>(groupsElement);
  EXPECT_EQ(1u, groups.children.count);
  EXPECT_NSEQ(@"My group", groups.children[0].title);
}

// Tests that closing all tabs then adding a tab to the WebStateList removes the
// undo.
TEST_P(BaseGridMediatorTest, CloseAllThenAddWebState) {
  EXPECT_EQ(3UL, consumer_.items.size());
  [mediator_ closeAllButtonTapped:nil];
  // Simulate closing all items. This is needed because the Overflow Menu
  // presents a confirmation dialog instead of immediately closing all items
  [mediator_ closeAllItems];

  TabGridToolbarsConfiguration* configuration =
      fake_toolbars_mediator_.configuration;
  EXPECT_TRUE(configuration.newTabButton);
  if (GetParam() == TEST_INCOGNITO_MEDIATOR) {
    EXPECT_FALSE(configuration.searchButton);
    EXPECT_TRUE(configuration.searchButtonHidden);
  } else {
    EXPECT_TRUE(configuration.searchButton);
    EXPECT_FALSE(configuration.searchButtonHidden);
  }

  EXPECT_FALSE(configuration.selectAllButton);
  EXPECT_FALSE(configuration.exitTabGridButton);
  EXPECT_EQ(0u, configuration.selectedItemsCount);
  EXPECT_FALSE(configuration.closeSelectedTabsButton);
  EXPECT_FALSE(configuration.addToButton);
  EXPECT_FALSE(configuration.shareButton);
  EXPECT_FALSE(configuration.closeAllButton);
  EXPECT_FALSE(configuration.selectTabsButton);
  EXPECT_FALSE(configuration.deselectAllButton);
  EXPECT_FALSE(configuration.cancelSearchButton);

  // Insert a WebState, the undo should be gone.
  std::unique_ptr<web::FakeWebState> web_state =
      CreateFakeWebStateWithURL(GURL("http://google.com"));
  browser_->GetWebStateList()->InsertWebState(std::move(web_state));

  configuration = fake_toolbars_mediator_.configuration;
  EXPECT_TRUE(configuration.closeAllButton);
  EXPECT_TRUE(configuration.exitTabGridButton);
  EXPECT_TRUE(configuration.newTabButton);
  EXPECT_TRUE(configuration.searchButton);
  EXPECT_FALSE(configuration.searchButtonHidden);
  EXPECT_TRUE(configuration.selectTabsButton);

  EXPECT_FALSE(configuration.deselectAllButton);
  EXPECT_FALSE(configuration.selectAllButton);
  EXPECT_FALSE(configuration.addToButton);
  EXPECT_FALSE(configuration.closeSelectedTabsButton);
  EXPECT_FALSE(configuration.shareButton);
  EXPECT_FALSE(configuration.cancelSearchButton);
}

// Tests selecting a tab and a group with one existing group.
TEST_P(BaseGridMediatorTest, SelectedTabAndGroupWithGroup) {
  EXPECT_EQ(3UL, consumer_.items.size());

  [mediator_ selectTabsButtonTapped:nil];
  browser_->GetWebStateList()->CreateGroup(
      {1},
      tab_groups::TabGroupVisualData(u"My group",
                                     tab_groups::TabGroupColorId::kBlue),
      TabGroupId::GenerateNew());

  // Simulate a user who tapped on a tab and on the group.
  [mediator_ userTappedOnItemID:[GridItemIdentifier
                                    tabIdentifier:browser_->GetWebStateList()
                                                      ->GetWebStateAt(2)]];
  [mediator_ userTappedOnItemID:[GridItemIdentifier
                                    tabIdentifier:browser_->GetWebStateList()
                                                      ->GetWebStateAt(1)]];

  TabGridToolbarsConfiguration* configuration =
      fake_toolbars_mediator_.configuration;
  EXPECT_TRUE(configuration.selectAllButton);
  EXPECT_EQ(2u, configuration.selectedItemsCount);
  EXPECT_TRUE(configuration.closeSelectedTabsButton);
  EXPECT_TRUE(configuration.addToButton);
  EXPECT_TRUE(configuration.shareButton);

  EXPECT_FALSE(configuration.closeAllButton);
  EXPECT_FALSE(configuration.newTabButton);
  EXPECT_FALSE(configuration.searchButton);
  EXPECT_TRUE(configuration.searchButtonHidden);
  EXPECT_FALSE(configuration.selectTabsButton);
  EXPECT_FALSE(configuration.deselectAllButton);
  EXPECT_FALSE(configuration.cancelSearchButton);

  ASSERT_EQ(3u, configuration.addToButtonMenu.children.count);
  // Even if there is a single option, it is displayed as an inlined menu.
  UIMenuElement* addToGroupElement = configuration.addToButtonMenu.children[0];
  ASSERT_TRUE([addToGroupElement isKindOfClass:UIMenu.class]);

  UIMenu* addToGroupMenu = base::apple::ObjCCast<UIMenu>(addToGroupElement);
  ASSERT_EQ(1u, addToGroupMenu.children.count);

  UIMenuElement* addToGroupSubmenuElement = addToGroupMenu.children[0];
  ASSERT_TRUE([addToGroupSubmenuElement isKindOfClass:UIMenu.class]);
  UIMenu* addToGroupSubmenu =
      base::apple::ObjCCast<UIMenu>(addToGroupSubmenuElement);
  EXPECT_NSEQ(l10n_util::GetPluralNSStringF(
                  IDS_IOS_CONTENT_CONTEXT_ADDTABTOTABGROUP, 2),
              addToGroupSubmenu.title);
  ASSERT_EQ(2u, addToGroupSubmenu.children.count);

  UIMenuElement* addToGroup = addToGroupSubmenu.children[0];
  EXPECT_TRUE([addToGroup isKindOfClass:UIAction.class]);
  EXPECT_NSEQ(l10n_util::GetNSString(
                  IDS_IOS_CONTENT_CONTEXT_ADDTABTONEWTABGROUP_SUBMENU),
              addToGroup.title);

  UIMenuElement* groupsElement = addToGroupSubmenu.children[1];
  ASSERT_TRUE([groupsElement isKindOfClass:UIMenu.class]);
  UIMenu* groups = base::apple::ObjCCast<UIMenu>(groupsElement);
  EXPECT_EQ(1u, groups.children.count);
  EXPECT_NSEQ(@"My group", groups.children[0].title);
}

// Tests that `didConfirmTabGroupActionWithSearchItem:` removes the item from
// the consumer only in search mode.
TEST_P(BaseGridMediatorTest, DidPerformActionOnTabGroupSearchItem) {
  WebStateList* other_web_state_list = other_browser_->GetWebStateList();
  WebStateListBuilderFromDescription builder(other_web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription(
      "| [ 0 a ]", other_browser_->GetProfile()));
  const TabGroup* group = builder.GetTabGroupForIdentifier('0');
  GridItemIdentifier* item = [GridItemIdentifier groupIdentifier:group];

  // Track `removeItemWithIdentifier:selectedItemIdentifier:` calls by setting
  // a sentinel selected item on `consumer_`.
  GridItemIdentifier* sentinel =
      [GridItemIdentifier inactiveTabsButtonIdentifier];
  consumer_.selectedItem = sentinel;

  // Outside search mode, `removeItemWithIdentifier:selectedItemIdentifier:` is
  // not called.
  mode_holder_.mode = TabGridMode::kNormal;
  [mediator_ didConfirmTabGroupActionWithSearchItem:item];
  EXPECT_EQ(sentinel, consumer_.selectedItem);

  // In search mode with a `nil` item, removal is not called.
  mode_holder_.mode = TabGridMode::kSearch;
  [mediator_ didConfirmTabGroupActionWithSearchItem:nil];
  EXPECT_EQ(sentinel, consumer_.selectedItem);

  // In search mode with a non-nil item, `removeItemWithIdentifier:` is called
  // with `selectedItemIdentifier:nil`, clearing `consumer_.selectedItem`.
  [mediator_ didConfirmTabGroupActionWithSearchItem:item];
  EXPECT_EQ(nil, consumer_.selectedItem);
}

// Tests that closing the last tab of a selected group clears the selection.
TEST_P(BaseGridMediatorTest, CloseSelectedGroup) {
  TabGroupId tab_group_id = TabGroupId::GenerateNew();
  WebStateList* web_state_list = browser_->GetWebStateList();
  const TabGroup* group = web_state_list->CreateGroup({1}, {}, tab_group_id);
  mode_holder_.mode = TabGridMode::kSelection;
  [mediator_ addToSelectionItemID:[GridItemIdentifier groupIdentifier:group]];
  EXPECT_EQ(1UL, [mediator_ allSelectedDragItems].count);

  std::optional<SavedTabGroup> saved_group =
      tab_group_sync_service_->GetGroup(tab_group_id);
  ASSERT_TRUE(saved_group.has_value());

  [mediator_ closeItemsWithTabIDs:{} groupIDs:{tab_group_id} tabCount:1];

  std::optional<SavedTabGroup> updated_group =
      tab_group_sync_service_->GetGroup(saved_group->saved_guid());
  ASSERT_TRUE(updated_group.has_value());
  EXPECT_EQ(std::nullopt, updated_group->local_group_id());

  EXPECT_EQ(0UL, [mediator_ allSelectedDragItems].count);
}

// Tests that closing a group locally removes the mapping from the sync service.
TEST_P(BaseGridMediatorTest, CloseGroupLocally) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  TabGroupId tab_group_id = TabGroupId::GenerateNew();
  web_state_list->CreateGroup({1}, {}, tab_group_id);
  const TabGroup* group = web_state_list->GetGroupOfWebStateAt(1);
  EXPECT_EQ(1u, web_state_list->GetGroups().size());

  std::optional<SavedTabGroup> saved_group =
      tab_group_sync_service_->GetGroup(tab_group_id);
  ASSERT_TRUE(saved_group.has_value());

  [mediator_
      closeItemWithIdentifier:[GridItemIdentifier groupIdentifier:group]];
  EXPECT_EQ(0u, web_state_list->GetGroups().size());

  std::optional<SavedTabGroup> updated_group =
      tab_group_sync_service_->GetGroup(saved_group->saved_guid());
  ASSERT_TRUE(updated_group.has_value());
  EXPECT_EQ(std::nullopt, updated_group->local_group_id());
}

// Tests that closing a group locally from another browser (e.g from Search)
// correctly closes the group and removes the mapping from the sync service.
TEST_P(BaseGridMediatorTest, CloseGroupFromAnotherBrowser) {
  mode_holder_.mode = TabGridMode::kSearch;

  WebStateList* other_web_state_list = other_browser_->GetWebStateList();
  WebStateListBuilderFromDescription builder(other_web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription(
      "| a b c d e f g", other_browser_->GetProfile()));

  TabGroupId tab_group_id = TabGroupId::GenerateNew();
  const TabGroup* group =
      other_web_state_list->CreateGroup({1}, {}, tab_group_id);
  EXPECT_EQ(1u, other_web_state_list->GetGroups().size());

  std::optional<SavedTabGroup> saved_group =
      tab_group_sync_service_->GetGroup(tab_group_id);
  ASSERT_TRUE(saved_group.has_value());

  [mediator_
      closeItemWithIdentifier:[GridItemIdentifier groupIdentifier:group]];
  EXPECT_EQ(0u, other_web_state_list->GetGroups().size());

  std::optional<SavedTabGroup> updated_group =
      tab_group_sync_service_->GetGroup(saved_group->saved_guid());
  ASSERT_TRUE(updated_group.has_value());
  EXPECT_EQ(std::nullopt, updated_group->local_group_id());
}

// Tests that closing multiple selected items doesn't delete saved groups.
TEST_P(BaseGridMediatorTest, CloseSelectedTabsAndGroups) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);
  WebStateListBuilderFromDescription builder(web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription(
      "| a b c [ 1 d e ] [ 2 f g ] h", browser_->GetProfile()));

  const TabGroup* group_1 = builder.GetTabGroupForIdentifier('1');
  const TabGroup* group_2 = builder.GetTabGroupForIdentifier('2');
  TabGroupId tab_group_id_1 = group_1->tab_group_id();
  TabGroupId tab_group_id_2 = group_2->tab_group_id();
  web::WebState* web_state_a = builder.GetWebStateForIdentifier('a');
  web::WebState* web_state_b = builder.GetWebStateForIdentifier('b');

  std::optional<SavedTabGroup> saved_group_1 =
      tab_group_sync_service_->GetGroup(tab_group_id_1);
  ASSERT_TRUE(saved_group_1.has_value());
  std::optional<SavedTabGroup> saved_group_2 =
      tab_group_sync_service_->GetGroup(tab_group_id_2);
  ASSERT_TRUE(saved_group_2.has_value());

  mode_holder_.mode = TabGridMode::kSelection;
  [mediator_
      addToSelectionItemID:[GridItemIdentifier tabIdentifier:web_state_a]];
  [mediator_
      addToSelectionItemID:[GridItemIdentifier tabIdentifier:web_state_b]];
  [mediator_ addToSelectionItemID:[GridItemIdentifier groupIdentifier:group_1]];
  [mediator_ addToSelectionItemID:[GridItemIdentifier groupIdentifier:group_2]];

  // 2 tabs, 2 tab groups.
  EXPECT_EQ(4UL, [mediator_ allSelectedDragItems].count);

  [mediator_ closeItemsWithTabIDs:{web_state_a->GetUniqueIdentifier(),
                                   web_state_b->GetUniqueIdentifier()}
                         groupIDs:{tab_group_id_1, tab_group_id_2}
                         tabCount:6];

  std::optional<SavedTabGroup> updated_group_1 =
      tab_group_sync_service_->GetGroup(saved_group_1->saved_guid());
  ASSERT_TRUE(updated_group_1.has_value());
  EXPECT_EQ(std::nullopt, updated_group_1->local_group_id());
  std::optional<SavedTabGroup> updated_group_2 =
      tab_group_sync_service_->GetGroup(saved_group_2->saved_guid());
  ASSERT_TRUE(updated_group_2.has_value());
  EXPECT_EQ(std::nullopt, updated_group_2->local_group_id());

  ASSERT_EQ("| c h", builder.GetWebStateListDescription());
  EXPECT_EQ(0UL, [mediator_ allSelectedDragItems].count);
}

// Tests that closing the last tab of a selected group in a batch operation
// clears the selection.
TEST_P(BaseGridMediatorTest, CloseSelectedGroupInBatch) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  web_state_list->CreateGroup({1}, {}, TabGroupId::GenerateNew());
  const TabGroup* group = web_state_list->GetGroupOfWebStateAt(1);
  mode_holder_.mode = TabGridMode::kSelection;
  [mediator_ addToSelectionItemID:[GridItemIdentifier groupIdentifier:group]];
  EXPECT_EQ(1UL, [mediator_ allSelectedDragItems].count);

  {
    WebStateList::ScopedBatchOperation lock =
        browser_->GetWebStateList()->StartBatchOperation();
    browser_->GetWebStateList()->CloseWebStateAt(
        1, WebStateList::ClosingReason::kUserAction);
  }

  EXPECT_EQ(0UL, [mediator_ allSelectedDragItems].count);
}

// Tests that moving the selected tab from one group to another correctly
// updates the selected element of the Grid, whether the tab itself is moving in
// the web state list or not.
TEST_P(BaseGridMediatorTest, SelectionAfterChangingGroup) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);
  WebStateListBuilderFromDescription builder(web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| [ 1 a* b ] [ 2 c ]",
                                                       browser_->GetProfile()));
  const TabGroup* group1 = builder.GetTabGroupForIdentifier('1');
  const TabGroup* group2 = builder.GetTabGroupForIdentifier('2');

  ASSERT_EQ(group1, consumer_.selectedItem.tabGroupItem.tabGroup);

  // Check after a move.
  web_state_list->MoveToGroup({0}, group2);
  ASSERT_EQ("| [ 1 b ] [ 2 c a* ]", builder.GetWebStateListDescription());
  EXPECT_EQ(group2, consumer_.selectedItem.tabGroupItem.tabGroup);

  // Check after a status-only change.
  web_state_list->ActivateWebStateAt(1);
  web_state_list->MoveToGroup({1}, group1);
  ASSERT_EQ("| [ 1 b c* ] [ 2 a ]", builder.GetWebStateListDescription());
  EXPECT_EQ(group1, consumer_.selectedItem.tabGroupItem.tabGroup);
}

// Tests dropping a local tab (e.g. drag from same window) in the grid.
TEST_P(BaseGridMediatorTest, DropLocalTab) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);

  WebStateListBuilderFromDescription builder(web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| a* b c ",
                                                       browser_->GetProfile()));

  web::WebStateID web_state_id =
      web_state_list->GetWebStateAt(2)->GetUniqueIdentifier();

  id local_object = [[TabInfo alloc] initWithTabID:web_state_id
                                           profile:browser_->GetProfile()];
  NSItemProvider* item_provider = [[NSItemProvider alloc] init];
  UIDragItem* drag_item =
      [[UIDragItem alloc] initWithItemProvider:item_provider];
  drag_item.localObject = local_object;

  // Drop item.
  [mediator_ dropItem:drag_item toIndex:0 fromSameCollection:YES];

  EXPECT_EQ("| c a* b", builder.GetWebStateListDescription());
  ExpectThatDragItemOriginMetricLogged(DragItemOrigin::kSameCollection);
}

// Tests dropping a tabs from the tab group view in the grid.
TEST_P(BaseGridMediatorTest, DropLocalTabFromTabGroup) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);

  WebStateListBuilderFromDescription builder(web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| a* b c [ 0 d e f ] g",
                                                       browser_->GetProfile()));

  // Drop "D" (in a group) after "A".
  web::WebStateID web_state_id =
      web_state_list->GetWebStateAt(3)->GetUniqueIdentifier();
  id local_object = [[TabInfo alloc] initWithTabID:web_state_id
                                           profile:browser_->GetProfile()];
  NSItemProvider* item_provider = [[NSItemProvider alloc] init];
  UIDragItem* drag_item =
      [[UIDragItem alloc] initWithItemProvider:item_provider];
  drag_item.localObject = local_object;
  [mediator_ dropItem:drag_item toIndex:1 fromSameCollection:NO];
  EXPECT_EQ("| a* d b c [ 0 e f ] g", builder.GetWebStateListDescription());
  ExpectThatDragItemOriginMetricLogged(DragItemOrigin::kSameBrowser, 1);

  // Drop "E" (in a group) before "G".
  web_state_id = web_state_list->GetWebStateAt(4)->GetUniqueIdentifier();
  local_object = [[TabInfo alloc] initWithTabID:web_state_id
                                        profile:browser_->GetProfile()];
  item_provider = [[NSItemProvider alloc] init];
  drag_item = [[UIDragItem alloc] initWithItemProvider:item_provider];
  drag_item.localObject = local_object;
  [mediator_ dropItem:drag_item toIndex:5 fromSameCollection:NO];
  EXPECT_EQ("| a* d b c [ 0 f ] e g", builder.GetWebStateListDescription());
  ExpectThatDragItemOriginMetricLogged(DragItemOrigin::kSameBrowser, 2);
}

// Tests dropping a tab from another browser (e.g. drag from another window) in
// the grid.
TEST_P(BaseGridMediatorTest, DropCrossWindowTab) {
  auto other_browser = std::make_unique<TestBrowser>(
      profile_.get(), scene_state_,
      std::make_unique<BrowserWebStateListDelegate>(profile_.get()));
  SnapshotBrowserAgent::CreateForBrowser(other_browser.get());

  browser_list_->AddBrowser(other_browser.get());

  GURL url_to_load = GURL(kDraggedUrl);
  std::unique_ptr<web::FakeWebState> other_web_state =
      CreateFakeWebStateWithURL(url_to_load);
  web::WebStateID other_id = other_web_state->GetUniqueIdentifier();
  other_browser->GetWebStateList()->InsertWebState(std::move(other_web_state));

  WebStateList* web_state_list = browser_->GetWebStateList();
  CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);

  WebStateListBuilderFromDescription builder(web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| a* b c ",
                                                       browser_->GetProfile()));

  id local_object = [[TabInfo alloc] initWithTabID:other_id
                                           profile:browser_->GetProfile()];
  NSItemProvider* item_provider = [[NSItemProvider alloc] init];
  UIDragItem* drag_item =
      [[UIDragItem alloc] initWithItemProvider:item_provider];
  drag_item.localObject = local_object;

  // Drop item.
  [mediator_ dropItem:drag_item toIndex:1 fromSameCollection:NO];

  EXPECT_EQ(4, web_state_list->count());
  EXPECT_EQ(0, other_browser->GetWebStateList()->count());
  EXPECT_EQ(url_to_load, web_state_list->GetWebStateAt(1)->GetVisibleURL());
  ExpectThatDragItemOriginMetricLogged(DragItemOrigin::kOtherBrowser);
}

// Tests dropping a local Tab Group (i.e. from the same window).
TEST_P(BaseGridMediatorTest, DropLocalTabGroup) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);

  WebStateListBuilderFromDescription builder(web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription(
      "| [ 1 a* b ] c [ 2 d e ]", browser_->GetProfile()));

  const TabGroup* tab_group = web_state_list->GetGroupOfWebStateAt(4);

  id local_object = [[TabGroupInfo alloc] initWithTabGroup:tab_group
                                                   profile:profile_.get()];
  NSItemProvider* item_provider = [[NSItemProvider alloc] init];
  UIDragItem* drag_item =
      [[UIDragItem alloc] initWithItemProvider:item_provider];
  drag_item.localObject = local_object;

  // Drop item.
  [mediator_ dropItem:drag_item toIndex:1 fromSameCollection:YES];

  EXPECT_EQ("| [ 1 a* b ] [ 2 d e ] c", builder.GetWebStateListDescription());
  ExpectThatDragItemOriginMetricLogged(DragItemOrigin::kSameCollection);
}

// Tests dropping a Tab Group from another browser (i.e. from the same window).
TEST_P(BaseGridMediatorTest, DropCrossBrowserTabGroup) {
  // Prepare the web state list in which the group will be dropped.
  WebStateList* web_state_list = browser_->GetWebStateList();
  CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);

  WebStateListBuilderFromDescription builder(web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription(
      "| [ 1 a* b ] c [ 2 d e ]", browser_->GetProfile()));

  // Prepare the other web state list, from which the group will be dragged.
  auto other_browser = std::make_unique<TestBrowser>(
      profile_.get(), scene_state_,
      std::make_unique<BrowserWebStateListDelegate>(profile_.get()));
  SnapshotBrowserAgent::CreateForBrowser(other_browser.get());

  browser_list_->AddBrowser(other_browser.get());

  GURL url_to_load = GURL(kDraggedUrl);
  other_browser->GetWebStateList()->InsertWebState(
      CreateFakeWebStateWithURL(url_to_load));
  other_browser->GetWebStateList()->CreateGroup({0}, {},
                                                TabGroupId::GenerateNew());

  const TabGroup* other_tab_group =
      other_browser->GetWebStateList()->GetGroupOfWebStateAt(0);
  tab_groups::TabGroupId tab_group_id = other_tab_group->tab_group_id();

  id local_object = [[TabGroupInfo alloc] initWithTabGroup:other_tab_group
                                                   profile:profile_.get()];
  NSItemProvider* item_provider = [[NSItemProvider alloc] init];
  UIDragItem* drag_item =
      [[UIDragItem alloc] initWithItemProvider:item_provider];
  drag_item.localObject = local_object;

  // Drop item.
  [mediator_ dropItem:drag_item toIndex:2 fromSameCollection:NO];

  EXPECT_EQ(nullptr, web_state_list->GetGroupOfWebStateAt(2));
  EXPECT_EQ(tab_group_id,
            web_state_list->GetGroupOfWebStateAt(3)->tab_group_id());
  ExpectThatDragItemOriginMetricLogged(DragItemOrigin::kOtherBrowser);
}

// Tests dropping an internal URL (e.g. drag from omnibox) in the grid.
TEST_P(BaseGridMediatorTest, DropInternalURL) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);
  WebStateListBuilderFromDescription builder(web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| a* b c ",
                                                       browser_->GetProfile()));

  GURL url_to_load = GURL(kDraggedUrl);
  id local_object = [[URLInfo alloc] initWithURL:url_to_load title:@"My title"];
  NSItemProvider* item_provider = [[NSItemProvider alloc] init];
  UIDragItem* drag_item =
      [[UIDragItem alloc] initWithItemProvider:item_provider];
  drag_item.localObject = local_object;

  // Drop item.
  [mediator_ dropItem:drag_item toIndex:1 fromSameCollection:YES];

  EXPECT_EQ(4, web_state_list->count());
  web::WebState* web_state = web_state_list->GetWebStateAt(1);
  EXPECT_EQ(url_to_load,
            web_state->GetNavigationManager()->GetPendingItem()->GetURL());
  ExpectThatDragItemOriginMetricLogged(DragItemOrigin::kOther);
}

// Tests dropping an external URL in the grid.
TEST_P(BaseGridMediatorTest, DropExternalURL) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);
  WebStateListBuilderFromDescription builder(web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| a* b c ",
                                                       browser_->GetProfile()));

  NSItemProvider* item_provider = [[NSItemProvider alloc]
      initWithContentsOfURL:[NSURL URLWithString:base::SysUTF8ToNSString(
                                                     kDraggedUrl)]];

  // Drop item.
  [mediator_ dropItemFromProvider:item_provider
                          toIndex:1
               placeholderContext:nil];

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::Seconds(1), ^bool(void) {
        return web_state_list->count() == 4;
      }));
  web::WebState* web_state = web_state_list->GetWebStateAt(1);
  EXPECT_EQ(GURL(kDraggedUrl),
            web_state->GetNavigationManager()->GetPendingItem()->GetURL());
  ExpectThatDragItemOriginMetricLogged(DragItemOrigin::kOther);
}

// Tests that dropping an external HTTP URL in the grid opens a new tab.
TEST_P(BaseGridMediatorTest, DropExternalHTTPURL) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);
  WebStateListBuilderFromDescription builder(web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| a* b c ",
                                                       browser_->GetProfile()));

  NSItemProvider* item_provider = [[NSItemProvider alloc]
      initWithObject:[NSURL URLWithString:@"http://example.com"]];
  FakeDropPlaceholderContext* placeholder_context =
      [[FakeDropPlaceholderContext alloc] init];

  [mediator_ dropItemFromProvider:item_provider
                          toIndex:1
               placeholderContext:placeholder_context];

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::Seconds(1), ^bool(void) {
        return placeholder_context.placeholderDeleted &&
               web_state_list->count() == 4;
      }));
  web::WebState* web_state = web_state_list->GetWebStateAt(1);
  ASSERT_TRUE(web_state->GetNavigationManager()->GetPendingItem());
  EXPECT_EQ(GURL("http://example.com"),
            web_state->GetNavigationManager()->GetPendingItem()->GetURL());
  ExpectThatDragItemOriginMetricLogged(DragItemOrigin::kOther);
}

// Tests that dropping external URLs with non-HTTP/HTTPS schemes is rejected
// and deletes the placeholder without opening a tab.
TEST_P(BaseGridMediatorTest, DropExternalDisallowedURLs) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);
  WebStateListBuilderFromDescription builder(web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| a* b c ",
                                                       browser_->GetProfile()));

  NSArray<NSString*>* disallowed_urls = @[
    @"javascript:alert(1)",
    @"chrome://settings",
    @"file:///etc/passwd",
    @"data:text/html,<h1>test</h1>",
  ];

  for (NSString* url_string in disallowed_urls) {
    NSItemProvider* item_provider = [[NSItemProvider alloc]
        initWithObject:[NSURL URLWithString:url_string]];
    ASSERT_TRUE([item_provider canLoadObjectOfClass:[NSURL class]]);
    ASSERT_TRUE(ItemProviderLoadsURL(item_provider))
        << base::SysNSStringToUTF8(url_string);

    FakeDropPlaceholderContext* placeholder_context =
        [[FakeDropPlaceholderContext alloc] init];
    [mediator_ dropItemFromProvider:item_provider
                            toIndex:1
                 placeholderContext:placeholder_context];

    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::Seconds(1),
        ^bool(void) {
          return placeholder_context.placeholderDeleted;
        }))
        << base::SysNSStringToUTF8(url_string);
    EXPECT_EQ(3, web_state_list->count())
        << base::SysNSStringToUTF8(url_string);
    histogram_tester_.ExpectTotalCount(kUmaGridViewDragOrigin, 0);
  }
}

// Tests that when loading a dropped `NSItemProvider` fails with an `NSError`,
// the placeholder is still deleted without opening a tab.
TEST_P(BaseGridMediatorTest, DropExternalProviderErrorDeletesPlaceholder) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  CloseAllWebStates(*web_state_list, WebStateList::ClosingReason::kDefault);
  WebStateListBuilderFromDescription builder(web_state_list);
  ASSERT_TRUE(builder.BuildWebStateListFromDescription("| a* b c ",
                                                       browser_->GetProfile()));

  NSItemProvider* item_provider = CreateFailingURLItemProvider();
  ASSERT_TRUE([item_provider canLoadObjectOfClass:[NSURL class]]);

  FakeDropPlaceholderContext* placeholder_context =
      [[FakeDropPlaceholderContext alloc] init];
  [mediator_ dropItemFromProvider:item_provider
                          toIndex:1
               placeholderContext:placeholder_context];

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::Seconds(1), ^bool(void) {
        return placeholder_context.placeholderDeleted;
      }));
  EXPECT_EQ(3, web_state_list->count());
  histogram_tester_.ExpectTotalCount(kUmaGridViewDragOrigin, 0);
}

// Tests that `fetchTabSnapshotAndFavicon:completion:` is calling `completion`
// twice.
TEST_P(BaseGridMediatorTest, FetchTabSnapshotAndFavicon) {
  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::FakeWebState* web_state = fake_web_state.get();
  WebStateTabSwitcherItem* item =
      [[WebStateTabSwitcherItem alloc] initWithWebState:web_state];

  // Expects the completion to be called twice.
  base::RunLoop run_loop;
  auto barrier = base::CallbackToBlock(
      base::IgnoreArgs<TabSwitcherItem*, TabSnapshotAndFavicon*>(
          base::BarrierClosure(2, run_loop.QuitClosure())));

  [mediator_ fetchTabSnapshotAndFavicon:item completion:barrier];
  run_loop.Run();
}

// Tests that the snapshot update is ignored during a batch operation is active
// and the feature is enabled.
TEST_P(BaseGridMediatorTest, SnapshotIgnoredBatchOperationGuardTest) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kGridMediatorSnapshotUpdateBatchGuard);

  web::WebState* web_state = browser_->GetWebStateList()->GetWebStateAt(0);
  SnapshotID snapshot_id = SnapshotID(web_state->GetUniqueIdentifier());

  SnapshotIDWrapper* wrapper =
      [[SnapshotIDWrapper alloc] initWithSnapshotID:snapshot_id];

  // When no batch operation is in progress, snapshot update should be
  // processed.
  NSUInteger initial_count = consumer_.replaceItemCount;
  [mediator_ didUpdateSnapshotStorageWithSnapshotID:wrapper];
  EXPECT_EQ(initial_count + 1, consumer_.replaceItemCount);

  // When a batch operation is in progress, snapshot update should be ignored.
  {
    WebStateList::ScopedBatchOperation lock =
        browser_->GetWebStateList()->StartBatchOperation();
    [mediator_ didUpdateSnapshotStorageWithSnapshotID:wrapper];
    EXPECT_EQ(initial_count + 1, consumer_.replaceItemCount);
  }

  // When the batch operation ends, snapshot update should be processed.
  [mediator_ didUpdateSnapshotStorageWithSnapshotID:wrapper];
  EXPECT_EQ(initial_count + 2, consumer_.replaceItemCount);
}

// Test that the consumer's `multipleScenesAvailable` state is initialized from
// `SceneState` and updated when `SceneState`'s availability changes.
TEST_P(BaseGridMediatorTest, MultipleScenesAvailable) {
  EXPECT_FALSE(consumer_.multipleScenesAvailable);

  scene_state_.multipleScenesAvailable = YES;
  EXPECT_TRUE(consumer_.multipleScenesAvailable);

  scene_state_.multipleScenesAvailable = NO;
  EXPECT_FALSE(consumer_.multipleScenesAvailable);
}

// Tests that `selectedEditingItems` is cleared when the browser is reset, and
// that holding a `SelectedGridItems` reference across `WebStateList`
// destruction does not crash or cause a dangling pointer when interacted with
// or deallocated.
TEST_P(BaseGridMediatorTest, SelectedEditingItemsOutlivesWebStateList) {
  ASSERT_NE(nil, mediator_.selectedEditingItems);
  mediator_.browser = nullptr;
  EXPECT_EQ(nil, mediator_.selectedEditingItems);

  SelectedGridItems* selected_items = nil;
  GridItemIdentifier* selected_tab_item = nil;
  GridItemIdentifier* selected_group_item = nil;
  GridItemIdentifier* unselected_tab_item = nil;
  web::WebStateID selected_tab_id;

  {
    auto scoped_browser = std::make_unique<TestBrowser>(
        profile_, nil, std::make_unique<BrowserWebStateListDelegate>(profile_));
    SnapshotBrowserAgent::CreateForBrowser(scoped_browser.get());
    SnapshotBrowserAgent::FromBrowser(scoped_browser.get())
        ->SetSessionID("ScopedIdentifier");
    WebStateList* web_state_list = scoped_browser->GetWebStateList();
    web_state_list->InsertWebState(
        CreateFakeWebStateWithURL(GURL("https://example.com/1")));
    web_state_list->InsertWebState(
        CreateFakeWebStateWithURL(GURL("https://example.com/2")));
    web_state_list->InsertWebState(
        CreateFakeWebStateWithURL(GURL("https://example.com/3")));
    const TabGroup* group = web_state_list->CreateGroup(
        {1},
        tab_groups::TabGroupVisualData(u"Group",
                                       tab_groups::TabGroupColorId::kBlue),
        TabGroupId::GenerateNew());

    mediator_.browser = scoped_browser.get();
    selected_items = mediator_.selectedEditingItems;
    ASSERT_NE(nil, selected_items);

    web::WebState* tab_0 = web_state_list->GetWebStateAt(0);
    selected_tab_id = tab_0->GetUniqueIdentifier();
    selected_tab_item = [GridItemIdentifier tabIdentifier:tab_0];
    selected_group_item = [GridItemIdentifier groupIdentifier:group];
    unselected_tab_item =
        [GridItemIdentifier tabIdentifier:web_state_list->GetWebStateAt(2)];

    [selected_items addItem:selected_tab_item];
    [selected_items addItem:selected_group_item];
    EXPECT_EQ(2u, selected_items.tabsCount);

    mediator_.browser = nullptr;
    EXPECT_EQ(nil, mediator_.selectedEditingItems);
  }

  // `scoped_browser` and its `WebStateList` are now destroyed while
  // `selected_items` is still alive. Interacting with `selected_items` should
  // gracefully handle the invalidated `WebStateList` weak pointer.
  EXPECT_EQ(std::set<web::WebStateID>{selected_tab_id},
            [selected_items allTabs]);
  EXPECT_EQ(0u, [selected_items selectedTabsURLs].count);

  [selected_items addItem:unselected_tab_item];
  EXPECT_FALSE([selected_items containItem:unselected_tab_item]);

  [selected_items removeItem:selected_group_item];
  [selected_items removeItem:selected_tab_item];
  EXPECT_FALSE([selected_items containItem:selected_tab_item]);

  selected_items = nil;
  mediator_.browser = browser_.get();
}

INSTANTIATE_TEST_SUITE_P(
    /* No InstantiationName */,
    BaseGridMediatorTest,
    ::testing::Values(GridMediatorType::TEST_REGULAR_MEDIATOR,
                      GridMediatorType::TEST_INCOGNITO_MEDIATOR));

INSTANTIATE_TEST_SUITE_P(
    /* No InstantiationName */,
    BaseGridMediatorWithPriceDropIndicatorsTest,
    ::testing::Values(GridMediatorType::TEST_REGULAR_MEDIATOR,
                      GridMediatorType::TEST_INCOGNITO_MEDIATOR));

#pragma mark - Actor actuation tests

// Test fixture for actor actuation observation and state in BaseGridMediator.
class BaseGridMediatorActorTest : public GridMediatorTestClass {
 public:
  void SetUp() override {
    GridMediatorTestClass::SetUp();
    WebStateList* web_state_list = browser_->GetWebStateList();
    for (int i = 0; i < web_state_list->count(); ++i) {
      ActorTabHelper::CreateForWebState(web_state_list->GetWebStateAt(i));
    }
    mode_holder_ = [[TabGridModeHolder alloc] initWithTabGridState:nil];
    share_kit_service_ = std::make_unique<TestShareKitService>(
        nullptr, nullptr, nullptr, tab_group_service_);
    mediator_ = [[RegularGridMediator alloc]
         initWithModeHolder:mode_holder_
        tabGroupSyncService:tab_group_sync_service_.get()
            shareKitService:share_kit_service_.get()
           messagingService:nil];
    mediator_.consumer = consumer_;
    mediator_.browser = browser_.get();
    mediator_.toolbarsMutator = fake_toolbars_mediator_;
    [mediator_ currentlySelectedGrid:YES];
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    GridMediatorTestClass::TearDown();
  }

 protected:
  // Sets the actor control state on `web_state`.
  void SetTabControlState(web::WebState* web_state,
                          actor::ActorControlState state) {
    ActorTabHelper* helper = ActorTabHelper::FromWebState(web_state);
    ASSERT_NE(nullptr, helper);
    helper->SetControlState(state);
  }

  std::unique_ptr<ShareKitService> share_kit_service_;
  RegularGridMediator* mediator_ = nil;
  TabGridModeHolder* mode_holder_ = nil;
};

// Tests that `isItemActuated:` reflects `ActorTabHelper` states across multiple
// simultaneous actuating tabs and ignores non-tab items.
TEST_F(BaseGridMediatorActorTest,
       IsItemActuatedForTabsAndMultipleActuatingTabs) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  web::WebState* web_state_0 = web_state_list->GetWebStateAt(0);
  web::WebState* web_state_1 = web_state_list->GetWebStateAt(1);
  web::WebState* web_state_2 = web_state_list->GetWebStateAt(2);
  GridItemIdentifier* item_0 = [GridItemIdentifier tabIdentifier:web_state_0];
  GridItemIdentifier* item_1 = [GridItemIdentifier tabIdentifier:web_state_1];
  GridItemIdentifier* item_2 = [GridItemIdentifier tabIdentifier:web_state_2];
  ASSERT_FALSE([mediator_ isItemActuated:item_0]);
  ASSERT_FALSE([mediator_ isItemActuated:item_1]);

  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      web_state_0, actor::ActorControlState::kActorControlled));
  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      web_state_1, actor::ActorControlState::kActorControlled));
  EXPECT_TRUE([mediator_ isItemActuated:item_0]);
  EXPECT_TRUE([mediator_ isItemActuated:item_1]);
  EXPECT_FALSE([mediator_ isItemActuated:item_2]);

  ASSERT_NO_FATAL_FAILURE(
      SetTabControlState(web_state_0, actor::ActorControlState::kInactive));
  EXPECT_FALSE([mediator_ isItemActuated:item_0]);
  EXPECT_TRUE([mediator_ isItemActuated:item_1]);

  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      web_state_1, actor::ActorControlState::kUserControlled));
  EXPECT_FALSE([mediator_ isItemActuated:item_1]);

  EXPECT_FALSE([mediator_
      isItemActuated:[GridItemIdentifier inactiveTabsButtonIdentifier]]);
  EXPECT_FALSE([mediator_
      isItemActuated:[GridItemIdentifier suggestedActionsIdentifier]]);
  EXPECT_FALSE([mediator_
      isItemActuated:[GridItemIdentifier activitySummaryIdentifier]]);
}

// Tests that `ActorTabHelper` control state changes trigger consumer
// `replaceItem:` updates when entering or leaving `kActorControlled`, while
// ignoring transitions between non-actuated states.
TEST_F(BaseGridMediatorActorTest, LiveObservationControlStateTransitions) {
  web::WebState* web_state = browser_->GetWebStateList()->GetWebStateAt(0);
  GridItemIdentifier* item = [GridItemIdentifier tabIdentifier:web_state];
  ASSERT_FALSE([mediator_ isItemActuated:item]);

  id mock_consumer = OCMPartialMock(consumer_);
  OCMExpect([mock_consumer replaceItem:item withReplacementItem:item])
      .andForwardToRealObject();
  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      web_state, actor::ActorControlState::kActorControlled));
  EXPECT_OCMOCK_VERIFY(mock_consumer);
  EXPECT_TRUE([mediator_ isItemActuated:item]);

  OCMExpect([mock_consumer replaceItem:item withReplacementItem:item])
      .andForwardToRealObject();
  ASSERT_NO_FATAL_FAILURE(
      SetTabControlState(web_state, actor::ActorControlState::kUserControlled));
  EXPECT_OCMOCK_VERIFY(mock_consumer);
  EXPECT_FALSE([mediator_ isItemActuated:item]);

  // Transitioning between non-actuated states (`kUserControlled` <->
  // `kInactive`) should not refresh the consumer.
  OCMReject([mock_consumer replaceItem:[OCMArg any]
                   withReplacementItem:[OCMArg any]]);
  ASSERT_NO_FATAL_FAILURE(
      SetTabControlState(web_state, actor::ActorControlState::kInactive));
  ASSERT_NO_FATAL_FAILURE(
      SetTabControlState(web_state, actor::ActorControlState::kUserControlled));
  EXPECT_OCMOCK_VERIFY(mock_consumer);
  [mock_consumer stopMocking];
}

// Tests that realizing an unrealized `WebState` subscribes to `ActorTabHelper`
// and refreshes the consumer if the tab is already controlled by an actor.
TEST_F(BaseGridMediatorActorTest,
       UnrealizedTabRealizationSubscribesAndRefreshesConsumer) {
  std::unique_ptr<web::FakeWebState> unrealized_tab =
      CreateFakeWebStateWithURL(GURL("https://unrealized.com"));
  web::FakeWebState* unrealized_tab_ptr = unrealized_tab.get();
  ActorTabHelper::CreateForWebState(unrealized_tab_ptr);
  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      unrealized_tab_ptr, actor::ActorControlState::kActorControlled));
  unrealized_tab_ptr->SetIsRealized(false);
  ASSERT_FALSE(unrealized_tab_ptr->IsRealized());

  browser_->GetWebStateList()->InsertWebState(
      std::move(unrealized_tab), WebStateList::InsertionParams::AtIndex(0));
  GridItemIdentifier* item =
      [GridItemIdentifier tabIdentifier:unrealized_tab_ptr];
  EXPECT_FALSE([mediator_ isItemActuated:item]);

  id mock_consumer = OCMPartialMock(consumer_);
  OCMExpect([mock_consumer replaceItem:item withReplacementItem:item])
      .andForwardToRealObject();
  unrealized_tab_ptr->ForceRealized();
  EXPECT_OCMOCK_VERIFY(mock_consumer);
  EXPECT_TRUE([mediator_ isItemActuated:item]);

  OCMExpect([mock_consumer replaceItem:item withReplacementItem:item])
      .andForwardToRealObject();
  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      unrealized_tab_ptr, actor::ActorControlState::kUserControlled));
  EXPECT_OCMOCK_VERIFY(mock_consumer);
  EXPECT_FALSE([mediator_ isItemActuated:item]);
  [mock_consumer stopMocking];
}

// Tests that `BaseGridMediator` re-subscribes to `ActorTabHelper` updates
// after a `WebStateList` batch operation completes.
TEST_F(BaseGridMediatorActorTest,
       BatchOperationResubscribesActorControlStateObservation) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  web::WebState* existing_tab = web_state_list->GetWebStateAt(0);

  std::unique_ptr<web::FakeWebState> batch_tab =
      CreateFakeWebStateWithURL(GURL("https://batch-tab.com"));
  web::FakeWebState* batch_tab_ptr = batch_tab.get();
  ActorTabHelper::CreateForWebState(batch_tab_ptr);

  {
    WebStateList::ScopedBatchOperation lock =
        web_state_list->StartBatchOperation();
    web_state_list->InsertWebState(std::move(batch_tab),
                                   WebStateList::InsertionParams::AtIndex(1));
  }

  GridItemIdentifier* existing_item =
      [GridItemIdentifier tabIdentifier:existing_tab];
  GridItemIdentifier* batch_item =
      [GridItemIdentifier tabIdentifier:batch_tab_ptr];
  ASSERT_FALSE([mediator_ isItemActuated:existing_item]);
  ASSERT_FALSE([mediator_ isItemActuated:batch_item]);

  id mock_consumer = OCMPartialMock(consumer_);
  OCMExpect([mock_consumer replaceItem:existing_item
                   withReplacementItem:existing_item])
      .andForwardToRealObject();
  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      existing_tab, actor::ActorControlState::kActorControlled));
  EXPECT_OCMOCK_VERIFY(mock_consumer);
  EXPECT_TRUE([mediator_ isItemActuated:existing_item]);

  OCMExpect([mock_consumer replaceItem:batch_item
                   withReplacementItem:batch_item])
      .andForwardToRealObject();
  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      batch_tab_ptr, actor::ActorControlState::kActorControlled));
  EXPECT_OCMOCK_VERIFY(mock_consumer);
  EXPECT_TRUE([mediator_ isItemActuated:batch_item]);
  [mock_consumer stopMocking];
}

// Tests that a collapsed tab group reflects actuation while any child tab is
// actuating, reconfigures on child transitions, and clears when all stop.
TEST_F(BaseGridMediatorActorTest, CollapsedTabGroupActuationAndObservation) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  web::WebState* web_state_0 = web_state_list->GetWebStateAt(0);
  web::WebState* web_state_1 = web_state_list->GetWebStateAt(1);
  const TabGroup* group = web_state_list->CreateGroup(
      {0, 1},
      tab_groups::TabGroupVisualData(u"Group",
                                     tab_groups::TabGroupColorId::kBlue),
      TabGroupId::GenerateNew());
  GridItemIdentifier* group_item = [GridItemIdentifier groupIdentifier:group];
  ASSERT_FALSE([mediator_ isItemActuated:group_item]);

  id mock_consumer = OCMPartialMock(consumer_);
  OCMExpect([mock_consumer replaceItem:group_item
                   withReplacementItem:group_item])
      .andForwardToRealObject();
  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      web_state_0, actor::ActorControlState::kActorControlled));
  EXPECT_OCMOCK_VERIFY(mock_consumer);
  EXPECT_TRUE([mediator_ isItemActuated:group_item]);

  OCMExpect([mock_consumer replaceItem:group_item
                   withReplacementItem:group_item])
      .andForwardToRealObject();
  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      web_state_1, actor::ActorControlState::kActorControlled));
  EXPECT_OCMOCK_VERIFY(mock_consumer);
  EXPECT_TRUE([mediator_ isItemActuated:group_item]);

  OCMExpect([mock_consumer replaceItem:group_item
                   withReplacementItem:group_item])
      .andForwardToRealObject();
  ASSERT_NO_FATAL_FAILURE(
      SetTabControlState(web_state_0, actor::ActorControlState::kInactive));
  EXPECT_OCMOCK_VERIFY(mock_consumer);
  EXPECT_TRUE([mediator_ isItemActuated:group_item]);

  OCMExpect([mock_consumer replaceItem:group_item
                   withReplacementItem:group_item])
      .andForwardToRealObject();
  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      web_state_1, actor::ActorControlState::kUserControlled));
  EXPECT_OCMOCK_VERIFY(mock_consumer);
  EXPECT_FALSE([mediator_ isItemActuated:group_item]);
  [mock_consumer stopMocking];
}

// Tests that `isItemActuated:` ignores both tabs and groups belonging to
// another regular browser window even when their tabs are controlled by an
// actor.
TEST_F(BaseGridMediatorActorTest, IsItemActuatedIgnoresCrossWindowItems) {
  WebStateList* other_web_state_list = other_browser_->GetWebStateList();
  std::unique_ptr<web::FakeWebState> other_tab =
      CreateFakeWebStateWithURL(GURL("https://other-tab.com"));
  web::WebState* other_tab_ptr = other_tab.get();
  ActorTabHelper::CreateForWebState(other_tab_ptr);
  other_web_state_list->InsertWebState(
      std::move(other_tab), WebStateList::InsertionParams::AtIndex(0));

  std::unique_ptr<web::FakeWebState> other_group_tab =
      CreateFakeWebStateWithURL(GURL("https://other-group-tab.com"));
  web::WebState* other_group_tab_ptr = other_group_tab.get();
  ActorTabHelper::CreateForWebState(other_group_tab_ptr);
  other_web_state_list->InsertWebState(
      std::move(other_group_tab), WebStateList::InsertionParams::AtIndex(1));
  const TabGroup* other_group = other_web_state_list->CreateGroup(
      {1},
      tab_groups::TabGroupVisualData(u"Other Group",
                                     tab_groups::TabGroupColorId::kGreen),
      TabGroupId::GenerateNew());

  GridItemIdentifier* other_tab_item =
      [GridItemIdentifier tabIdentifier:other_tab_ptr];
  GridItemIdentifier* other_group_item =
      [GridItemIdentifier groupIdentifier:other_group];
  ASSERT_FALSE([mediator_ isItemActuated:other_tab_item]);
  ASSERT_FALSE([mediator_ isItemActuated:other_group_item]);

  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      other_tab_ptr, actor::ActorControlState::kActorControlled));
  ASSERT_NO_FATAL_FAILURE(SetTabControlState(
      other_group_tab_ptr, actor::ActorControlState::kActorControlled));

  EXPECT_FALSE([mediator_ isItemActuated:other_tab_item]);
  EXPECT_FALSE([mediator_ isItemActuated:other_group_item]);
}
