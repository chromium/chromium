// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/strings/strcat.h"
#import "components/policy/core/browser/signin/profile_separation_policies.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "ios/chrome/browser/authentication/account_menu/public/account_menu_constants.h"
#import "ios/chrome/browser/authentication/test/separate_profiles_util.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/settings/manage_accounts/public/manage_accounts_table_view_controller_constants.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/earl_grey/test_switches.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

id<GREYMatcher> SeparateBrowsingDataCellMatcher() {
  return grey_accessibilityID(kKeepBrowsingDataSeparateCellId);
}

id<GREYMatcher> MergeBrowsingDataCellMatcher() {
  return grey_accessibilityID(kMergeBrowsingDataCellId);
}

id<GREYMatcher> ManagedProfileCreationSubtitleMergeByDefaultMatcher() {
  return grey_accessibilityLabel(l10n_util::GetNSString(
      IDS_IOS_ENTERPRISE_PROFILE_CREATION_ACCOUNT_KEEP_BROWSING_DATA_DESCRIPTION));
}

id<GREYMatcher> ManagedProfileCreationSubtitleMatcher() {
  return grey_accessibilityLabel(
      l10n_util::GetNSString(IDS_IOS_ENTERPRISE_PROFILE_CREATION_SUBTITLE));
}

id<GREYMatcher> ManagedProfileCreationDataMigrationDisabledSubtitleMatcher() {
  return grey_accessibilityLabel(l10n_util::GetNSString(
      IDS_IOS_ENTERPRISE_PROFILE_CREATION_ACCOUNT_KEEP_BROWSING_DATA_DISABLED_DESCRIPTION));
}

}  // namespace

@interface SeparateProfilesTestCase : ChromeTestCase
@end

@implementation SeparateProfilesTestCase

- (void)setUp {
  [super setUp];
  [SigninEarlGrey setUseFakeResponsesForProfileSeparationPolicyRequests];
  ClearHistorySyncPrefs();
}

- (void)tearDownHelper {
  [SigninEarlGrey clearUseFakeResponsesForProfileSeparationPolicyRequests];
  ClearHistorySyncPrefs();
  // Make sure any pending prefs changes are written to disk.
  [ChromeEarlGrey commitPendingUserPrefsWrite];
  [super tearDownHelper];
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];

  config.relaunch_policy = ForceRelaunchByCleanShutdown;

  return config;
}

- (void)relaunchWithIdentities:(NSArray<FakeSystemIdentity*>*)identities
               enabledFeatures:
                   (const std::vector<base::test::FeatureRef>&)enabled
              disabledFeatures:
                  (const std::vector<base::test::FeatureRef>&)disabled {
  // Before restarting, make sure any pending prefs changes are written to disk.
  [ChromeEarlGrey commitPendingUserPrefsWrite];

  AppLaunchConfiguration config = [self appConfigurationForTestCase];
  config.relaunch_policy = ForceRelaunchByCleanShutdown;
  config.features_enabled = enabled;
  config.features_disabled = disabled;
  config.additional_args.push_back(
      base::StrCat({"-", test_switches::kAddFakeIdentitiesAtStartup, "=",
                    [FakeSystemIdentity encodeIdentitiesToBase64:identities]}));
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];
}

// Tests that signing in from a signed out state with a managed account
// shows the enterprise onboarding only the first time and that by default
// existing browsing data is kept separate from the managed profile.
- (void)testSigninWithManagedAccountFromUnsignedStateSeparateData {
  NSString* originalProfileName = [ChromeEarlGrey currentProfileName];

  // Setup: There's 1 managed account. No account is signed in.
  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  // Switch to the managed account, and sign in with the managed account.
  TapIdentityDisc();
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Wait for enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();

  // Verifies that the subtitle is the right one.
  [[EarlGrey selectElementWithMatcher:ManagedProfileCreationSubtitleMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Open the browsing data management screen.
  OpenBrowsingDataManagementScreen();

  // Wait for the browsing data management screen.
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      BrowsingDataManagementScreenMatcher()];
  [[EarlGrey selectElementWithMatcher:BrowsingDataManagementScreenMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Browsing data kept separate by default.
  [[EarlGrey selectElementWithMatcher:SeparateBrowsingDataCellMatcher()]
      assertWithMatcher:grey_selected()];
  // Close the browsing data management screen by going back.
  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ManagedProfileCreationNavigationBarBackButton()]
      performAction:grey_tap()];

  // Wait for the browsing data management screen to disappear, and the
  // enterprise onboarding screen to appear again.
  WaitForEnterpriseOnboardingScreen();

  // We are still signed out before accepting enterprise management.
  [SigninEarlGrey verifySignedOut];

  // Confirm the enterprise onboarding screen.
  ConfirmEnterpriseOnboardingScreen();

  // Note: The profile switch happens here.

  // History sync screen: Decline the promo (irrelevant here), then dismiss the
  // signed-in snackbar shown after it. The snackbar can otherwise cover the
  // account menu's Sign out row (e.g. on folded iPhone Duo, where no App Bar
  // lifts it).
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];
  [SigninEarlGreyUI dismissSigninConfirmationSnackbarForIdentity:managedIdentity
                                                   assertVisible:YES];

  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];

  // We should be in a new managed profile.
  NSString* newProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert(![originalProfileName isEqualToString:newProfileName],
             @"Profile name should be changed");

  // Sign out - that should cause a switch back to the personal profile.
  SignoutFromAccountMenu();
  [ChromeEarlGrey waitForCurrentProfileName:originalProfileName];
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert([personalProfileName isEqualToString:originalProfileName],
             @"Profile name should be the personal one");

  // Sign in again.
  TapIdentityDisc();
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Wait for the profile to finish loading again.
  [ChromeEarlGrey waitForCurrentProfileName:newProfileName];

  // The user should be signed in without having to see the managed profile
  // onboarding a second time.
  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];
}

// Tests that signing in from a signed out state with a managed account
// shows the enterprise onboarding only the first time. And if the user
// decides to keep their existing data into the managed profile, the existing
// profile is converted.
- (void)testSigninWithManagedAccountFromUnsignedStateConvertsProfile {
  NSString* originalProfileName = [ChromeEarlGrey currentProfileName];

  // Setup: There's 1 managed account. No account is signed in.
  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  // Switch to the managed account, and sign in with the managed account.
  TapIdentityDisc();
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Wait for enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();
  // Verify that the subtitle is the right one.
  [[EarlGrey selectElementWithMatcher:ManagedProfileCreationSubtitleMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Open the browsing data management screen.
  OpenBrowsingDataManagementScreen();

  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      BrowsingDataManagementScreenMatcher()];

  [[EarlGrey selectElementWithMatcher:SeparateBrowsingDataCellMatcher()]
      assertWithMatcher:grey_selected()];
  // Select merging browsing data to convert the current profile into a managed
  // one.
  [[EarlGrey selectElementWithMatcher:MergeBrowsingDataCellMatcher()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:MergeBrowsingDataCellMatcher()]
      assertWithMatcher:grey_selected()];

  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ManagedProfileCreationNavigationBarBackButton()]
      performAction:grey_tap()];

  // Wait for the browsing data management screen to disappear, and the
  // enterprise onboarding screen to appear again.
  WaitForEnterpriseOnboardingScreen();

  // We are still signed out before accepting enterprise management.
  [SigninEarlGrey verifySignedOut];

  // Confirm the enterprise onboarding screen.
  ConfirmEnterpriseOnboardingScreen();

  // Note: The profile switch happens here.

  // History sync screen: Dismiss the signed-in snackbar, then decline the
  // promo (irrelevant here). The snackbar can otherwise cover the promo's
  // buttons (e.g. on folded iPhone Duo, where no App Bar lifts it).
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [SigninEarlGreyUI dismissSigninConfirmationSnackbarForIdentity:managedIdentity
                                                   assertVisible:YES];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];

  // We should still be in the same profile, now converted to be a managed
  // profile.
  NSString* newProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert([originalProfileName isEqualToString:newProfileName],
             @"Profile name should be unchanged");

  // Sign out - this should cause a switch back to the personal profile.
  SignoutFromAccountMenu();
  NSString* personalProfileName = [ChromeEarlGrey personalProfileName];
  [ChromeEarlGrey waitForCurrentProfileName:personalProfileName];
  GREYAssert(![personalProfileName isEqualToString:newProfileName],
             @"Profile name should be the personal one");

  // Sign in again
  TapIdentityDisc();
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Wait for the profile to finish loading again.
  [ChromeEarlGrey waitForCurrentProfileName:newProfileName];

  // The user should be signed in without having to see the managed profile
  // onboarding a second time.
  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];
}

// Tests that signing in from a signed out state with a managed account shows
// the enterprise onboarding only the first time. And the user cannot merge
// existing browsing data because it is disabled by policy.
- (void)testSigninWithManagedAccountFromUnsignedStateWithDataMigrationDisabled {
  NSString* originalProfileName = [ChromeEarlGrey currentProfileName];

  // Setup: There's 1 managed account. No account is signed in.
  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  // Browsing data migration is disabled by policy.
  [ChromeEarlGrey
      setIntegerValue:policy::ALWAYS_SEPARATE
          forUserPref:prefs::kProfileSeparationDataMigrationSettings];
  GREYAssertEqual(
      policy::ALWAYS_SEPARATE,
      [ChromeEarlGrey
          userIntegerPref:prefs::kProfileSeparationDataMigrationSettings],
      @"Profile separation data migration settings not properly set.");
  // It's enabled on account level, but the strictest value should apply.
  [SigninEarlGrey setPolicyResponseForNextProfileSeparationPolicyRequest:
                      policy::USER_OPT_IN];

  // Switch to the managed account, and sign in with the managed account.
  TapIdentityDisc();
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Wait for enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();

  // The data migration disabled message should be shown.
  [[EarlGrey selectElementWithMatcher:
                 ManagedProfileCreationDataMigrationDisabledSubtitleMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // We are still signed out before accepting enterprise management.
  [SigninEarlGrey verifySignedOut];

  // Confirm the enterprise onboarding screen.
  ConfirmEnterpriseOnboardingScreen();

  // Note: The profile switch happens here.

  // History sync screen: Decline the promo (irrelevant here), then dismiss the
  // signed-in snackbar shown after it. The snackbar can otherwise cover the
  // account menu's Sign out row (e.g. on folded iPhone Duo, where no App Bar
  // lifts it).
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];
  [SigninEarlGreyUI dismissSigninConfirmationSnackbarForIdentity:managedIdentity
                                                   assertVisible:YES];

  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];

  // We should be in a new managed profile.
  NSString* newProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert(![originalProfileName isEqualToString:newProfileName],
             @"Profile name should be unchanged");

  // Sign out - this should cause a switch back to the personal profile.
  SignoutFromAccountMenu();
  [ChromeEarlGrey waitForCurrentProfileName:originalProfileName];
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert([personalProfileName isEqualToString:originalProfileName],
             @"Profile name should be the personal one");

  // Sign in again.
  TapIdentityDisc();
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Wait for the profile to finish loading again.
  [ChromeEarlGrey waitForCurrentProfileName:newProfileName];

  // The user should be signed in without having to see the managed profile
  // onboarding a second time.
  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];
}

// Tests that signing in from a signed out state with a managed account shows
// the enterprise onboarding. And the user cannot merge existing browsing data
// because it is disabled by policy.
- (void)
    testSigninWithManagedAccountFromUnsignedStateWithDataMigrationDisabledOnAccount {
  // Setup: There's 1 managed account. No account is signed in.
  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  // Browsing data migration is disabled by policy.
  [SigninEarlGrey setPolicyResponseForNextProfileSeparationPolicyRequest:
                      policy::ALWAYS_SEPARATE];

  // Set device policy that enables migration, the most strict value should
  // apply.
  [ChromeEarlGrey
      setIntegerValue:policy::USER_OPT_OUT
          forUserPref:prefs::kProfileSeparationDataMigrationSettings];

  // Switch to the managed account, and sign in with the managed account.
  TapIdentityDisc();
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Wait for the enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();

  // The data migration disabled message should be shown.
  [[EarlGrey selectElementWithMatcher:
                 ManagedProfileCreationDataMigrationDisabledSubtitleMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // We are still signed out before accepting enterprise management.
  [SigninEarlGrey verifySignedOut];

  // Confirm the enterprise onboarding screen.
  ConfirmEnterpriseOnboardingScreen();

  // Note: The profile switch happens here.
  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];
}

// Tests that signing in from a signed out state with a managed account
// shows the enterprise onboarding only the first time and merging browsing data
// is suggested by policy.
- (void)testSigninWithManagedAccountFromUnsignedStateWithDataMergingSuggested {
  NSString* originalProfileName = [ChromeEarlGrey currentProfileName];

  // Setup: There's 1 managed account. No account is signed in.
  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  // Browsing data migration is suggested by policy.
  [ChromeEarlGrey
      setIntegerValue:policy::USER_OPT_OUT
          forUserPref:prefs::kProfileSeparationDataMigrationSettings];
  GREYAssertEqual(
      policy::USER_OPT_OUT,
      [ChromeEarlGrey
          userIntegerPref:prefs::kProfileSeparationDataMigrationSettings],
      @"Profile separation data migration settings not properly set.");

  // Switch to the managed account, and sign in with the managed account.
  TapIdentityDisc();
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Wait for the enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();

  // Verifies that the subtitle is the right one.
  [[EarlGrey selectElementWithMatcher:
                 ManagedProfileCreationSubtitleMergeByDefaultMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Open the browsing data management screen.
  OpenBrowsingDataManagementScreen();
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      BrowsingDataManagementScreenMatcher()];

  // Browsing data should be merged by default due to the policy.
  [[EarlGrey selectElementWithMatcher:MergeBrowsingDataCellMatcher()]
      assertWithMatcher:grey_selected()];

  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ManagedProfileCreationNavigationBarBackButton()]
      performAction:grey_tap()];

  // Wait for the browsing data management screen to disappear.
  WaitForEnterpriseOnboardingScreen();

  // We are still signed out before accepting enterprise management.
  [SigninEarlGrey verifySignedOut];

  // Confirm the enterprise onboarding screen.
  ConfirmEnterpriseOnboardingScreen();

  // Note: The profile switch happens here.

  // History sync screen: Dismiss the signed-in snackbar, then decline the
  // promo (irrelevant here). The snackbar can otherwise cover the promo's
  // buttons (e.g. on folded iPhone Duo, where no App Bar lifts it).
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [SigninEarlGreyUI dismissSigninConfirmationSnackbarForIdentity:managedIdentity
                                                   assertVisible:YES];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];

  // We should be in the same profile (personal profile got converted to
  // managed).
  NSString* newProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert([originalProfileName isEqualToString:newProfileName],
             @"Profile name should be unchanged");

  // Sign out - this should cause a switch to a new personal profile.
  [SigninEarlGreyUI signOut];
  [ChromeEarlGrey
      waitForCurrentProfileName:[ChromeEarlGrey personalProfileName]];
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert(![personalProfileName isEqualToString:originalProfileName],
             @"Personal profile should be different");

  // Sign in again.
  TapIdentityDisc();
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Wait for the profile to finish loading again.
  [ChromeEarlGrey waitForCurrentProfileName:newProfileName];

  // The user should be signed in without having to see the managed profile
  // onboarding a second time.
  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];
}

// Tests that signing in from a signed out state with a managed account shows
// the enterprise onboarding and when merging browsing data is suggested by
// policy on the account, it does not actually suggest merging the data since
// that value is not supported at account level.
- (void)
    testSigninWithManagedAccountFromUnsignedStateWithDataMergingSuggestedOnAccount {
  // Setup: There's 1 managed account. No account is signed in.
  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  // Set the policy to suggest data migration. Note that this is not actually
  // supported on the account level, so the user should still see
  // "keep separate" by default.
  [SigninEarlGrey setPolicyResponseForNextProfileSeparationPolicyRequest:
                      policy::USER_OPT_OUT];

  // Switch to the managed account, and sign in with the managed account.
  TapIdentityDisc();
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Wait for enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();

  // Open the browsing data management screen.
  OpenBrowsingDataManagementScreen();
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      BrowsingDataManagementScreenMatcher()];

  // Browsing data not merged by default when the policy comes from the account
  // and not the device.
  [[EarlGrey selectElementWithMatcher:SeparateBrowsingDataCellMatcher()]
      assertWithMatcher:grey_selected()];

  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ManagedProfileCreationNavigationBarBackButton()]
      performAction:grey_tap()];

  // Wait for the browsing data management screen to disappear.
  WaitForEnterpriseOnboardingScreen();

  // We are still signed out before accepting enterprise management.
  [SigninEarlGrey verifySignedOut];

  // Confirm the enterprise onboarding screen.
  ConfirmEnterpriseOnboardingScreen();

  // Note: The profile switch happens here.
  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];
}

// Tests switching to a managed account (and thus managed profile) and back via
// the account menu.
- (void)testSwitchFromPersonalToManagedAndBack {
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];

  // Setup: There's 1 personal and 1 managed account. The personal account is
  // signed in.
  FakeSystemIdentity* const personalIdentity =
      [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:personalIdentity];

  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  [SigninEarlGreyUI signinWithFakeIdentity:personalIdentity];

  // Switch to the managed account, which triggers a switch to a new managed
  // profile.
  OpenAccountMenu();
  [[EarlGrey
      selectElementWithMatcher:AccountMenuSecondaryAccountsButtonMatcher()]
      performAction:grey_tap()];

  // Wait for the enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();
  // No merge browsing data button shown.
  [[EarlGrey selectElementWithMatcher:
                 ManagedProfileCreationBrowsingDataButtonMatcher()]
      assertWithMatcher:grey_notVisible()];
  // Confirm the enterprise onboarding screen.
  ConfirmEnterpriseOnboardingScreen();

  // Note: The profile switch happens here.

  // History sync screen: Decline the promo (irrelevant here).
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  // Ensure the New Tab page appeared in the new profile.
  [[EarlGrey selectElementWithMatcher:IdentityDiscMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];

  // Verify that the profile was actually switched.
  NSString* managedProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert(![personalProfileName isEqualToString:managedProfileName],
             @"Profile should have been switched");

  // Switch back to the personal account, which triggers a switch back to the
  // personal profile.
  OpenAccountMenu();
  [[EarlGrey
      selectElementWithMatcher:AccountMenuSecondaryAccountsButtonMatcher()]
      performAction:grey_tap()];

  // Wait for the profile to finish loading again.
  [ChromeEarlGrey waitForCurrentProfileName:personalProfileName];

  [SigninEarlGrey verifySignedInWithFakeIdentity:personalIdentity];

  // Verify that the profile was actually switched back.
  GREYAssert(
      [[ChromeEarlGrey currentProfileName] isEqualToString:personalProfileName],
      @"Profile should have been switched");
}

// Tests switching to a managed account (and thus managed profile) and the
// managed account is removed while the enterprise onboarding is shown.
- (void)testSwitchFromPersonalToManagedAndManagedAccountRemovedFromDevice {
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];

  // Setup: There's 1 personal and 1 managed account. The personal account is
  // signed in.
  FakeSystemIdentity* const personalIdentity =
      [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:personalIdentity];

  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  [SigninEarlGreyUI signinWithFakeIdentity:personalIdentity];

  // Switch to the managed account, which triggers a switch to a new managed
  // profile.
  OpenAccountMenu();
  [[EarlGrey
      selectElementWithMatcher:AccountMenuSecondaryAccountsButtonMatcher()]
      performAction:grey_tap()];

  // Wait for the enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();

  // Remove the managed account from device.
  [SigninEarlGrey forgetFakeIdentity:managedIdentity];

  // Ensure the enterprise onboarding screen did disapepar.
  [[EarlGrey selectElementWithMatcher:IdentityDiscMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  [SigninEarlGrey verifySignedInWithFakeIdentity:personalIdentity];

  // Verify that the profile is still the personal one.
  GREYAssert(
      [[ChromeEarlGrey currentProfileName] isEqualToString:personalProfileName],
      @"Profile should stay the same");
}

// Tests switching to a managed account but refusing the enterprise onboarding
// screen.
- (void)testRefuseToSwitchToManageAccount {
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];

  // Setup: There's 1 personal and 1 managed account. The personal account is
  // signed in.
  FakeSystemIdentity* const personalIdentity =
      [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:personalIdentity];

  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  [SigninEarlGreyUI signinWithFakeIdentity:personalIdentity];

  // Switch to the managed account, which triggers a switch to a new managed
  // profile.
  OpenAccountMenu();
  [[EarlGrey
      selectElementWithMatcher:AccountMenuSecondaryAccountsButtonMatcher()]
      performAction:grey_tap()];

  // Wait for enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();

  // Refuse the enterprise onboarding screen.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  GREYWaitForAppToIdle(@"App failed to idle");

  [SigninEarlGrey verifySignedInWithFakeIdentity:personalIdentity];

  // Verify that the profile was not switched.
  GREYAssert(
      [[ChromeEarlGrey currentProfileName] isEqualToString:personalProfileName],
      @"Profile should not have been switched");
}
- (void)testProfileNotDeletedOnRemovePersonalAccount {
  // Setup: There's 1 personal and 1 managed account. The personal account is
  // signed in.
  FakeSystemIdentity* const personalIdentity =
      [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:personalIdentity];

  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  [SigninEarlGreyUI signinWithFakeIdentity:personalIdentity];
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];

  // Remove `personalIdentity` from device.
  OpenManageAccountsView();
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              [kSettingsAccountsRemoveAccountButtonAccessibilityIdentifier
                  stringByAppendingString:personalIdentity.userEmail])]
      performAction:grey_tap()];
  // Tap on `personalIdentity` confirm remove button.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                     IDS_IOS_REMOVE_ACCOUNT_LABEL)] performAction:grey_tap()];

  // Verify the current profile is still the personal profile, but account got
  // signed out.
  [SigninEarlGrey verifySignedOut];
  GREYAssert(
      [personalProfileName isEqualToString:[ChromeEarlGrey currentProfileName]],
      @"Profile should be personal");
}

- (void)testProfileDeletedOnRemoveManagedAccount {
  // Setup: There's 1 personal and 1 managed account. The personal account is
  // signed in.
  FakeSystemIdentity* const personalIdentity =
      [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:personalIdentity];

  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  [SigninEarlGreyUI signinWithFakeIdentity:personalIdentity];
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];

  // Switch to the managed account, which triggers a switch to a new managed
  // profile.
  OpenAccountMenu();
  [[EarlGrey
      selectElementWithMatcher:AccountMenuSecondaryAccountsButtonMatcher()]
      performAction:grey_tap()];
  // Wait for the enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();
  // Confirm the enterprise onboarding screen.
  ConfirmEnterpriseOnboardingScreen();

  // Note: The profile switch happens here.

  // History sync screen: Decline the promo (irrelevant here) and dismiss the
  // signed-in snackbar.
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];
  [SigninEarlGreyUI dismissSigninConfirmationSnackbarForIdentity:managedIdentity
                                                   assertVisible:YES];

  // Confirm profile switched.
  GREYAssert(![[ChromeEarlGrey currentProfileName]
                 isEqualToString:personalProfileName],
             @"Profile should NOT be personal");

  // Remove `managedIdentity` from device.
  OpenManageAccountsView();
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              [kSettingsAccountsRemoveAccountButtonAccessibilityIdentifier
                  stringByAppendingString:managedIdentity.userEmail])]
      performAction:grey_tap()];
  // Tap on `managedIdentity` confirm remove button.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                     IDS_IOS_REMOVE_ACCOUNT_LABEL)] performAction:grey_tap()];

  // Wait for the profile switch to complete.
  [ChromeEarlGrey waitForCurrentProfileName:personalProfileName];

  // Verify that the profile was actually switched back to personal.
  GREYAssert(
      [[ChromeEarlGrey currentProfileName] isEqualToString:personalProfileName],
      @"Profile should have been switched");
}

- (void)testProfileDeletedOnForgetManagedAccount {
  // Setup: There's 1 personal and 1 managed account. The personal account is
  // signed in.
  FakeSystemIdentity* const personalIdentity =
      [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:personalIdentity];

  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  [SigninEarlGreyUI signinWithFakeIdentity:personalIdentity];
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];

  // Switch to the managed account, which triggers a switch to a new managed
  // profile.
  OpenAccountMenu();
  [[EarlGrey
      selectElementWithMatcher:AccountMenuSecondaryAccountsButtonMatcher()]
      performAction:grey_tap()];
  // Wait for the enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();
  // Confirm the enterprise onboarding screen.
  ConfirmEnterpriseOnboardingScreen();

  // Note: The profile switch happens here.
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  // Confirm profile switched.
  GREYAssert(![[ChromeEarlGrey currentProfileName]
                 isEqualToString:personalProfileName],
             @"Profile should NOT be personal");

  // Forget `managedIdentity` from device.
  [SigninEarlGrey forgetFakeIdentity:managedIdentity];

  // Verify that the profile was actually switched back to personal.
  [ChromeEarlGrey waitForCurrentProfileName:personalProfileName];
  GREYAssert(
      [[ChromeEarlGrey currentProfileName] isEqualToString:personalProfileName],
      @"Profile should have been switched back to personal");
}

// Tests that forgetting the managed account while Settings is presented
// switches back to the personal profile without crashing during scene
// disconnect (regression test for crbug.com/573292697).
- (void)testProfileSwitchOnForgetManagedAccountWithSettingsOpen {
  FakeSystemIdentity* const personalIdentity =
      [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:personalIdentity];

  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  [SigninEarlGreyUI signinWithFakeIdentity:personalIdentity];
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];

  // Switch to the managed account, which triggers a switch to a new managed
  // profile.
  OpenAccountMenu();
  [[EarlGrey
      selectElementWithMatcher:AccountMenuSecondaryAccountsButtonMatcher()]
      performAction:grey_tap()];
  ConfirmEnterpriseOnboardingScreen();

  // Decline the history sync promo and dismiss the signed-in snackbar.
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];
  [SigninEarlGreyUI dismissSigninConfirmationSnackbarForIdentity:managedIdentity
                                                   assertVisible:YES];

  GREYAssert(![[ChromeEarlGrey currentProfileName]
                 isEqualToString:personalProfileName],
             @"Profile should NOT be personal");

  // Present the Settings modal so a `UIPresentationController` is active when
  // the scene disconnects during profile switching.
  [ChromeEarlGreyUI openSettingsMenu];
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      chrome_test_util::SettingsCollectionView()];

  // Forget `managedIdentity` from the device while Settings is open, triggering
  // a profile switch back to the personal profile.
  [SigninEarlGrey forgetFakeIdentity:managedIdentity];

  [ChromeEarlGrey waitForCurrentProfileName:personalProfileName];
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:IdentityDiscMatcher()];
  [SigninEarlGrey verifySignedInWithFakeIdentity:personalIdentity];
}

- (void)testProfileDeletedOnManagedAccountGone {
  // Setup: There's 1 personal and 1 managed account. The personal account is
  // signed in.
  FakeSystemIdentity* const personalIdentity =
      [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:personalIdentity];

  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  [SigninEarlGreyUI signinWithFakeIdentity:personalIdentity];
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];

  // Switch to the managed account, which triggers a switch to a new managed
  // profile.
  OpenAccountMenu();
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kAccountMenuSecondaryAccountButtonId)]
      performAction:grey_tap()];
  // Wait for the enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();
  // Confirm the enterprise onboarding screen.
  ConfirmEnterpriseOnboardingScreen();
  // Confirm profile switched.
  GREYAssert(![[ChromeEarlGrey currentProfileName]
                 isEqualToString:personalProfileName],
             @"Profile should NOT be personal");

  // Relaunch the browser without the managed account. This simulates the
  // situation where the managed account was removed in another Google app.
  [self relaunchWithIdentities:@[ personalIdentity ]
               enabledFeatures:{}
              disabledFeatures:{}];

  // Verify that the profile was switched back to personal.
  GREYAssert(
      [[ChromeEarlGrey currentProfileName] isEqualToString:personalProfileName],
      @"Profile should have been switched back to personal");
}

// Tests that switching from a signed in personal account to a managed account
// behaves correctly when the separation policy suggests USER_OPT_OUT on the
// account. This is a regression test for bug b/491524396.
- (void)testSwitchFromPersonalToManagedWithDataMergingSuggestedOnAccount {
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];

  // Setup: There's 1 personal and 1 managed account. The personal account is
  // signed in.
  FakeSystemIdentity* const personalIdentity =
      [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:personalIdentity];

  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  [SigninEarlGreyUI signinWithFakeIdentity:personalIdentity];

  [SigninEarlGrey setPolicyResponseForNextProfileSeparationPolicyRequest:
                      policy::USER_OPT_OUT];

  // Switch to the managed account, which triggers a switch to a new managed
  // profile.
  OpenAccountMenu();
  [[EarlGrey
      selectElementWithMatcher:AccountMenuSecondaryAccountsButtonMatcher()]
      performAction:grey_tap()];

  // Wait for the enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();

  // Regression check: the merge option (browsing data management button) should
  // not be visible when switching from a personal account, even if the policy
  // suggests merging on the account level.
  [[EarlGrey selectElementWithMatcher:
                 ManagedProfileCreationBrowsingDataButtonMatcher()]
      assertWithMatcher:grey_notVisible()];

  // Confirm the enterprise onboarding screen.
  ConfirmEnterpriseOnboardingScreen();

  // Note: The profile switch happens here.

  // Ensure you're signed into the managed account.
  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];

  // Verify that the profile was actually switched.
  NSString* managedProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert(![personalProfileName isEqualToString:managedProfileName],
             @"Profile should have been switched to a managed profile");
}

// Regression test for bug crbug.com/505930598.
// Verifies that when signing in with a managed account and choosing to merge
// existing browsing data (so the current profile is converted to a managed
// profile without a profile switch / scene disconnection), trying to present
// the History Sync screen does not trigger a DCHECK crash.
- (void)testRegressionCrashWhenDataIsMerged {
  // Setup: There's 1 managed account. No account is signed in.
  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  // Switch to the managed account, and sign in.
  TapIdentityDisc();
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Wait for the enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();

  // Open the browsing data management screen.
  OpenBrowsingDataManagementScreen();

  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      BrowsingDataManagementScreenMatcher()];

  // Select merging browsing data to convert the current profile.
  [[EarlGrey selectElementWithMatcher:MergeBrowsingDataCellMatcher()]
      performAction:grey_tap()];

  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ManagedProfileCreationNavigationBarBackButton()]
      performAction:grey_tap()];

  // Wait for the enterprise onboarding screen to appear again.
  WaitForEnterpriseOnboardingScreen();

  // Confirm the enterprise onboarding screen.
  ConfirmEnterpriseOnboardingScreen();

  // The History Sync screen should be presented next. If the bug is present,
  // this will crash due to a DCHECK in SceneCoordinator.
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  // Dismiss signed in snackbar.
  [SigninEarlGreyUI dismissSigninConfirmationSnackbarForIdentity:managedIdentity
                                                   assertVisible:YES];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];
}

// Tests that the Managed Profile Creation screen does not show the "More"
// button on iPad because the content fits the screen.
- (void)testManagedProfileCreationScrollNotNeededOnIPad {
  if (![ChromeEarlGrey isIPadIdiom]) {
    EARL_GREY_TEST_SKIPPED(@"Skipped for iPhone.");
  }
  // Setup: There's 1 managed account. No account is signed in.
  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  // Switch to the managed account, and sign in.
  TapIdentityDisc();
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Wait for enterprise onboarding screen.
  WaitForEnterpriseOnboardingScreen();

  // On iPad, content fits without scrolling so the button shows "Continue".
  NSString* continueString =
      l10n_util::GetNSString(IDS_IOS_ENTERPRISE_PROFILE_CREATION_CONTINUE);
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   chrome_test_util::ButtonStackPrimaryButton(),
                                   grey_accessibilityLabel(continueString),
                                   nil)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

@end

@interface SeparateProfilesFRETestCase : ChromeTestCase
@end

@implementation SeparateProfilesFRETestCase

- (void)setUp {
  [super setUp];
  [SigninEarlGrey setUseFakeResponsesForProfileSeparationPolicyRequests];
}

- (void)tearDownHelper {
  [SigninEarlGrey clearUseFakeResponsesForProfileSeparationPolicyRequests];
  [super tearDownHelper];
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];

  // Add a fake identity at startup so the Sign-In screen is included in the FRE
  // sequence.
  config.additional_args.push_back(std::string("-") +
                                   test_switches::kAddFakeIdentitiesAtStartup);

  // Disable AnimatedDefaultBrowserPromoInFRE because it introduces a new
  // Default Browser screen with a different ID.
  config.additional_args.push_back(
      "--disable-features=AnimatedDefaultBrowserPromoInFRE");

  // Enable the FRE.
  config.additional_args.push_back("-FirstRunForceEnabled");
  config.additional_args.push_back("true");

  // Relaunch the app at each test to rewind the startup state.
  config.relaunch_policy = ForceRelaunchByCleanShutdown;

  return config;
}

// Tests signing in with a personal account during the FRE. This shouldn't have
// any particular side-effects; it mostly exists as a base case for
// `testSignInWithManagedAccount`.
- (void)testSignInWithPersonalAccount {
  FakeSystemIdentity* const personalIdentity =
      [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:personalIdentity];

  NSString* originalProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert([originalProfileName
                 isEqualToString:[ChromeEarlGrey personalProfileName]],
             @"Profile should be personal");

  // Signin screen: Press "Continue as foo1".
  [ChromeEarlGrey waitForMatcher:SigninScreenMatcher()];
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          personalIdentity)]
      performAction:grey_tap()];

  // History sync screen: Decline the promo (irrelevant here).
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  // Default browser screen: Decline the promo (irrelevant here).
  [ChromeEarlGrey waitForMatcher:DefaultBrowserScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  [SigninEarlGrey verifySignedInWithFakeIdentity:personalIdentity];

  NSString* newProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert([originalProfileName isEqualToString:newProfileName],
             @"Profile name should be unchanged");
  GREYAssert(
      [newProfileName isEqualToString:[ChromeEarlGrey personalProfileName]],
      @"Profile should still be personal");
}

// Tests signing in with a managed account during the FRE. This should convert
// the existing profile to a managed profile.
- (void)testSignInWithManagedAccount {
  FakeSystemIdentity* const managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:managedIdentity];

  NSString* originalProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert([originalProfileName
                 isEqualToString:[ChromeEarlGrey personalProfileName]],
             @"Profile should be personal");

  // Signin screen: Press "Continue as foo".
  [ChromeEarlGrey waitForMatcher:SigninScreenMatcher()];
  [[EarlGrey selectElementWithMatcher:ContinueButtonWithIdentityMatcher(
                                          managedIdentity)]
      performAction:grey_tap()];

  // Managed profile creation/confirmation screen: Accept.
  WaitForEnterpriseOnboardingScreen();
  // No merge browsing data button shown.
  [[EarlGrey selectElementWithMatcher:
                 ManagedProfileCreationBrowsingDataButtonMatcher()]
      assertWithMatcher:grey_notVisible()];
  // Confirm the screen.
  ConfirmEnterpriseOnboardingScreen();

  // History sync screen: Decline the promo (irrelevant here).
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  // Default browser screen: Decline the promo (irrelevant here).
  [ChromeEarlGrey waitForMatcher:DefaultBrowserScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];

  // We should still be in the same profile, now converted to be a managed
  // profile.
  NSString* newProfileName = [ChromeEarlGrey currentProfileName];
  GREYAssert([originalProfileName isEqualToString:newProfileName],
             @"Profile name should be unchanged");
  GREYAssertFalse(
      [newProfileName isEqualToString:[ChromeEarlGrey personalProfileName]],
      @"Profile should NOT be personal anymore");
}

@end
