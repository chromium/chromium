// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>

#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/signin/public/base/signin_switches.h"
#import "ios/chrome/browser/authentication/account_menu/public/account_menu_constants.h"
#import "ios/chrome/browser/authentication/test/separate_profiles_util.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/authentication/ui_bundled/cells/ai_subscription_chip_constants.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_storage_type.h"
#import "ios/chrome/browser/bookmarks/test/bookmark_earl_grey.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_constants.h"
#import "ios/chrome/browser/settings/google_services/public/google_services_settings_constants.h"
#import "ios/chrome/browser/settings/manage_accounts/public/manage_accounts_table_view_controller_constants.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/constants.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/test_constants.h"
#import "ios/chrome/browser/signin/model/test_constants_utils.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/testing/test_tag_registry.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

// The passphrase for the fake sync server.
NSString* const kPassphrase = @"hello";

// The primary identity.
FakeSystemIdentity* const kPrimaryIdentity = [FakeSystemIdentity fakeIdentity1];

FakeSystemIdentity* const kSecondaryIdentity =
    [FakeSystemIdentity fakeIdentity2];

FakeSystemIdentity* const kManagedIdentity1 =
    [FakeSystemIdentity fakeManagedIdentity];

FakeSystemIdentity* const kManagedIdentity2 =
    [FakeSystemIdentity identityWithEmail:@"foo2@google.com"];

// Matcher for the account menu.
id<GREYMatcher> accountMenuMatcher() {
  return grey_accessibilityID(kAccountMenuTableViewId);
}

// Matcher for the identity disc.
id<GREYMatcher> identityDiscMatcher() {
  return grey_accessibilityID(kNTPFeedHeaderIdentityDisc);
}

}  // namespace

// Integration tests using the Account Menu.
@interface AccountMenuTestCase : ChromeTestCase
@end

@implementation AccountMenuTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  if ([self isRunningTest:@selector(testUserActionableMDMErrorFlow)] ||
      [self isRunningTest:@selector(testNonActionableMDMErrorFlow)]) {
    config.features_enabled.push_back(
        switches::kHandleMdmErrorsForDasherAccounts);
  }
  config.features_enabled.push_back(kAiSubscriptionAvatarRingIOS);
  return config;
}

- (void)setUp {
  [super setUp];
  [SigninEarlGrey setUseFakeResponsesForProfileSeparationPolicyRequests];
  // Adding the sync passphrase must be done before signin due to limitation of
  // the fakes.
  [ChromeEarlGrey addSyncPassphrase:kPassphrase];
}

- (void)tearDownHelper {
  [SigninEarlGrey clearUseFakeResponsesForProfileSeparationPolicyRequests];
  [ChromeEarlGrey signOutAndClearIdentities];
  [super tearDownHelper];
}

// Select the identity disc particle.
- (void)selectIdentityDisc {
  [[EarlGrey selectElementWithMatcher:identityDiscMatcher()]
      performAction:grey_tap()];
}

// Select the identity disc particle and verify the account menu is displayed.
- (void)selectIdentityDiscAndVerify {
  [[EarlGrey selectElementWithMatcher:identityDiscMatcher()]
      performAction:grey_tap()];
  // Ensure the Account Menu is displayed.
  [[EarlGrey selectElementWithMatcher:accountMenuMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Asserts that there is no account menu.
- (void)assertAccountMenuIsNotShown {
  ConditionBlock wait_for_disappearance = ^{
    NSError* error;

    // Checking if collection view does not exist in the UI hierarchy.
    [[EarlGrey selectElementWithMatcher:accountMenuMatcher()]
        assertWithMatcher:grey_nil()
                    error:&error];

    return error == nil;
  };

  // The account menu fades with animation; wait for 5 seconds to ensure the
  // animation is completed.
  GREYAssert(base::test::ios::WaitUntilConditionOrTimeout(
                 base::Seconds(5), wait_for_disappearance),
             @"Account menu did not disappear.");
}

// Close the account menu.
- (void)closeAccountMenu {
  if ([ChromeEarlGrey isIPadIdiom]) {
    // There is no stop button on ipad.
    [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                            kAccountMenuCloseButtonId)]
        assertWithMatcher:grey_nil()];
    // Dismiss the menu by tapping on the identity disc particle.
    [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                            kNTPFeedHeaderIdentityDisc)]
        performAction:grey_tap()];
  } else {
    // Tap on the Close button.
    [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                            kAccountMenuCloseButtonId)]
        performAction:grey_tap()];
  }
}

#pragma mark - Test open and close

// Tests that the identity disc particle can be selected, and lead to opening
// the account menu.
TAG_SMOKE_TEST(AccountMenuTestCase, testViewAccountMenu);
- (void)testViewAccountMenu {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  // Select the identity disc particle.
  [self selectIdentityDiscAndVerify];
}

// Tests that the close button appears if and only if it’s not an ipad and that
// if it’s present it close the account menu.
- (void)testCloseButtonAccountMenu {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  [self selectIdentityDiscAndVerify];

  [self closeAccountMenu];

  // Verify the Account Menu is dismissed.
  [self assertAccountMenuIsNotShown];
}

// Test that the account menu can’t be opened when the user is signed out.
- (void)testNoAccountMenuWhenSignedOut {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  // Keep the identity but sign-out.
  [SigninEarlGrey signOut];
  [self selectIdentityDisc];
  [self assertAccountMenuIsNotShown];
}

// Tests that the account menu is not dismissed if the app was backgrounded.
- (void)testAccountMenuStaysIfAppBackgrounded {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  // Select the identity disc particle.
  [self selectIdentityDiscAndVerify];

  // Background then foreground the app.
  [[AppLaunchManager sharedManager] backgroundAndForegroundApp];

  // Ensure the Account Menu is still displayed.
  [[EarlGrey selectElementWithMatcher:accountMenuMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
}

#pragma mark - Test tapping on views

// Test the manage account menu entry opens the manage account view.
- (void)testManageAccount {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  [self selectIdentityDisc];
  // Tap on the Ellipsis button.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kAccountMenuSecondaryActionMenuButtonId)]
      performAction:grey_tap()];
  // Tap on Manage your account.
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(
              grey_text(l10n_util::GetNSString(
                  IDS_IOS_GOOGLE_ACCOUNT_SETTINGS_MANAGE_GOOGLE_ACCOUNT_ITEM)),
              grey_interactable(), nil)] performAction:grey_tap()];
  // Checks the Fake Account Detail View Controller is shown
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kFakeAccountDetailsViewIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Test the manage account menu entry opens the manage account view if the user
// needs to reauth.
- (void)testManageAccountReauth {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  [SigninEarlGrey
      setPersistentAuthErrorForAccount:CoreAccountId::FromGaiaId(
                                           kPrimaryIdentity.gaiaId)];
  [self selectIdentityDisc];
  // Tap on the Ellipsis button.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kAccountMenuSecondaryActionMenuButtonId)]
      performAction:grey_tap()];
  // Tap on Manage your account.
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(
              grey_text(l10n_util::GetNSString(
                  IDS_IOS_GOOGLE_ACCOUNT_SETTINGS_MANAGE_GOOGLE_ACCOUNT_ITEM)),
              grey_interactable(), nil)] performAction:grey_tap()];

  // Confirm the fake reauthentication dialog.
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   grey_accessibilityID(
                                       kFakeAuthAddAccountButtonIdentifier),
                                   grey_sufficientlyVisible(), nil)]
      performAction:grey_tap()];
  // Checks the Fake Account Detail View Controller is shown
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kFakeAccountDetailsViewIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests the edit accounts menu entry opens the edit account list view.
- (void)testEditAccountsList {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  [self selectIdentityDisc];
  // Tap on the Ellipsis button.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kAccountMenuSecondaryActionMenuButtonId)]
      performAction:grey_tap()];
  // Tap on "Manage accounts on this device".
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   grey_text(l10n_util::GetNSString(
                                       IDS_IOS_ACCOUNT_MENU_EDIT_ACCOUNT_LIST)),
                                   grey_interactable(), nil)]
      performAction:grey_tap()];
  // Checks the account settings is shown
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kSettingsEditAccountListTableViewId)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Checks that "done" close the view.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kSettingsAccountsTableViewDoneButtonId)]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kSettingsEditAccountListTableViewId)]
      assertWithMatcher:grey_nil()];
}

// Tests that the sign out button actually signs out and the account menu view
// is closed, from a personal account.
TAG_SMOKE_TEST(AccountMenuTestCase, testSignOut);
- (void)testSignOut {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  [self selectIdentityDisc];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kAccountMenuSignoutButtonId)]
      performAction:grey_tap()];
  [SigninEarlGrey verifySignedOut];
  [self assertAccountMenuIsNotShown];
}

// Tests that the sign out button actually signs out and the account menu view
// is closed, from a managed account.
- (void)testSignOutFromManaged {
  [SigninEarlGrey
      signinWithFakeManagedIdentityInPersonalProfile:kManagedIdentity1];
  [self selectIdentityDisc];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kAccountMenuSignoutButtonId)]
      performAction:grey_tap()];
  [SigninEarlGrey verifySignedOut];
  [self assertAccountMenuIsNotShown];
}

// Tests that the add account button opens the add account view.
- (void)testAddAccount {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  [self selectIdentityDisc];
  for (NSString* cancelButtonId in
           signin::FakeSystemIdentityManagerStaySignedOutButtons()) {
    [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                            kAccountMenuAddAccountButtonId)]
        performAction:grey_tap()];
    // Checks the Fake authentication view is shown
    [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                        grey_accessibilityID(kFakeAuthActivityViewIdentifier)];
    // Close the SSO view controller.
    id<GREYMatcher> matcher = grey_allOf(grey_accessibilityID(cancelButtonId),
                                         grey_sufficientlyVisible(), nil);
    [[EarlGrey selectElementWithMatcher:matcher] performAction:grey_tap()];
    // Make sure the SSO view controller is fully removed before the next
    // iteration or before ending the test.
    [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:
                        grey_accessibilityID(kFakeAuthActivityViewIdentifier)];
    [ChromeEarlGreyUI waitForAppToIdle];
  }

  // TODO(crbug.com/41493423): Check whether the Add Account or Account Menu
  // should be logged as Signin started histogram.
}

// Tests the enter passphrase button.
- (void)testAddPassphrase {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  // Encrypt synced data with a passphrase to enable passphrase encryption for
  // the signed in account.
  [self selectIdentityDisc];
  // Check the error button is displayed.
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      grey_accessibilityID(kAccountMenuErrorActionButtonId)];
  // Tap on it
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kAccountMenuErrorActionButtonId)]
      performAction:grey_tap()];
  // Verify that the passphrase view was opened.
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:
          grey_accessibilityID(
              kSyncEncryptionPassphraseTableViewAccessibilityIdentifier)];
  // Enter the passphrase.
  [SigninEarlGreyUI submitSyncPassphrase:kPassphrase];
  // Entering the passphrase closes the view.
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(
              kSyncEncryptionPassphraseTableViewAccessibilityIdentifier)];
  // Check the error button disappeared.
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_allOf(grey_accessibilityID(kAccountMenuErrorActionButtonId),
                     grey_sufficientlyVisible(), nil)];
}

// Tests that tapping on the secondary account button causes the primary account
// to be changed and the account menu view to be closed.
- (void)testSwitch {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  [SigninEarlGrey addFakeIdentity:kSecondaryIdentity];
  [self selectIdentityDisc];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kAccountMenuSecondaryAccountButtonId)]
      performAction:grey_tap()];

  [SigninEarlGreyUI
      dismissSigninConfirmationSnackbarForIdentity:kSecondaryIdentity
                                     assertVisible:YES];
  [SigninEarlGrey verifySignedInWithFakeIdentity:kSecondaryIdentity];
  [self assertAccountMenuIsNotShown];
}

// Tests that tapping on an account button causes the managed account to sign
// out with a sign-out confirmation dialog.
- (void)testSwitchFromManagedAccount {
  [SigninEarlGrey
      signinWithFakeManagedIdentityInPersonalProfile:kManagedIdentity1];
  [ChromeEarlGreyUI waitForAppToIdle];
  [SigninEarlGrey addFakeIdentity:kPrimaryIdentity];
  [self selectIdentityDisc];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kAccountMenuSecondaryAccountButtonId)]
      performAction:grey_tap()];

  // Wait for profile switching and capability fetching to settle.
  base::test::ios::SpinRunLoopWithMinDelay(base::Milliseconds(500));

  [SigninEarlGrey verifySignedInWithFakeIdentity:kPrimaryIdentity];
  [SigninEarlGreyUI
      dismissSigninConfirmationSnackbarForIdentity:kPrimaryIdentity
                                     assertVisible:YES];
  [self assertAccountMenuIsNotShown];
}

// Tests that tapping on a managed account button causes the primary account
// to be changed and the account menu view to be closed after showing managed
// account sign-in dialog.
- (void)testSwitchToManagedAccount {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  [SigninEarlGrey addFakeIdentity:kManagedIdentity1];
  [self selectIdentityDisc];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kAccountMenuSecondaryAccountButtonId)]
      performAction:grey_tap()];

  WaitForEnterpriseOnboardingScreen();

  // Tap on Continue button to acknowledge signing in with a managed account.
  [[EarlGrey selectElementWithMatcher:
                 grey_allOf(grey_text(l10n_util::GetNSString(
                                IDS_IOS_ENTERPRISE_PROFILE_CREATION_CONTINUE)),
                            grey_interactable(), nil)]
      performAction:grey_tap()];

  // Dismiss the history sync screen.
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];
  [SigninEarlGreyUI
      dismissSigninConfirmationSnackbarForIdentity:kManagedIdentity1
                                     assertVisible:YES];
  [SigninEarlGrey verifySignedInWithFakeIdentity:kManagedIdentity1];
  [self assertAccountMenuIsNotShown];
}

- (void)testSwitchFromManagedAccountToManagedAccount {
  [SigninEarlGrey
      signinWithFakeManagedIdentityInPersonalProfile:kManagedIdentity1];
  [ChromeEarlGreyUI waitForAppToIdle];
  [SigninEarlGrey addFakeIdentity:kManagedIdentity2];
  [self selectIdentityDisc];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kAccountMenuSecondaryAccountButtonId)]
      performAction:grey_tap()];

  WaitForEnterpriseOnboardingScreen();

  // Tap on Continue button to acknowledge signing in with a managed account.
  [[EarlGrey selectElementWithMatcher:
                 grey_allOf(grey_text(l10n_util::GetNSString(
                                IDS_IOS_ENTERPRISE_PROFILE_CREATION_CONTINUE)),
                            grey_interactable(), nil)]
      performAction:grey_tap()];

  // Dismiss the history sync screen.
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  [SigninEarlGreyUI
      dismissSigninConfirmationSnackbarForIdentity:kManagedIdentity2
                                     assertVisible:YES];
  [self assertAccountMenuIsNotShown];
  [SigninEarlGrey verifySignedInWithFakeIdentity:kManagedIdentity2];
}

// Tests remove account from the edit accounts menu.
- (void)testEditAccountsListRemoveAccount {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  [self selectIdentityDisc];
  // Tap on the Ellipsis button.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kAccountMenuSecondaryActionMenuButtonId)]
      performAction:grey_tap()];
  // Tap on "Manage accounts on this device".
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   grey_text(l10n_util::GetNSString(
                                       IDS_IOS_ACCOUNT_MENU_EDIT_ACCOUNT_LIST)),
                                   grey_interactable(), nil)]
      performAction:grey_tap()];
  // Checks the account settings is shown
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kSettingsEditAccountListTableViewId)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Tap on Remove kPrimaryIdentity button.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              [kSettingsAccountsRemoveAccountButtonAccessibilityIdentifier
                  stringByAppendingString:kPrimaryIdentity.userEmail])]
      performAction:grey_tap()];

  // Tap on kPrimaryIdentity confirm remove button.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                     IDS_IOS_REMOVE_ACCOUNT_LABEL)] performAction:grey_tap()];

  [SigninEarlGrey verifySignedOut];

  // Verify the Account Menu is dismissed.
  [self assertAccountMenuIsNotShown];
}

// Tests remove managed account from the edit accounts menu.
- (void)testEditAccountsListRemoveManagedAccount {
  [SigninEarlGrey
      signinWithFakeManagedIdentityInPersonalProfile:kManagedIdentity1];
  [self selectIdentityDisc];
  // Tap on the Ellipsis button.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kAccountMenuSecondaryActionMenuButtonId)]
      performAction:grey_tap()];
  // Tap on Edit account list.
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   grey_text(l10n_util::GetNSString(
                                       IDS_IOS_ACCOUNT_MENU_EDIT_ACCOUNT_LIST)),
                                   grey_interactable(), nil)]
      performAction:grey_tap()];
  // Checks the account settings is shown
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kSettingsEditAccountListTableViewId)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Tap on Remove kManagedIdentity1 button.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              [kSettingsAccountsRemoveAccountButtonAccessibilityIdentifier
                  stringByAppendingString:kManagedIdentity1.userEmail])]
      performAction:grey_tap()];

  // Tap on kManagedIdentity1 confirm remove button.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                     IDS_IOS_REMOVE_ACCOUNT_LABEL)] performAction:grey_tap()];

  [SigninEarlGrey verifySignedOut];

  // Verify the Account Menu is dismissed.
  [self assertAccountMenuIsNotShown];
}

// Tests the MDM error resolution flow in the account menu.
- (void)testUserActionableMDMErrorFlow {
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];

  // Set the MDM error.
  [SigninEarlGrey setMDMErrorForIdentity:fakeIdentity userActionable:YES];

  [self selectIdentityDisc];

  // Verify the error message is visible.
  id<GREYMatcher> errorMatcher = grey_text(l10n_util::GetNSString(
      IDS_IOS_IDENTITY_ERROR_INFOBAR_DEVICE_MANAGEMENT_SERVICES_UNAVAILABLE_MESSAGE));
  [[EarlGrey selectElementWithMatcher:errorMatcher]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Reset the MDM notification status.
  [SigninEarlGrey resetMDMNotificationDisplayed];

  // Tap "Fix Now".
  id<GREYMatcher> fixNowMatcher = grey_text(l10n_util::GetNSString(
      IDS_IOS_IDENTITY_ERROR_INFOBAR_DEVICE_MANAGEMENT_REQUIRED_FIX_NOW_BUTTON));
  [[EarlGrey selectElementWithMatcher:fixNowMatcher] performAction:grey_tap()];

  // Verify that the MDM dialog was requested.
  [SigninEarlGrey waitForMDMNotificationDisplayed];

  // Resolve the error and verify the error UI is dismissed.
  [SigninEarlGrey resetMDMNotificationDisplayed];
  [SigninEarlGrey clearMDMErrorForIdentity:fakeIdentity];
  [[EarlGrey selectElementWithMatcher:errorMatcher]
      assertWithMatcher:grey_notVisible()];
  GREYAssertFalse([SigninEarlGrey wasMDMNotificationDisplayed],
                  @"MDM dialog should not be shown.");

  [self closeAccountMenu];
  [self assertAccountMenuIsNotShown];
}

// Tests the non-actionable MDM error resolution flow in the account menu.
- (void)testNonActionableMDMErrorFlow {
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];

  // Set the MDM error.
  [SigninEarlGrey setMDMErrorForIdentity:fakeIdentity userActionable:NO];

  [self selectIdentityDisc];

  // Verify the error message is visible.
  id<GREYMatcher> errorMatcher = grey_text(l10n_util::GetNSString(
      IDS_IOS_IDENTITY_ERROR_INFOBAR_DEVICE_MANAGEMENT_SERVICES_UNAVAILABLE_MESSAGE));
  [[EarlGrey selectElementWithMatcher:errorMatcher]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Reset the MDM notification status.
  [SigninEarlGrey resetMDMNotificationDisplayed];

  // Tap "Learn More".
  id<GREYMatcher> learnMoreMatcher = grey_text(l10n_util::GetNSString(
      IDS_IOS_IDENTITY_ERROR_INFOBAR_DEVICE_MANAGEMENT_REQUIRED_LEARN_MORE_BUTTON));
  [[EarlGrey selectElementWithMatcher:learnMoreMatcher]
      performAction:grey_tap()];

  // Verify that the MDM dialog was requested.
  [SigninEarlGrey waitForMDMNotificationDisplayed];

  // Resolve the error and verify the error UI is dismissed.
  [SigninEarlGrey resetMDMNotificationDisplayed];
  [SigninEarlGrey clearMDMErrorForIdentity:fakeIdentity];
  [[EarlGrey selectElementWithMatcher:errorMatcher]
      assertWithMatcher:grey_notVisible()];
  GREYAssertFalse([SigninEarlGrey wasMDMNotificationDisplayed],
                  @"MDM dialog should not be shown.");

  [self closeAccountMenu];
  [self assertAccountMenuIsNotShown];
}

// Tests that tapping the AI Tier Ring and AI subscription chip
// does not appear in case of error. That they appear when the error is
// resolved. Test that tapping the AI subscription chip logs the correct metric.
// Test that the ring and chip disappear if the user lose the tier.
- (void)testTapAISubscriptionChipLogsMetric {
  // Sign in.
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];

  // Set the AI subscription tier user preference to 1.
  [ChromeEarlGrey setIntegerValue:1 forUserPref:"sync.ai_subscription_tier"];
  [self addTeardownBlock:^{
    [ChromeEarlGrey setIntegerValue:0 forUserPref:"sync.ai_subscription_tier"];
  }];

  // Open the account menu.
  [self selectIdentityDiscAndVerify];

  // Verify that the AI Tier avatar ring and subscription chip are not displayed
  // due to the sync error.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kPremiumAvatarRingAccessibilityIdentifier)]
      assertWithMatcher:grey_nil()];
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(kAISubscriptionChipId)]
      assertWithMatcher:grey_nil()];

  // Tap on the error button to open the passphrase dialog.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kAccountMenuErrorActionButtonId)]
      performAction:grey_tap()];

  // Verify that the passphrase view was opened.
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:
          grey_accessibilityID(
              kSyncEncryptionPassphraseTableViewAccessibilityIdentifier)];

  // Submit the passphrase.
  [SigninEarlGreyUI submitSyncPassphrase:kPassphrase];

  // Wait for the passphrase dialog to disappear and the error button to be
  // gone.
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_allOf(grey_accessibilityID(kAccountMenuErrorActionButtonId),
                     grey_sufficientlyVisible(), nil)];

  // Set up the user action tester.
  NSError* error = [MetricsAppInterface setupUserActionTester];
  chrome_test_util::GREYAssertErrorNil(error,
                                       @"Failed to setup user action tester");
  [self addTeardownBlock:^{
    NSError* releaseError = [MetricsAppInterface releaseUserActionTester];
    chrome_test_util::GREYAssertErrorNil(
        releaseError, @"Failed to release user action tester");
  }];

  // Match the subscription chip view and tap it.
  id<GREYMatcher> chipMatcher =
      grey_allOf(grey_accessibilityID(kAISubscriptionChipId),
                 grey_sufficientlyVisible(), nil);
  [[EarlGrey selectElementWithMatcher:chipMatcher] performAction:grey_tap()];

  // Verify that the user action was logged exactly once.
  error =
      [MetricsAppInterface expectCount:1
                         forUserAction:@"Signin_AccountMenu_SubscriptionChip"];
  chrome_test_util::GREYAssertErrorNil(
      error, @"Failed to log Signin_AccountMenu_SubscriptionChip user action");

  // Set the AI subscription tier user preference to 0 (losing the tier).
  [ChromeEarlGrey setIntegerValue:0 forUserPref:"sync.ai_subscription_tier"];

  // Verify that the AI Tier avatar ring and subscription chip disappear.
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(kPremiumAvatarRingAccessibilityIdentifier)];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:grey_accessibilityID(
                                                 kAISubscriptionChipId)];
}

// Tests that interrupting an in-flight account switch while the authentication
// error alert is displayed dismisses the alert cleanly and leaves the account
// menu usable afterward.
- (void)testInterruptAccountSwitchDuringErrorAlert {
  // Clear the passphrase set by `-setUp` so sync activates and local account
  // bookmarks trigger the unsynced-data confirmation dialog.
  [ChromeEarlGrey clearFakeSyncServerData];

  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  [SigninEarlGrey addFakeIdentity:kSecondaryIdentity];

  [BookmarkEarlGrey waitForBookmarkModelLoaded];
  [self addTeardownBlock:^{
    [ChromeEarlGrey connectFakeSyncServerNetwork];
    [BookmarkEarlGrey clearBookmarks];
  }];
  [ChromeEarlGrey disconnectFakeSyncServerNetwork];
  [BookmarkEarlGrey addBookmarkWithTitle:@"foo"
                                     URL:@"https://www.foo.com"
                               inStorage:BookmarkStorageType::kAccount];

  [self selectIdentityDiscAndVerify];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kAccountMenuSecondaryAccountButtonId)]
      performAction:grey_tap()];

  // Wait for the unsynced-data confirmation alert, remove the target identity,
  // and continue so `AuthenticationFlow` displays the authentication error
  // alert.
  id<GREYMatcher> switchAndDeleteButton =
      grey_allOf(chrome_test_util::AlertAction(l10n_util::GetNSString(
                     IDS_IOS_DATA_NOT_UPLOADED_SWITCH_DIALOG_BUTTON)),
                 grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:switchAndDeleteButton];
  [SigninEarlGrey forgetFakeIdentity:kSecondaryIdentity];
  [[EarlGrey selectElementWithMatcher:switchAndDeleteButton]
      performAction:grey_tap()];

  id<GREYMatcher> errorAlertTitle =
      chrome_test_util::StaticTextWithAccessibilityLabelId(
          IDS_IOS_SYNC_AUTHENTICATION_ERROR_ALERT_VIEW_TITLE);
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:errorAlertTitle];

  // Interrupt the account menu by opening an external URL while the error alert
  // is presented.
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL expectedURL = self.testServer->GetURL("/echo");
  [ChromeEarlGrey
      simulateExternalAppURLOpeningAndWaitUntilOpenedWithGURL:expectedURL];

  [[EarlGrey selectElementWithMatcher:errorAlertTitle]
      assertWithMatcher:grey_nil()];
  [self assertAccountMenuIsNotShown];
  [SigninEarlGrey verifySignedInWithFakeIdentity:kPrimaryIdentity];

  // Verify the account menu can still be opened cleanly after interruption.
  [ChromeEarlGrey openNewTab];
  [self selectIdentityDiscAndVerify];
}

// Tests that closing a window while an account switch is in progress interrupts
// the authentication flow cleanly without crashing the remaining window.
- (void)testCloseWindowDuringAccountSwitch {
  if (![ChromeEarlGrey areMultipleWindowsSupported]) {
    EARL_GREY_TEST_DISABLED(@"Multiple windows can't be opened.");
  }

  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  [SigninEarlGrey addFakeIdentity:kManagedIdentity1];

  // Start switching to a managed account in the first window so the flow pauses
  // on the enterprise onboarding confirmation screen.
  [self selectIdentityDiscAndVerify];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kAccountMenuSecondaryAccountButtonId)]
      performAction:grey_tap()];
  WaitForEnterpriseOnboardingScreen();

  // Open a second window so closing the first window leaves Chrome running.
  [ChromeEarlGrey openNewWindow];
  [ChromeEarlGrey waitUntilReadyWindowWithNumber:1];
  [ChromeEarlGrey waitForForegroundWindowCount:2];

  // Close the window where the account switch flow is still in flight.
  [ChromeEarlGrey closeWindowWithNumber:0];
  [ChromeEarlGrey waitForForegroundWindowCount:1];
  [EarlGrey setRootMatcherForSubsequentInteractions:nil];

  // Removing the managed identity exercises any leaked observers from the
  // closed window.
  [SigninEarlGrey forgetFakeIdentity:kManagedIdentity1];
  [ChromeEarlGreyUI waitForAppToIdle];

  [SigninEarlGrey verifySignedInWithFakeIdentity:kPrimaryIdentity];
  [self selectIdentityDiscAndVerify];
}

@end
