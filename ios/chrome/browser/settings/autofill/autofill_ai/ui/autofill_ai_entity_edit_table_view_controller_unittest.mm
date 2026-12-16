// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/autofill/autofill_ai/ui/autofill_ai_entity_edit_table_view_controller.h"

#import <string_view>

#import "base/apple/foundation_util.h"
#import "base/strings/sys_string_conversions.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/public/autofill_ai_settings_constants.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/ui/autofill_ai_date_picker_input_view.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/ui/autofill_ai_entity_country_item.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/ui/autofill_ai_entity_edit_date_item.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/ui/autofill_ai_entity_edit_item.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/ui/autofill_ai_entity_edit_mutator.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/ui/autofill_ai_entity_edit_table_view_controller+testing.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/ui/autofill_ai_entity_edit_table_view_controller_delegate.h"
#import "ios/chrome/browser/settings/autofill/autofill_ai/utils/autofill_ai_date_util.h"
#import "ios/chrome/browser/shared/ui/list_model/list_model.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_link_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller_test.h"
#import "ios/chrome/common/ui/util/chrome_button.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

@interface FakeMutator : NSObject <AutofillAIEntityEditMutator>
@property(nonatomic, assign) autofill::DenseSet<autofill::AttributeType>
    missingFields;
@end

@implementation FakeMutator
- (void)saveEntityInstance {
}
- (void)didChangeDate:(NSDate*)date
              forItem:(AutofillAIEntityEditDateItem*)item {
}
- (autofill::DenseSet<autofill::AttributeType>)getMissingImportConstraintsFor:
    (const autofill::DenseSet<autofill::AttributeType>&)presentAttributes {
  return _missingFields;
}
- (void)requestEditingWithCompletion:(ReauthenticationResultBlock)completion {
}
@end

namespace {

// Expected text field bounds dimensions for layout validation under iPad
// popover tests.
constexpr CGFloat kMockTextFieldWidth = 400.0;
constexpr CGFloat kMockTextFieldHeight = 44.0;
constexpr CGFloat kDatePickerPopoverAnchorWidthRatio = 0.25;

// Expected popover anchor width calculated dynamically as a ratio of
// the simulated text field width bounds.
constexpr CGFloat kExpectedDatePickerPopoverAnchorWidth =
    kMockTextFieldWidth * kDatePickerPopoverAnchorWidthRatio;

class AutofillAIEntityEditTableViewControllerTest
    : public LegacyChromeTableViewControllerTest {
 protected:
  LegacyChromeTableViewController* InstantiateController() override {
    AutofillAIEntityEditTableViewController* controller =
        [[AutofillAIEntityEditTableViewController alloc]
            initWithStyle:UITableViewStyleGrouped];

    const testing::TestInfo* test_info =
        testing::UnitTest::GetInstance()->current_test_info();
    std::string_view test_name = test_info->name();

    if (test_name == "TestDidTapSaveNewEntity" ||
        test_name == "TestDidTapCancel" ||
        test_name == "TestStartInEditModeHidesDoneButton" ||
        test_name == "TestDidFinishSavingWithLocalFallbackTrue" ||
        test_name == "TestDidFinishSavingWithLocalFallbackFalse" ||
        test_name == "TestSaveButtonState" ||
        test_name.starts_with("TestCreateMode")) {
      [controller setMode:AutofillAIEntityEditMode::kCreate];
    }

    // The explicit decline button must be configured before the fixture loads
    // the view.
    if (test_name.ends_with("WithExplicitDecline")) {
      [controller setShowsExplicitDeclineButton:YES];
    }

    return controller;
  }

  void SetUp() override {
    LegacyChromeTableViewControllerTest::SetUp();
    mock_delegate_ = OCMProtocolMock(
        @protocol(AutofillAIEntityEditTableViewControllerDelegate));
    mock_mutator_ = OCMProtocolMock(@protocol(AutofillAIEntityEditMutator));

    AutofillAIEntityEditTableViewController* view_controller =
        base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
            controller());
    view_controller.delegate = mock_delegate_;
    view_controller.mutator = mock_mutator_;
  }

  id mock_delegate_;
  id mock_mutator_;
};

TEST_F(AutofillAIEntityEditTableViewControllerTest, TestInitialization) {
  CheckController();
  EXPECT_EQ(2, NumberOfSections());
}

TEST_F(AutofillAIEntityEditTableViewControllerTest, TestLoadModel) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  AutofillAIEntityEditItem* item =
      [[AutofillAIEntityEditItem alloc] initWithType:kItemTypeEnumZero];
  [view_controller setEditItems:@[ item ]];

  CheckController();
  EXPECT_EQ(2, NumberOfSections());
  EXPECT_EQ(1, NumberOfItemsInSection(0));
}

TEST_F(AutofillAIEntityEditTableViewControllerTest, TestEditButtonPressedSave) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  [view_controller setEditing:YES animated:NO];
  EXPECT_TRUE(view_controller.editing);

  OCMExpect([mock_mutator_ saveEntityInstance]);

  [view_controller editButtonPressed];

  EXPECT_FALSE(view_controller.editing);
  EXPECT_OCMOCK_VERIFY(mock_mutator_);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest, TestSelectCountryItem) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  AutofillAIEntityCountryItem* item =
      [[AutofillAIEntityCountryItem alloc] initWithType:kItemTypeEnumZero];
  [view_controller setEditItems:@[ item ]];

  CheckController();
  [view_controller setEditing:YES animated:NO];

  NSIndexPath* indexPath = [NSIndexPath indexPathForRow:0 inSection:0];
  OCMExpect([mock_delegate_ didTapCountryItem:item]);

  [view_controller tableView:view_controller.tableView
      didSelectRowAtIndexPath:indexPath];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest, TestDidTapSaveNewEntity) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  // Expect the mutator to save.
  OCMExpect([mock_mutator_ saveEntityInstance]);

  // Trigger the save action.
  [view_controller didTapSaveNewEntity];

  EXPECT_OCMOCK_VERIFY(mock_mutator_);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestEditButtonPressedForWalletItem) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  // Mark the item as a Server Wallet item.
  [view_controller setIsServerWalletItem:YES];

  // Expect the delegate to handle the external Wallet edit flow.
  OCMExpect([mock_delegate_ didTapEditInWalletButton:view_controller]);

  // Trigger the edit action.
  [view_controller editButtonPressed];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest, TestDidTapCancel) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  // Expect the delegate to close the view controller.
  OCMExpect([mock_delegate_ dismissViewController:view_controller]);

  // Trigger the cancel action.
  [view_controller didTapCancel];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestStartInEditModeHidesDoneButton) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  // Verify that the top right Done button is hidden and edit button isn't
  // shown.
  EXPECT_TRUE(view_controller.shouldHideDoneButton);
  EXPECT_FALSE([view_controller shouldShowEditDoneButton]);
  EXPECT_FALSE([view_controller shouldShowEditButton]);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest, TestFooterForLocalItem) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  NSString* expectedText =
      l10n_util::GetNSString(IDS_IOS_AUTOFILL_AI_FOOTER_SAVE_TO_DEVICE);
  [view_controller setFooterText:expectedText urls:@[]];
  [view_controller loadModel];

  TableViewLinkHeaderFooterItem* footer =
      base::apple::ObjCCastStrict<TableViewLinkHeaderFooterItem>(
          [view_controller.tableViewModel footerForSectionIndex:1]);

  EXPECT_TRUE(footer);
  EXPECT_NSEQ(footer.text, expectedText);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestFooterForWalletItemWithEmail) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  NSString* footerText = @"Test wallet footer with BEGIN_LINKlinkEND_LINK";
  NSArray<CrURL*>* urls =
      @[ [[CrURL alloc] initWithGURL:GURL("https://example.com")] ];
  [view_controller setFooterText:footerText urls:urls];
  [view_controller loadModel];

  TableViewLinkHeaderFooterItem* footer =
      base::apple::ObjCCastStrict<TableViewLinkHeaderFooterItem>(
          [view_controller.tableViewModel footerForSectionIndex:1]);

  EXPECT_TRUE(footer);
  EXPECT_NSEQ(footerText, footer.text);
  ASSERT_EQ(1U, footer.urls.count);
  EXPECT_EQ(GURL("https://example.com"), footer.urls[0].gurl);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestDidFinishSavingWithLocalFallbackTrue) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  // Expect the delegate to be notified of the fallback.
  OCMExpect([mock_delegate_ showLocalSaveFallbackAlert]);

  // Trigger the fallback scenario.
  [view_controller didFinishSavingWithLocalFallback:YES];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestDidFinishSavingWithLocalFallbackFalse) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  // Expect the delegate to process a standard dismissal.
  OCMExpect([mock_delegate_ dismissViewController:view_controller]);

  // Trigger the successful save scenario.
  [view_controller didFinishSavingWithLocalFallback:NO];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest, TestSaveButtonState) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  FakeMutator* fake_mutator = [[FakeMutator alloc] init];
  autofill::DenseSet<autofill::AttributeType> missing_fields;
  missing_fields.insert(
      autofill::AttributeType(autofill::AttributeTypeName::kPassportName));
  fake_mutator.missingFields = missing_fields;
  view_controller.mutator = fake_mutator;

  [view_controller tableViewItemDidChange:nil];

  EXPECT_FALSE(view_controller.saveButton.enabled);

  missing_fields.clear();
  fake_mutator.missingFields = missing_fields;

  [view_controller tableViewItemDidChange:nil];

  EXPECT_TRUE(view_controller.saveButton.enabled);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestValidationPreventedUntilSetEditItemsCompleted) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  FakeMutator* fake_mutator = [[FakeMutator alloc] init];
  autofill::DenseSet<autofill::AttributeType> missing_fields;
  missing_fields.insert(
      autofill::AttributeType(autofill::AttributeTypeName::kPassportName));
  fake_mutator.missingFields = missing_fields;
  view_controller.mutator = fake_mutator;

  AutofillAIEntityEditItem* item =
      [[AutofillAIEntityEditItem alloc] initWithType:kItemTypeEnumZero];
  item.attributeType = autofill::AttributeTypeName::kPassportName;

  EXPECT_TRUE(item.hasValidValueStatus);

  [view_controller setEditItems:@[ item ]];

  EXPECT_TRUE(item.hasValidValueStatus);

  [view_controller tableViewItemDidChange:item];

  EXPECT_FALSE(item.hasValidValueStatus);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestDeleteButtonInToolbarDisabled) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  // Trigger view load.
  [view_controller view];

  EXPECT_FALSE(view_controller.shouldShowDeleteButtonInToolbar);
  EXPECT_EQ(0U, view_controller.toolbarItems.count);
}

TEST_F(AutofillAIEntityEditTableViewControllerTest, TestSelectDateItem) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  AutofillAIEntityEditDateItem* item =
      [[AutofillAIEntityEditDateItem alloc] initWithType:kItemTypeEnumZero];
  [view_controller setEditItems:@[ item ]];

  CheckController();
  [view_controller setEditing:YES animated:NO];

  NSIndexPath* indexPath = [NSIndexPath indexPathForRow:0 inSection:0];

  id mock_table_view = OCMPartialMock(view_controller.tableView);
  TableViewTextEditCell* cell =
      [[TableViewTextEditCell alloc] initWithStyle:UITableViewCellStyleDefault
                                   reuseIdentifier:@"test"];
  // Set up a mock width for the text field to verify dynamic anchor sizing
  // (anchor width should be exactly 1/4 of this text field width).
  cell.textField.frame =
      CGRectMake(0, 0, kMockTextFieldWidth, kMockTextFieldHeight);
  OCMStub([mock_table_view cellForRowAtIndexPath:indexPath]).andReturn(cell);

  id mock_view_controller = OCMPartialMock(view_controller);

  if (ShouldUsePopoverForDatePicker(view_controller.view)) {
    OCMExpect([mock_view_controller
        presentViewController:[OCMArg checkWithBlock:^BOOL(
                                          UIViewController* viewController) {
          EXPECT_EQ(viewController.modalPresentationStyle,
                    UIModalPresentationPopover);
          EXPECT_TRUE([viewController.view
              isKindOfClass:[AutofillAIDatePickerInputView class]]);
          UIPopoverPresentationController* popover =
              viewController.popoverPresentationController;
          EXPECT_EQ(popover.sourceRect.size.width,
                    kExpectedDatePickerPopoverAnchorWidth);
          return YES;
        }]
                     animated:YES
                   completion:[OCMArg any]]);
  }

  [mock_view_controller tableView:view_controller.tableView
          didSelectRowAtIndexPath:indexPath];

  if (ShouldUsePopoverForDatePicker(view_controller.view)) {
    EXPECT_OCMOCK_VERIFY(mock_view_controller);
  }
}

// Tests that no footer item is created when `setFooterText:urls:` has not been
// called (or is called with nil/empty text).
TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestDefaultFooterWhenNotSet) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  [view_controller loadModel];

  EXPECT_EQ(nil, [view_controller.tableViewModel footerForSectionIndex:1]);
}

// Tests that setting the footer after the view is loaded, but before it is on
// screen, updates the footer without requiring `loadModel` or `setEditItems:`.
// This mirrors the mediator, which may update the footer after the view loads.
TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestSetFooterAfterViewLoadedUpdatesFooter) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  [view_controller loadViewIfNeeded];
  ASSERT_FALSE(view_controller.view.window);

  NSString* footerText =
      @"Saved in BEGIN_LINKGoogle WalletEND_LINK for test@gmail.com";
  CrURL* url = [[CrURL alloc] initWithGURL:GURL("https://wallet.google.com")];
  [view_controller setFooterText:footerText urls:@[ url ]];

  TableViewLinkHeaderFooterItem* footerItem =
      base::apple::ObjCCastStrict<TableViewLinkHeaderFooterItem>(
          [view_controller.tableViewModel footerForSectionIndex:1]);
  EXPECT_NSEQ(footerText, footerItem.text);
  ASSERT_EQ(1U, footerItem.urls.count);
  EXPECT_EQ(GURL("https://wallet.google.com"), footerItem.urls[0].gurl);
}

// Tests that setting the footer with identical content does not update the
// footer even if new CrURL instances are supplied.
TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestSetFooterWithIdenticalContentDoesNotUpdate) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  [view_controller loadViewIfNeeded];
  NSString* footerText = @"Saved in BEGIN_LINKGoogle WalletEND_LINK";
  NSArray<CrURL*>* originalURLs =
      @[ [[CrURL alloc] initWithGURL:GURL("https://wallet.google.com")] ];
  [view_controller setFooterText:footerText urls:originalURLs];

  TableViewLinkHeaderFooterItem* originalItem =
      base::apple::ObjCCastStrict<TableViewLinkHeaderFooterItem>(
          [view_controller.tableViewModel footerForSectionIndex:1]);

  NSArray<CrURL*>* distinctURLs =
      @[ [[CrURL alloc] initWithGURL:GURL("https://wallet.google.com")] ];
  [view_controller setFooterText:footerText urls:distinctURLs];

  TableViewLinkHeaderFooterItem* currentItem =
      base::apple::ObjCCastStrict<TableViewLinkHeaderFooterItem>(
          [view_controller.tableViewModel footerForSectionIndex:1]);
  EXPECT_EQ(originalItem, currentItem);
}

// Tests that setting the footer while the view is on screen does not mutate the
// footer, so disclosures never appear mid-session.
TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestSetFooterWhileVisibleDoesNotMutateFooter) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  NSString* initialText =
      l10n_util::GetNSString(IDS_IOS_AUTOFILL_AI_FOOTER_SAVE_TO_DEVICE);
  [view_controller setFooterText:initialText urls:@[]];

  ScopedKeyWindow scopedWindow;
  [scopedWindow.Get() addSubview:view_controller.view];
  ASSERT_TRUE(view_controller.view.window);

  CrURL* url =
      [[CrURL alloc] initWithGURL:GURL("https://policies.google.com/privacy")];
  [view_controller setFooterText:@"Updated BEGIN_LINKPrivacy PolicyEND_LINK"
                            urls:@[ url ]];

  TableViewLinkHeaderFooterItem* footerItem =
      base::apple::ObjCCastStrict<TableViewLinkHeaderFooterItem>(
          [view_controller.tableViewModel footerForSectionIndex:1]);
  EXPECT_NSEQ(initialText, footerItem.text);
  EXPECT_EQ(0U, footerItem.urls.count);

  [view_controller.view removeFromSuperview];
}

// Tests that tapping a link in the footer notifies the delegate.
TEST_F(AutofillAIEntityEditTableViewControllerTest, TestDidTapLinkWithURL) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  CrURL* url =
      [[CrURL alloc] initWithGURL:GURL("https://policies.google.com/terms")];
  OCMExpect([mock_delegate_ didTapLinkWithURL:url]);
  [view_controller view:nil didTapLinkURL:url];
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that equally weighted save and cancel buttons are stacked at the bottom
// and the navigation bar close button is omitted when
// `showsExplicitDeclineButton` is `YES`.
TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestCreateModeSymmetricButtonsWithExplicitDecline) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  EXPECT_EQ(view_controller.navigationItem.leftBarButtonItem, nil);
  ASSERT_NE(view_controller.saveButton, nil);
  ASSERT_NE(view_controller.cancelButton, nil);
  EXPECT_NSEQ(view_controller.cancelButton.accessibilityIdentifier,
              kAutofillAIEntityEditCancelButtonId);
  EXPECT_NSEQ(view_controller.cancelButton.title,
              l10n_util::GetNSString(IDS_CANCEL));

  // Both buttons share the same style so neither choice is visually favored.
  EXPECT_EQ(view_controller.saveButton.style, ChromeButtonStyleTertiary);
  EXPECT_EQ(view_controller.cancelButton.style, ChromeButtonStyleTertiary);

  // "Cancel" is stacked directly below "Save".
  UIStackView* button_stack = base::apple::ObjCCastStrict<UIStackView>(
      view_controller.saveButton.superview);
  NSArray<UIView*>* expected_buttons =
      @[ view_controller.saveButton, view_controller.cancelButton ];
  EXPECT_NSEQ(button_stack.arrangedSubviews, expected_buttons);
}

// Tests that the navigation bar close button and the single primary save button
// are shown when `showsExplicitDeclineButton` is `NO`.
TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestCreateModeCloseButtonWithoutExplicitDecline) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  EXPECT_NE(view_controller.navigationItem.leftBarButtonItem, nil);
  ASSERT_NE(view_controller.saveButton, nil);
  EXPECT_EQ(view_controller.saveButton.style, ChromeButtonStylePrimary);
  EXPECT_EQ(view_controller.cancelButton, nil);
}

// Tests that tapping the cancel button asks the delegate to dismiss the view
// controller.
TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestCreateModeTapCancelButtonDismissesWithExplicitDecline) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  OCMExpect([mock_delegate_ dismissViewController:view_controller]);
  [view_controller.cancelButton
      sendActionsForControlEvents:UIControlEventTouchUpInside];
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that the table view's bottom inset leaves room for the whole button
// stack so the footer can be scrolled above the buttons.
TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestCreateModeBottomInsetCoversButtonStackWithExplicitDecline) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  ScopedKeyWindow scoped_window;
  scoped_window.Get().rootViewController = view_controller;
  [view_controller.view layoutIfNeeded];

  // In the stack's coordinate space, the bottom of the last button is the
  // stack's height.
  CGFloat button_stack_height =
      CGRectGetMaxY(view_controller.cancelButton.frame);
  ASSERT_GT(button_stack_height, 0);
  EXPECT_GE(view_controller.tableView.contentInset.bottom, button_stack_height);
  EXPECT_EQ(view_controller.tableView.verticalScrollIndicatorInsets.bottom,
            view_controller.tableView.contentInset.bottom);
}

// Tests that the bottom buttons span the safe area width minus the side margins
// rather than shrinking to fit their titles.
TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestCreateModeButtonsSpanViewWidthWithExplicitDecline) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  ScopedKeyWindow scoped_window;
  scoped_window.Get().rootViewController = view_controller;
  [view_controller.view layoutIfNeeded];

  CGFloat expected_width =
      CGRectGetWidth(view_controller.view.safeAreaLayoutGuide.layoutFrame) - 32;
  ASSERT_GT(expected_width, 0);
  EXPECT_EQ(CGRectGetWidth(view_controller.saveButton.frame), expected_width);
  EXPECT_EQ(CGRectGetWidth(view_controller.cancelButton.frame), expected_width);
}

// Tests that the cancel button remains enabled even when the save button is
// disabled due to incomplete form validation.
TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestCreateModeCancelEnabledWhileSaveDisabledWithExplicitDecline) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  FakeMutator* fake_mutator = [[FakeMutator alloc] init];
  autofill::DenseSet<autofill::AttributeType> missing_fields;
  missing_fields.insert(
      autofill::AttributeType(autofill::AttributeTypeName::kPassportName));
  fake_mutator.missingFields = missing_fields;
  view_controller.mutator = fake_mutator;

  [view_controller tableViewItemDidChange:nil];

  EXPECT_FALSE(view_controller.saveButton.enabled);
  EXPECT_TRUE(view_controller.cancelButton.enabled);
}

// Tests that both save and cancel buttons are disabled and the modal cannot be
// swiped away (`modalInPresentation`) during the loading state.
TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestCreateModeLoadingStateDisablesButtonsWithExplicitDecline) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  UINavigationController* navigation_controller =
      [[UINavigationController alloc]
          initWithRootViewController:view_controller];

  EXPECT_TRUE(view_controller.saveButton.enabled);
  EXPECT_TRUE(view_controller.cancelButton.enabled);
  EXPECT_FALSE(view_controller.isModalInPresentation);
  EXPECT_FALSE(navigation_controller.isModalInPresentation);

  [view_controller setLoadingState:YES];

  EXPECT_FALSE(view_controller.saveButton.enabled);
  EXPECT_FALSE(view_controller.cancelButton.enabled);
  EXPECT_TRUE(view_controller.isModalInPresentation);
  EXPECT_TRUE(navigation_controller.isModalInPresentation);

  [view_controller setLoadingState:NO];

  EXPECT_TRUE(view_controller.saveButton.enabled);
  EXPECT_TRUE(view_controller.cancelButton.enabled);
  EXPECT_FALSE(view_controller.isModalInPresentation);
  EXPECT_FALSE(navigation_controller.isModalInPresentation);
}

// Tests that the view and edit mode shows no bottom buttons even when
// `showsExplicitDeclineButton` is `YES`.
TEST_F(AutofillAIEntityEditTableViewControllerTest,
       TestViewAndEditModeHasNoBottomButtonsWithExplicitDecline) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());

  EXPECT_EQ(view_controller.saveButton, nil);
  EXPECT_EQ(view_controller.cancelButton, nil);
  EXPECT_NE(view_controller.navigationItem.rightBarButtonItem, nil);
}

// Tests that popping the view controller while it is in loading state does not
// leave the navigation stack it was pushed onto blocked from dismissal.
TEST_F(
    AutofillAIEntityEditTableViewControllerTest,
    TestViewAndEditModePopDuringLoadingKeepsNavigationControllerDismissable) {
  AutofillAIEntityEditTableViewController* view_controller =
      base::apple::ObjCCastStrict<AutofillAIEntityEditTableViewController>(
          controller());
  UIViewController* parent_view_controller = [[UIViewController alloc] init];
  UINavigationController* navigation_controller =
      [[UINavigationController alloc]
          initWithRootViewController:parent_view_controller];
  [navigation_controller pushViewController:view_controller animated:NO];

  [view_controller setLoadingState:YES];
  [navigation_controller popViewControllerAnimated:NO];

  EXPECT_EQ(navigation_controller.topViewController, parent_view_controller);
  EXPECT_FALSE(navigation_controller.isModalInPresentation);
}

}  // namespace
