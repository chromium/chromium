// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/ui/password_view_controller.h"

#import "base/apple/foundation_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/webauthn/ios/features.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_credential.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_action_cell.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_password_cell.h"
#import "ios/chrome/browser/shared/ui/list_model/list_item+Controller.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller_test.h"
#import "ui/base/device_form_factor.h"
#import "url/gurl.h"

namespace {

enum ItemType : NSInteger {
  kItemTypeSampleOne = kItemTypeEnumZero,
  kItemTypeSampleTwo
};

// Creates a sample password credential item for table view tests.
ManualFillCredentialItem* CreatePasswordCredentialItem() {
  ManualFillCredential* credential =
      [[ManualFillCredential alloc] initWithUsername:@"test@example.com"
                                            password:@""
                                         displayName:nil
                                            siteName:@""
                                                host:@""
                                                 URL:GURL("https://example.com")
                                  isBackupCredential:NO];
  return [[ManualFillCredentialItem alloc]
               initWithCredential:credential
                          mutator:nil
                      menuActions:@[]
                        cellIndex:0
      cellIndexAccessibilityLabel:nil
           showAutofillFormButton:NO
                   credentialType:ManualFillCredentialType::kPassword];
}

}  // namespace

class PasswordViewControllerTest : public LegacyChromeTableViewControllerTest {
 protected:
  void SetUp() override {
    LegacyChromeTableViewControllerTest::SetUp();
    CreateController();
    CheckController();
  }

  LegacyChromeTableViewController* InstantiateController() override {
    PasswordViewController* view_controller =
        [[PasswordViewController alloc] initWithSearchController:nil];
    [view_controller loadModel];
    return view_controller;
  }

  // Returns the header item at `section`.
  id GetHeaderItem(int section) {
    return [controller().tableViewModel headerForSectionIndex:section];
  }

  // Returns the type of the table view item at `item` in `section`.
  NSInteger GetTableViewItemType(int section, int item) {
    return base::apple::ObjCCastStrict<TableViewItem>(
               GetTableViewItem(section, item))
        .type;
  }
};

// Tests the following:
// 1. "No password items present" message is shown alongside the action items if
// there are no data items.
// 2. "No password items present" message is removed once there are password
// items to be shown in the view.
TEST_F(PasswordViewControllerTest, CheckNoDataItemsMessageRemoved) {
  PasswordViewController* password_view_controller =
      base::apple::ObjCCastStrict<PasswordViewController>(controller());

  ManualFillActionItem* action_item =
      [[ManualFillActionItem alloc] initWithTitle:nil action:nil];
  action_item.type = kItemTypeSampleOne;

  // First, send no data items so that the "no password items to show" message
  // is displayed.
  [password_view_controller presentCredentials:@[]];
  [password_view_controller presentActions:@[ action_item ]];

  // Make sure that the table view content is as expected.
  EXPECT_EQ(NumberOfSections(), 2);
  EXPECT_TRUE(GetHeaderItem(/*section=*/0));
  EXPECT_EQ(NumberOfItemsInSection(0), 0);
  EXPECT_EQ(NumberOfItemsInSection(1), 1);
  EXPECT_EQ(GetTableViewItemType(/*section=*/1, /*item=*/0),
            kItemTypeSampleOne);

  // Add a password data item.
  ManualFillCredentialItem* password_item = CreatePasswordCredentialItem();
  [password_view_controller presentCredentials:@[ password_item ]];
  // Override the type for the test.
  password_item.type = kItemTypeSampleTwo;

  // Check that the "no password present" message is removed.
  EXPECT_EQ(NumberOfSections(), 2);
  EXPECT_FALSE(GetHeaderItem(/*section=*/0));
  EXPECT_FALSE(GetHeaderItem(/*section=*/1));
  EXPECT_EQ(NumberOfItemsInSection(0), 1);
  EXPECT_EQ(NumberOfItemsInSection(1), 1);
  EXPECT_EQ(GetTableViewItemType(/*section=*/1,
                                 /*item=*/0),
            kItemTypeSampleOne);
  EXPECT_EQ(GetTableViewItemType(/*section=*/0,
                                 /*item=*/0),
            kItemTypeSampleTwo);
}

// Tests that `clearCredentials` removes displayed credentials and any existing
// empty-state header without recording a `0`-count presentation histogram
// sample or showing the empty-state message.
TEST_F(PasswordViewControllerTest,
       ClearCredentialsRemovesItemsWithoutLoggingOrEmptyState) {
  PasswordViewController* password_view_controller =
      base::apple::ObjCCastStrict<PasswordViewController>(controller());
  [password_view_controller
      presentCredentials:@[ CreatePasswordCredentialItem() ]];
  ASSERT_EQ(NumberOfSections(), 1);
  ASSERT_EQ(NumberOfItemsInSection(0), 1);

  base::HistogramTester histogram_tester;
  [password_view_controller clearCredentials];

  EXPECT_EQ(NumberOfSections(), 0);
  EXPECT_EQ(password_view_controller.noRegularDataItemsToShowHeaderItem, nil);
  histogram_tester.ExpectTotalCount("ManualFallback.PresentedOptions.Passwords",
                                    0);

  // Also verify clearing from an empty state removes the empty-state header
  // without recording an extra histogram sample.
  [password_view_controller presentCredentials:@[]];
  ASSERT_NE(password_view_controller.noRegularDataItemsToShowHeaderItem, nil);
  histogram_tester.ExpectTotalCount("ManualFallback.PresentedOptions.Passwords",
                                    1);

  [password_view_controller clearCredentials];

  EXPECT_EQ(NumberOfSections(), 0);
  EXPECT_EQ(password_view_controller.noRegularDataItemsToShowHeaderItem, nil);
  histogram_tester.ExpectTotalCount("ManualFallback.PresentedOptions.Passwords",
                                    1);
}

// Tests that the cell subtitle correctly displays the credential type subtexts
// when IsConditionalPasskeyLoginEnabled() is enabled.
TEST_F(PasswordViewControllerTest,
       CellSubtitleWithConditionalPasskeyLoginEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kIOSPasskeyShim, kIOSPasskeyConditionalLoginWithShim}, {});

  ManualFillCredential* passwordCredential =
      [[ManualFillCredential alloc] initWithUsername:@"test@example.com"
                                            password:@"password"
                                         displayName:nil
                                            siteName:@"shrine.com"
                                                host:@"shrine.com"
                                                 URL:GURL("https://shrine.com")
                                  isBackupCredential:NO];
  ManualFillPasswordCell* passwordCell = [[ManualFillPasswordCell alloc] init];
  [passwordCell setUpWithCredential:passwordCredential
                            mutator:nil
                        menuActions:@[]
                          cellIndex:0
        cellIndexAccessibilityLabel:@""
             showAutofillFormButton:NO
                     credentialType:ManualFillCredentialType::kPassword];
  UILabel* label1 = [passwordCell valueForKey:@"siteNameLabel"];
  EXPECT_TRUE([label1.attributedText.string containsString:@"Password"]);

  ManualFillCredential* passkeyCredential =
      [[ManualFillCredential alloc] initWithUsername:@"test@example.com"
                                            password:@""
                                         displayName:@"Elisa Beckett"
                                            siteName:@"shrine.com"
                                                host:@"shrine.com"
                                                 URL:GURL("https://shrine.com")
                                  isBackupCredential:NO];
  ManualFillPasswordCell* passkeyCell = [[ManualFillPasswordCell alloc] init];
  [passkeyCell setUpWithCredential:passkeyCredential
                           mutator:nil
                       menuActions:@[]
                         cellIndex:0
       cellIndexAccessibilityLabel:@""
            showAutofillFormButton:NO
                    credentialType:ManualFillCredentialType::kPasskey];
  UILabel* label2 = [passkeyCell valueForKey:@"siteNameLabel"];
  EXPECT_TRUE(
      [label2.attributedText.string containsString:@"Passkey • Elisa Beckett"]);
}

// Tests that the cell subtitle does not display any credential type subtexts
// when IsConditionalPasskeyLoginEnabled() is disabled.
TEST_F(PasswordViewControllerTest,
       CellSubtitleWithConditionalPasskeyLoginDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {}, {kIOSPasskeyShim, kIOSPasskeyConditionalLoginWithShim});

  ManualFillCredential* passwordCredential =
      [[ManualFillCredential alloc] initWithUsername:@"test@example.com"
                                            password:@"password"
                                         displayName:nil
                                            siteName:@"shrine.com"
                                                host:@"shrine.com"
                                                 URL:GURL("https://shrine.com")
                                  isBackupCredential:NO];
  ManualFillPasswordCell* passwordCell = [[ManualFillPasswordCell alloc] init];
  [passwordCell setUpWithCredential:passwordCredential
                            mutator:nil
                        menuActions:@[]
                          cellIndex:0
        cellIndexAccessibilityLabel:@""
             showAutofillFormButton:NO
                     credentialType:ManualFillCredentialType::kPassword];
  UILabel* label1 = [passwordCell valueForKey:@"siteNameLabel"];
  EXPECT_FALSE([label1.attributedText.string containsString:@"Password"]);
  EXPECT_FALSE([label1.attributedText.string containsString:@"Passkey"]);
}
