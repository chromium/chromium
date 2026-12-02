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
#import "ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_configuration.h"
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
