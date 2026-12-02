// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_summary_view_controller.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_constants.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_action.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_summary_item.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_summary_mutator.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_configuration.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_loading_view.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// Creates a `ManualFillSummaryItem` configured with
// `ManualFillIconStyle::kSymbol` and an empty placeholder `UIImage` for
// testing.
ManualFillSummaryItem* CreateSummaryItem(NSString* identifier,
                                         NSString* title,
                                         NSString* subtitle) {
  return [[ManualFillSummaryItem alloc]
      initWithIdentifier:identifier
                   title:title
                subtitle:subtitle
               iconStyle:ManualFillIconStyle::kSymbol
               iconImage:[[UIImage alloc] init]];
}

// Creates a `ManualFillAction` configured with `identifier`, `title`, and
// `accessibility_identifier` for testing.
ManualFillAction* CreateAction(NSString* identifier,
                               NSString* title,
                               NSString* accessibility_identifier) {
  return [[ManualFillAction alloc] initWithIdentifier:identifier
                                                title:title
                              accessibilityIdentifier:accessibility_identifier];
}

}  // namespace

class ManualFillSummaryViewControllerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    view_controller_ = [[ManualFillSummaryViewController alloc] init];
    mock_mutator_ = OCMStrictProtocolMock(@protocol(ManualFillSummaryMutator));
    view_controller_.mutator = mock_mutator_;
  }

  void TearDown() override {
    EXPECT_OCMOCK_VERIFY(mock_mutator_);
    PlatformTest::TearDown();
  }

  ManualFillSummaryViewController* view_controller_;
  id mock_mutator_;
};

// Tests that summary items are grouped into a single section followed by a
// separate actions section, including state configured before `viewDidLoad`.
TEST_F(ManualFillSummaryViewControllerTest,
       GroupsSummaryItemsInSingleSectionBeforeActions) {
  [view_controller_ setTableViewAccessibilityIdentifier:
                        manual_fill::kAddressTableViewAccessibilityIdentifier];
  NSArray<ManualFillSummaryItem*>* items = @[
    CreateSummaryItem(@"item_1", @"123 Main St", @"Mountain View, CA"),
    CreateSummaryItem(@"item_2", @"456 Castro St", @"Mountain View, CA"),
    CreateSummaryItem(@"item_3", @"789 Market St", @"San Francisco, CA"),
  ];
  ManualFillAction* manage_action =
      CreateAction(@"manage_addresses", @"Manage addresses...",
                   manual_fill::kManageAddressAccessibilityIdentifier);

  [view_controller_ presentSummaryItems:items];
  [view_controller_ presentActions:@[ manage_action ]];
  [view_controller_ loadViewIfNeeded];

  UITableView* table_view = view_controller_.tableView;
  table_view.frame = CGRectMake(0, 0, 320, 480);
  [table_view layoutIfNeeded];

  EXPECT_NSEQ(table_view.accessibilityIdentifier,
              manual_fill::kAddressTableViewAccessibilityIdentifier);
  ASSERT_EQ([table_view numberOfSections], 2);
  ASSERT_EQ([table_view numberOfRowsInSection:0], 3);
  ASSERT_EQ([table_view numberOfRowsInSection:1], 1);

  UITableViewCell* summary_cell = [table_view.dataSource
                  tableView:table_view
      cellForRowAtIndexPath:[NSIndexPath indexPathForRow:1 inSection:0]];
  TableViewCellContentConfiguration* summary_configuration =
      base::apple::ObjCCastStrict<TableViewCellContentConfiguration>(
          summary_cell.contentConfiguration);
  EXPECT_NSEQ(summary_configuration.title, @"456 Castro St");
  EXPECT_NSEQ(summary_cell.accessibilityIdentifier,
              manual_fill::kExpandedManualFillSummaryCellID);

  UITableViewCell* action_cell = [table_view.dataSource
                  tableView:table_view
      cellForRowAtIndexPath:[NSIndexPath indexPathForRow:0 inSection:1]];
  TableViewCellContentConfiguration* action_configuration =
      base::apple::ObjCCastStrict<TableViewCellContentConfiguration>(
          action_cell.contentConfiguration);
  EXPECT_NSEQ(action_configuration.title, @"Manage addresses...");
  EXPECT_NSEQ(action_cell.accessibilityIdentifier,
              manual_fill::kManageAddressAccessibilityIdentifier);
}

// Tests that selecting a summary row or an action row forwards the matching
// identifier to the corresponding mutator method, including when summary items
// are cleared and actions shift to section 0.
TEST_F(ManualFillSummaryViewControllerTest,
       ForwardsSummaryAndActionRowSelectionsToMutator) {
  [view_controller_ loadViewIfNeeded];

  [view_controller_ presentSummaryItems:@[
    CreateSummaryItem(@"card_1", @"Visa •••• 1111", @"05/28"),
    CreateSummaryItem(@"card_2", @"Mastercard •••• 2222", @"Virtual card"),
  ]];
  [view_controller_ presentActions:@[
    CreateAction(@"manage_payments", @"Manage payment methods",
                 manual_fill::kManagePaymentMethodsAccessibilityIdentifier)
  ]];

  UITableView* table_view = view_controller_.tableView;

  OCMExpect([mock_mutator_ didSelectSummaryItemWithIdentifier:@"card_2"]);
  [view_controller_ tableView:table_view
      didSelectRowAtIndexPath:[NSIndexPath indexPathForRow:1 inSection:0]];

  OCMExpect([mock_mutator_ didSelectActionWithIdentifier:@"manage_payments"]);
  [view_controller_ tableView:table_view
      didSelectRowAtIndexPath:[NSIndexPath indexPathForRow:0 inSection:1]];

  // Clearing summary items shifts actions to section 0.
  [view_controller_ presentSummaryItems:@[]];
  ASSERT_EQ([table_view numberOfSections], 1);
  OCMExpect([mock_mutator_ didSelectActionWithIdentifier:@"manage_payments"]);
  [view_controller_ tableView:table_view
      didSelectRowAtIndexPath:[NSIndexPath indexPathForRow:0 inSection:0]];
}

// Tests that an empty-state header section is shown above the actions section
// when no summary items exist, updates across category switches, and disappears
// once summary items arrive.
TEST_F(ManualFillSummaryViewControllerTest,
       ShowsEmptyStateHeaderWhenSummaryItemsAreEmpty) {
  [view_controller_ loadViewIfNeeded];
  UITableView* table_view = view_controller_.tableView;
  table_view.frame = CGRectMake(0, 0, 320, 480);

  [view_controller_ setEmptyStateMessage:@"No saved addresses"];
  [view_controller_ presentSummaryItems:@[]];
  [view_controller_
      presentActions:@[ CreateAction(
                         @"manage_addresses", @"Manage addresses...",
                         manual_fill::kManageAddressAccessibilityIdentifier) ]];
  [table_view layoutIfNeeded];

  ASSERT_EQ([table_view numberOfSections], 2);
  EXPECT_EQ([table_view numberOfRowsInSection:0], 0);
  EXPECT_EQ([table_view numberOfRowsInSection:1], 1);

  TableViewTextHeaderFooterView* header =
      base::apple::ObjCCastStrict<TableViewTextHeaderFooterView>(
          [table_view headerViewForSection:0]);
  EXPECT_NSEQ(header.textLabel.text, @"No saved addresses");

  // Switching to another empty category reloads the empty-state header.
  [view_controller_ setEmptyStateMessage:@"No saved payment methods"];
  [table_view layoutIfNeeded];
  header = base::apple::ObjCCastStrict<TableViewTextHeaderFooterView>(
      [table_view headerViewForSection:0]);
  EXPECT_NSEQ(header.textLabel.text, @"No saved payment methods");

  // Presenting summary items replaces the empty-state section.
  [view_controller_ presentSummaryItems:@[
    CreateSummaryItem(@"item_1", @"123 Main St", @"Mountain View, CA"),
  ]];
  [table_view layoutIfNeeded];
  ASSERT_EQ([table_view numberOfSections], 2);
  EXPECT_EQ([table_view numberOfRowsInSection:0], 1);
}

// Tests that setting an empty string or nil clears a shown empty-state header,
// leaving only the actions section.
TEST_F(ManualFillSummaryViewControllerTest,
       ClearsEmptyStateHeaderWhenMessageIsEmptyOrNil) {
  [view_controller_ loadViewIfNeeded];
  UITableView* table_view = view_controller_.tableView;
  table_view.frame = CGRectMake(0, 0, 320, 480);

  [view_controller_ setEmptyStateMessage:@"No saved addresses"];
  [view_controller_ presentSummaryItems:@[]];
  [view_controller_
      presentActions:@[ CreateAction(
                         @"manage_addresses", @"Manage addresses...",
                         manual_fill::kManageAddressAccessibilityIdentifier) ]];
  [table_view layoutIfNeeded];
  ASSERT_EQ([table_view numberOfSections], 2);

  // Clearing with an empty string leaves only the actions section.
  [view_controller_ setEmptyStateMessage:@""];
  [table_view layoutIfNeeded];
  ASSERT_EQ([table_view numberOfSections], 1);
  ASSERT_EQ([table_view numberOfRowsInSection:0], 1);
  UITableViewCell* action_cell = [table_view.dataSource
                  tableView:table_view
      cellForRowAtIndexPath:[NSIndexPath indexPathForRow:0 inSection:0]];
  EXPECT_NSEQ(action_cell.accessibilityIdentifier,
              manual_fill::kManageAddressAccessibilityIdentifier);

  // Re-showing the empty state and clearing with nil leaves only actions.
  [view_controller_ setEmptyStateMessage:@"No saved addresses"];
  [table_view layoutIfNeeded];
  ASSERT_EQ([table_view numberOfSections], 2);

  [view_controller_ setEmptyStateMessage:nil];
  [table_view layoutIfNeeded];
  ASSERT_EQ([table_view numberOfSections], 1);
  ASSERT_EQ([table_view numberOfRowsInSection:0], 1);
  action_cell = [table_view.dataSource
                  tableView:table_view
      cellForRowAtIndexPath:[NSIndexPath indexPathForRow:0 inSection:0]];
  EXPECT_NSEQ(action_cell.accessibilityIdentifier,
              manual_fill::kManageAddressAccessibilityIdentifier);
}

// Tests that enabling loading shows `TableViewLoadingView` and suppresses
// sections, including when re-entering loading after content is shown.
TEST_F(ManualFillSummaryViewControllerTest,
       TogglesLoadingStateBeforeShowingContent) {
  [view_controller_ setEmptyStateMessage:@"No saved passwords"];
  [view_controller_ setLoading:YES];
  [view_controller_ presentActions:@[
    CreateAction(@"manage_passwords", @"Manage passwords...",
                 manual_fill::kManagePasswordsAccessibilityIdentifier)
  ]];
  [view_controller_ loadViewIfNeeded];

  UITableView* table_view = view_controller_.tableView;
  EXPECT_NE(
      base::apple::ObjCCast<TableViewLoadingView>(table_view.backgroundView),
      nil);
  EXPECT_EQ([table_view numberOfSections], 0);

  [view_controller_ setLoading:NO];
  EXPECT_EQ(table_view.backgroundView, nil);
  EXPECT_EQ([table_view numberOfSections], 2);

  [view_controller_ setLoading:YES];
  EXPECT_NE(
      base::apple::ObjCCast<TableViewLoadingView>(table_view.backgroundView),
      nil);
  EXPECT_EQ([table_view numberOfSections], 0);
}
