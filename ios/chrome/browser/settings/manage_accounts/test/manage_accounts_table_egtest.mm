// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>

#import "base/ios/ios_util.h"
#import "base/test/ios/wait_util.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/authentication/test/signin_matchers.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_feature.h"
#import "ios/chrome/browser/settings/manage_accounts/public/manage_accounts_table_view_controller_constants.h"
#import "ios/chrome/browser/settings/manage_sync/public/manage_sync_settings_constants.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/test_constants.h"
#import "ios/chrome/browser/signin/model/test_constants_utils.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_matchers_app_interface.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "ui/base/l10n/l10n_util.h"

using chrome_test_util::SettingsDoneButton;
using chrome_test_util::SettingsSignInRowMatcher;

// Integration tests using the Account Settings screen.
@interface ManageAccountsTableTestCase : ChromeTestCase
@end

@implementation ManageAccountsTableTestCase

- (void)tearDownHelper {
  [ChromeEarlGrey clearFakeSyncServerData];
  [super tearDownHelper];
}

// Tests that the Accounts list screen is correctly popped if the signed in
// account is removed.
- (void)testPopUpAccountsListViewOnSignOut {
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];

  // Sign In identity, then open the Sync Settings.
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  [SigninEarlGreyUI openManageAccountsFromSettings];

  // Forget fakeIdentity, screens should be popped back to the Main Settings.
  [ChromeEarlGreyUI waitForAppToIdle];
  [SigninEarlGrey forgetFakeIdentity:fakeIdentity];
  [ChromeEarlGreyUI waitForAppToIdle];

  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:SettingsSignInRowMatcher()];
  [SigninEarlGrey verifySignedOut];

  [[EarlGrey selectElementWithMatcher:SettingsDoneButton()]
      performAction:grey_tap()];
}

// Tests that the Accounts list screen is correctly reloaded when one of
// the non-primary account is removed.
- (void)testReloadOnRemoveSecondaryAccount {
  FakeSystemIdentity* fakeIdentity1 = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* fakeIdentity2 = [FakeSystemIdentity fakeIdentity2];
  [SigninEarlGrey addFakeIdentity:fakeIdentity2];

  // Sign In fakeIdentity, then open the Account Settings.
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity1];
  [SigninEarlGreyUI openManageAccountsFromSettings];

  [SigninEarlGrey forgetFakeIdentity:fakeIdentity2];

  // Check that fakeIdentity2 isn't available anymore on the Accounts list.
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(grey_accessibilityLabel(
                                              fakeIdentity2.userEmail),
                                          grey_sufficientlyVisible(), nil)]
      assertWithMatcher:grey_nil()];

  // Check fakeIdentity1 is still signed-in.
  [SigninEarlGrey verifySignedInWithFakeIdentity:fakeIdentity1];

  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kSettingsAccountsTableViewDoneButtonId)]
      performAction:grey_tap()];
}

- (void)testReloadOnRemoveSecondaryAccountInOtherProfile {
  FakeSystemIdentity* fakeIdentity1 = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* fakeManagedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:fakeManagedIdentity];

  // Sign In fakeIdentity1, then open the Account Settings.
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity1];
  [SigninEarlGreyUI openManageAccountsFromSettings];

  // Ensure both identities show up.
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(grey_accessibilityLabel(
                                              fakeIdentity1.userEmail),
                                          grey_text(fakeIdentity1.userEmail),
                                          grey_sufficientlyVisible(), nil)]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   grey_accessibilityLabel(
                                       fakeManagedIdentity.userEmail),
                                   grey_text(fakeManagedIdentity.userEmail),
                                   grey_sufficientlyVisible(), nil)]
      assertWithMatcher:grey_notNil()];

  // Remove the identity that belongs to another profile.
  [SigninEarlGrey forgetFakeIdentity:fakeManagedIdentity];

  // Forgetting an identity is asynchronous and not tracked by EarlGrey, so
  // wait for the table to reload without `fakeManagedIdentity`.
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_allOf(grey_accessibilityLabel(fakeManagedIdentity.userEmail),
                     grey_text(fakeManagedIdentity.userEmail),
                     grey_sufficientlyVisible(), nil)];

  // Check that fakeIdentity1 is still there.
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(grey_accessibilityLabel(
                                              fakeIdentity1.userEmail),
                                          grey_text(fakeIdentity1.userEmail),
                                          grey_sufficientlyVisible(), nil)]
      assertWithMatcher:grey_notNil()];

  // Check fakeIdentity1 is still signed-in.
  [SigninEarlGrey verifySignedInWithFakeIdentity:fakeIdentity1];

  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kSettingsAccountsTableViewDoneButtonId)]
      performAction:grey_tap()];
}

// Tests that the Account Settings screen is popped and the user signed out
// when the primary account is removed.
- (void)testSignOutOnRemovePrimaryAccount {
  FakeSystemIdentity* fakeIdentity1 = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* fakeIdentity2 = [FakeSystemIdentity fakeIdentity2];
  [SigninEarlGrey addFakeIdentity:fakeIdentity2];

  // Sign In `fakeIdentity1`, then open the Account Settings.
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity1];
  [SigninEarlGreyUI openManageAccountsFromSettings];

  // Tap on Remove fakeIdentity1 button.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              [kSettingsAccountsRemoveAccountButtonAccessibilityIdentifier
                  stringByAppendingString:fakeIdentity1.userEmail])]
      performAction:grey_tap()];

  // Tap on fakeIdentity1 confirm remove button.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                          IDS_IOS_REMOVE_ACCOUNT_LABEL)];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                     IDS_IOS_REMOVE_ACCOUNT_LABEL)] performAction:grey_tap()];

  // Forgetting the identity and the resulting sign-out are asynchronous and not
  // tracked by EarlGrey, so wait for the sign-out first.
  [SigninEarlGrey verifySignedOut];

  // The sign-out has already triggered closing the account settings screen, so
  // only wait for its dismissal and pop animations to finish, allowing extra
  // time for the Main Settings screen to be shown.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:SettingsSignInRowMatcher()
                                  timeout:base::test::ios::
                                              kWaitForActionTimeout];

  [[EarlGrey selectElementWithMatcher:SettingsDoneButton()]
      performAction:grey_tap()];
}

// Tests that the Manage Accounts screen is dismissed and the user is signed out
// when the primary account is removed from the Manage Accounts dialog opened
// directly from the web.
- (void)testDismissOnRemovePrimaryAccountFromWebManageAccounts {
  FakeSystemIdentity* fakeIdentity1 = [FakeSystemIdentity fakeIdentity1];

  // Sign in `fakeIdentity1`, then trigger the Manage Accounts dialog as from
  // the web.
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity1];
  [SigninEarlGrey triggerManageAccountsDialog];
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:
          grey_accessibilityID(kSettingsEditAccountListTableViewId)];

  // Tap on the remove `fakeIdentity1` button.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              [kSettingsAccountsRemoveAccountButtonAccessibilityIdentifier
                  stringByAppendingString:fakeIdentity1.userEmail])]
      performAction:grey_tap()];

  // Tap on the confirm remove button.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                          IDS_IOS_REMOVE_ACCOUNT_LABEL)];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                     IDS_IOS_REMOVE_ACCOUNT_LABEL)] performAction:grey_tap()];

  // Check that the Manage Accounts dialog is dismissed and the user is signed
  // out.
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(kSettingsEditAccountListTableViewId)];
  [SigninEarlGrey verifySignedOut];
}

// Tests opening the remove identity confirmation dialog once, and cancel the
// dialog. Then we open the remove identity confirmation dialog to remove the
// identity. And finally the remove identity confirmation dialog is opened a
// third time to remove a second identity.
// The goal of this test is to confirm the dialog can be opened several times.
- (void)testRemoveAccountSeveralTime {
  FakeSystemIdentity* fakeIdentity1 = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* fakeIdentity2 = [FakeSystemIdentity fakeIdentity2];
  FakeSystemIdentity* fakeIdentity3 = [FakeSystemIdentity fakeIdentity3];
  [SigninEarlGrey addFakeIdentity:fakeIdentity2];
  [SigninEarlGrey addFakeIdentity:fakeIdentity3];

  // Sign In `fakeIdentity1`, then open the Account Settings.
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity1];
  [SigninEarlGreyUI openManageAccountsFromSettings];

  // Open the remove identity confirmation dialog for the first time.
  // Tap on Remove fakeIdentity1 button.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              [kSettingsAccountsRemoveAccountButtonAccessibilityIdentifier
                  stringByAppendingString:fakeIdentity1.userEmail])]
      performAction:grey_tap()];

  // Cancel it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                          IDS_IOS_REMOVE_ACCOUNT_LABEL)];
  if ([ChromeEarlGrey isIPadIdiom] || iOS26_OR_ABOVE()) {
    // There is no Cancel button on ipad and on newer iOS versions.
    [[EarlGrey
        selectElementWithMatcher:grey_allOf(grey_accessibilityID(
                                                @"PopoverDismissRegion"),
                                            grey_kindOfClassName(
                                                @"_UIPopoverDimmingView"),
                                            nil)]
        performAction:grey_tapAtPoint(CGPointMake(0, 0))];
  } else {
    [[EarlGrey
        selectElementWithMatcher:chrome_test_util::ActionSheetCancelButton()]
        performAction:grey_tap()];
  }
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:
                      chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                          IDS_IOS_REMOVE_ACCOUNT_LABEL)];

  // Open it a second time for `fakeIdentity2`, confirm removal.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              [kSettingsAccountsRemoveAccountButtonAccessibilityIdentifier
                  stringByAppendingString:fakeIdentity2.userEmail])]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                          IDS_IOS_REMOVE_ACCOUNT_LABEL)];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                     IDS_IOS_REMOVE_ACCOUNT_LABEL)] performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(
              [kSettingsAccountsRemoveAccountButtonAccessibilityIdentifier
                  stringByAppendingString:fakeIdentity2.userEmail])];

  // Open it a third time for `fakeIdentity3`, confirm removal.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              [kSettingsAccountsRemoveAccountButtonAccessibilityIdentifier
                  stringByAppendingString:fakeIdentity3.userEmail])]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                          IDS_IOS_REMOVE_ACCOUNT_LABEL)];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                     IDS_IOS_REMOVE_ACCOUNT_LABEL)] performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(
              [kSettingsAccountsRemoveAccountButtonAccessibilityIdentifier
                  stringByAppendingString:fakeIdentity3.userEmail])];
}

// Tests add account flow.
- (void)testAddAccount {
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];

  // Sign In identity, then open the Sync Settings.
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  [SigninEarlGreyUI openManageAccountsFromSettings];

  for (NSString* cancelButtonId in
           signin::FakeSystemIdentityManagerStaySignedOutButtons()) {
    // Tap on "Add Account".
    [[EarlGrey
        selectElementWithMatcher:
            grey_accessibilityID(kSettingsAccountsTableViewAddAccountCellId)]
        performAction:grey_tap()];
    // Checks the Fake authentication view is shown.
    [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                        grey_accessibilityID(kFakeAuthActivityViewIdentifier)];
    // Close the SSO view controller.
    id<GREYMatcher> matcher = grey_allOf(grey_accessibilityID(cancelButtonId),
                                         grey_sufficientlyVisible(), nil);
    [[EarlGrey selectElementWithMatcher:matcher] performAction:grey_tap()];
    [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:
                        grey_accessibilityID(kFakeAuthActivityViewIdentifier)];
  }

  [ChromeEarlGreyUI waitForAppToIdle];
}

@end
