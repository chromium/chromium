// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/manage_accounts/ui/manage_accounts_table_view_controller.h"

#import <CoreGraphics/CoreGraphics.h>
#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/functional/callback_helpers.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/sync/test/test_sync_service.h"
#import "components/variations/scoped_variations_ids_provider.h"
#import "google_apis/gaia/core_account_id.h"
#import "ios/chrome/browser/settings/manage_accounts/coordinator/manage_accounts_mediator.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_item.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller_test.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"

class ManageAccountsTableViewControllerTest
    : public LegacyChromeTableViewControllerTest {
 public:
  ManageAccountsTableViewControllerTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    browser_ = std::make_unique<TestBrowser>(profile_);
  }

  LegacyChromeTableViewController* InstantiateController() override {
    ManageAccountsMediator* mediator = [[ManageAccountsMediator alloc]
        initWithAccountManagerService:account_manager_service()
                          authService:authentication_service()
                      identityManager:identity_manager()];

    ManageAccountsTableViewController* controller =
        [[ManageAccountsTableViewController alloc]
            initWithOfferSignout:show_signout_button_];

    mediator.consumer = controller;
    controller.modelIdentityDataSource = mediator;
    mediator_ = mediator;

    return controller;
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    show_signout_button_ = NO;
    browser_.reset();
    profile_ = nullptr;
    LegacyChromeTableViewControllerTest::TearDown();
  }

  // Identity Services
  signin::IdentityManager* identity_manager() {
    return IdentityManagerFactory::GetForProfile(profile_);
  }

  AuthenticationService* authentication_service() {
    return AuthenticationServiceFactory::GetForProfile(profile_);
  }

  FakeSystemIdentityManager* fake_system_identity_manager() {
    return FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager());
  }

  ChromeAccountManagerService* account_manager_service() {
    return ChromeAccountManagerServiceFactory::GetForProfile(profile_);
  }

  void showSignoutButton() { show_signout_button_ = YES; }

 private:
  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::MainThreadType::IO};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  std::unique_ptr<Browser> browser_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  ManageAccountsMediator* mediator_;
  BOOL show_signout_button_ = NO;
};

// Tests that a sign out button is added.
TEST_F(ManageAccountsTableViewControllerTest, OfferSignOut) {
  showSignoutButton();
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  fake_system_identity_manager()->AddIdentity(fake_identity);

  // Simulates a credential reload.
  authentication_service()->SignIn(fake_identity,
                                   signin_metrics::AccessPoint::kSettings);
  fake_system_identity_manager()->FireSystemIdentityReloaded();

  CreateController();
  CheckController();

  EXPECT_EQ(3, NumberOfSections());
}

// Tests that a sign out button is not added.
TEST_F(ManageAccountsTableViewControllerTest, ShouldNotOfferSignOut) {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  fake_system_identity_manager()->AddIdentity(fake_identity);

  // Simulates a credential reload.
  authentication_service()->SignIn(fake_identity,
                                   signin_metrics::AccessPoint::kSettings);
  fake_system_identity_manager()->FireSystemIdentityReloaded();

  CreateController();
  CheckController();

  EXPECT_EQ(2, NumberOfSections());
}

// Tests that the remove account button's accessibility label includes the
// account's email address.
TEST_F(ManageAccountsTableViewControllerTest,
       RemoveAccountButtonAccessibilityLabel) {
  FakeSystemIdentity* fake_identity1 = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* fake_identity2 = [FakeSystemIdentity fakeIdentity2];
  fake_system_identity_manager()->AddIdentity(fake_identity1);
  fake_system_identity_manager()->AddIdentity(fake_identity2);

  authentication_service()->SignIn(fake_identity1,
                                   signin_metrics::AccessPoint::kSettings);
  fake_system_identity_manager()->FireSystemIdentityReloaded();

  CreateController();
  CheckController();

  ASSERT_EQ(3, NumberOfSections());

  NSString* expected_primary_label = l10n_util::GetNSStringF(
      IDS_IOS_REMOVE_GOOGLE_ACCOUNT_ACCESSIBILITY_LABEL,
      base::SysNSStringToUTF16(fake_identity1.userEmail));
  TableViewTextItem* primary_remove_item =
      base::apple::ObjCCastStrict<TableViewTextItem>(GetTableViewItem(0, 1));
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_REMOVE_GOOGLE_ACCOUNT_TITLE),
              primary_remove_item.text);
  EXPECT_NSEQ(expected_primary_label, primary_remove_item.accessibilityLabel);

  NSString* expected_secondary_label = l10n_util::GetNSStringF(
      IDS_IOS_REMOVE_GOOGLE_ACCOUNT_ACCESSIBILITY_LABEL,
      base::SysNSStringToUTF16(fake_identity2.userEmail));
  TableViewTextItem* secondary_remove_item =
      base::apple::ObjCCastStrict<TableViewTextItem>(GetTableViewItem(1, 1));
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_REMOVE_GOOGLE_ACCOUNT_TITLE),
              secondary_remove_item.text);
  EXPECT_NSEQ(expected_secondary_label,
              secondary_remove_item.accessibilityLabel);

  constexpr CGRect kTableViewFrame = {{0, 0}, {320, 480}};
  controller().tableView.frame = kTableViewFrame;
  [controller().tableView layoutIfNeeded];

  UITableViewCell* primary_remove_cell = [controller().tableView
      cellForRowAtIndexPath:[NSIndexPath indexPathForRow:1 inSection:0]];
  ASSERT_NE(nil, primary_remove_cell);
  EXPECT_NSEQ(expected_primary_label, primary_remove_cell.accessibilityLabel);

  UITableViewCell* secondary_remove_cell = [controller().tableView
      cellForRowAtIndexPath:[NSIndexPath indexPathForRow:1 inSection:1]];
  ASSERT_NE(nil, secondary_remove_cell);
  EXPECT_NSEQ(expected_secondary_label,
              secondary_remove_cell.accessibilityLabel);
}

// Tests that the account cell is exposed as static text without button or
// not-enabled traits and cannot be highlighted or selected.
TEST_F(ManageAccountsTableViewControllerTest,
       AccountCellAccessibilityTraitsAndSelection) {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  fake_system_identity_manager()->AddIdentity(fake_identity);
  authentication_service()->SignIn(fake_identity,
                                   signin_metrics::AccessPoint::kSettings);

  CreateController();
  CheckController();

  constexpr CGRect kTableViewFrame = {{0, 0}, {320, 480}};
  controller().tableView.frame = kTableViewFrame;
  [controller().tableView layoutIfNeeded];
  NSIndexPath* account_index_path = [NSIndexPath indexPathForRow:0 inSection:0];
  NSIndexPath* remove_index_path = [NSIndexPath indexPathForRow:1 inSection:0];

  UITableViewCell* account_cell =
      [controller().tableView cellForRowAtIndexPath:account_index_path];
  ASSERT_NE(nil, account_cell);
  EXPECT_EQ(UIAccessibilityTraitStaticText, account_cell.accessibilityTraits);
  EXPECT_EQ(UITableViewCellSelectionStyleNone, account_cell.selectionStyle);
  EXPECT_FALSE([controller() tableView:controller().tableView
         shouldHighlightRowAtIndexPath:account_index_path]);
  EXPECT_TRUE([controller() tableView:controller().tableView
        shouldHighlightRowAtIndexPath:remove_index_path]);
  EXPECT_EQ(nil, [controller() tableView:controller().tableView
                     willSelectRowAtIndexPath:account_index_path]);
  EXPECT_NSEQ(remove_index_path,
              [controller() tableView:controller().tableView
                  willSelectRowAtIndexPath:remove_index_path]);
}
