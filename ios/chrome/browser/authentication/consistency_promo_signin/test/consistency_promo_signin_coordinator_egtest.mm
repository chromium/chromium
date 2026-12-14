// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/test/ios/wait_util.h"
#import "components/signin/public/base/signin_switches.h"
#import "google_apis/gaia/core_account_id.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/authentication/test/signin_matchers.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/test_constants.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "url/gurl.h"

// ConsistencyPromoSigninCoordinator EarlGrey tests.
// Note: Since those tests are not using real identities, it is not possible
// to test when the user signs in using the web sign-in consistency dialog.
// This limitation is related to cookies reason. The web sign-in consistency
// dialog waits for the cookies to be set before closing. This doesn't work
// with fake chrome identities.
@interface ConsistencyPromoSigninCoordinatorTestCase : ChromeTestCase
@end

@implementation ConsistencyPromoSigninCoordinatorTestCase

- (void)setUp {
  [super setUp];
  // Resets the number of dismissals for web sign-in.
  [ChromeEarlGrey setIntegerValue:0
                      forUserPref:prefs::kSigninWebSignDismissalCount];
  [SigninEarlGrey setPreferredAccountForSignin:nil];
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  if ([self
          isRunningTest:
              @selector(testPreferredAccountSelectedWithMultipleIdentities)] ||
      [self
          isRunningTest:@selector(
                            testFirstAccountSelectedWhenNoPreferredAccount)]) {
    config.features_enabled.push_back(
        switches::kEnableAccountPreviewPreferredAccount);
  }
  return config;
}

// Tests that ConsistencyPromoSigninCoordinator shows up, and then skips it.
- (void)testDismissConsistencyPromoSignin {
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity];
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL url = self.testServer->GetURL("/echo");
  [SigninEarlGrey triggerConsistencyPromoSigninDialogWithURL:url
                                              prefilledEmail:nil];
  [SigninEarlGreyUI verifyWebSigninIsVisible:YES];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::
                                          ConsistencySigninSkipButtonMatcher()]
      performAction:grey_tap()];
  [ChromeEarlGreyUI waitForAppToIdle];
  [SigninEarlGreyUI verifyWebSigninIsVisible:NO];
}

// Tests that ConsistencyPromoSigninCoordinator is surfaced when there are
// noAccounts available.
- (void)testConsistencyPromoSigninShownWhenNoAccountsSignedIn {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL url = self.testServer->GetURL("/echo");

  [SigninEarlGrey triggerConsistencyPromoSigninDialogWithURL:url
                                              prefilledEmail:nil];

  [SigninEarlGreyUI verifyWebSigninIsVisible:YES];
}

// Tests that ConsistencyPromoSigninCoordinator is not shown after the last
// dismissal (based on kDefaultWebSignInDismissalCount value).
- (void)testDismissalCount {
  // Setup.
  GREYAssertTrue(kDefaultWebSignInDismissalCount > 0,
                 @"The default dismissal max value should be more than 0");
  [ChromeEarlGrey setIntegerValue:kDefaultWebSignInDismissalCount - 1
                      forUserPref:prefs::kSigninWebSignDismissalCount];
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity];
  // Show the web sign-in consistency dialog for the last time.
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL url = self.testServer->GetURL("/echo");
  [SigninEarlGrey triggerConsistencyPromoSigninDialogWithURL:url
                                              prefilledEmail:nil];
  [SigninEarlGreyUI verifyWebSigninIsVisible:YES];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::
                                          ConsistencySigninSkipButtonMatcher()]
      performAction:grey_tap()];
  [SigninEarlGreyUI verifyWebSigninIsVisible:NO];
  GREYAssertEqual(
      kDefaultWebSignInDismissalCount,
      [ChromeEarlGrey userIntegerPref:prefs::kSigninWebSignDismissalCount],
      @"Dismissal count should be increased to the max value");
  // Asks for the web sign-in consistency that should not succeed.
  [SigninEarlGrey triggerConsistencyPromoSigninDialogWithURL:url
                                              prefilledEmail:nil];
  [SigninEarlGreyUI verifyWebSigninIsVisible:NO];
  GREYAssertEqual(
      kDefaultWebSignInDismissalCount,
      [ChromeEarlGrey userIntegerPref:prefs::kSigninWebSignDismissalCount],
      @"Dismissal count should be at the max value");
}

// Removes the only identity while the error dialog is opened. Once the identity
// is removed, the web sign-in dialog needs to update itself to show the version
// with no identity.
- (void)testRemoveLastIdentityWithSigninErrorDialogNoDismiss {
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity];
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL url = self.testServer->GetURL("/echo");
  [SigninEarlGrey triggerConsistencyPromoSigninDialogWithURL:url
                                              prefilledEmail:nil];
  [SigninEarlGreyUI verifyWebSigninIsVisible:YES];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ConsistencySigninPrimaryButtonMatcher()]
      performAction:grey_tap()];
  // Wait for the error dialog (sign-in fails since the sign-in is done with a
  // fake identity).
  [ChromeEarlGreyUI waitForAppToIdle];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          chrome_test_util::StaticTextWithAccessibilityLabelId(
              IDS_IOS_WEBSIGN_ERROR_TITLE)
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];
  [SigninEarlGrey forgetFakeIdentity:fakeIdentity];
  [ChromeEarlGreyUI waitForAppToIdle];
  // Dismiss the error dialog.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::StaticTextWithAccessibilityLabelId(
                     IDS_IOS_SIGN_IN_DISMISS)] performAction:grey_tap()];
  // The web sign-in should be still visible.
  [SigninEarlGreyUI verifyWebSigninIsVisible:YES];
}

// Display an error dialog and then dismiss the web sign-in dialog.
- (void)testGetErrorDialogAndSkipWebSigninDialog {
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity];
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL url = self.testServer->GetURL("/echo");
  [SigninEarlGrey triggerConsistencyPromoSigninDialogWithURL:url
                                              prefilledEmail:nil];
  [SigninEarlGreyUI verifyWebSigninIsVisible:YES];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ConsistencySigninPrimaryButtonMatcher()]
      performAction:grey_tap()];
  // Wait for the error dialog (sign-in fails since the sign-in is done with a
  // fake identity).
  [ChromeEarlGreyUI waitForAppToIdle];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          chrome_test_util::StaticTextWithAccessibilityLabelId(
              IDS_IOS_WEBSIGN_ERROR_TITLE)
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::StaticTextWithAccessibilityLabelId(
                     IDS_IOS_SIGN_IN_DISMISS)] performAction:grey_tap()];
  [ChromeEarlGreyUI waitForAppToIdle];
  // Skip the web sign-in dialog.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::
                                          ConsistencySigninSkipButtonMatcher()]
      performAction:grey_tap()];
  [SigninEarlGreyUI verifyWebSigninIsVisible:NO];
}

// Tests that the bottom sheet doesn't wait for the cookies when being triggered
// from the settings.
- (void)testFromSettings {
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity];
  [ChromeEarlGreyUI openSettingsMenu];
  [ChromeEarlGreyUI
      tapSettingsMenuButton:chrome_test_util::SettingsSignInRowMatcher()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ConsistencySigninPrimaryButtonMatcher()]
      performAction:grey_tap()];
  [SigninEarlGreyUI verifyWebSigninIsVisible:NO];
  [SigninEarlGrey verifySignedInWithFakeIdentity:fakeIdentity];
}

// Tests that the bottom sheet doesn't wait for the cookies when being triggered
// from the settings.
- (void)testFromSettingsWithAuthError {
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity];
  [SigninEarlGrey setPersistentAuthErrorForAccount:CoreAccountId::FromGaiaId(
                                                       fakeIdentity.gaiaId)];

  [ChromeEarlGreyUI openSettingsMenu];
  [ChromeEarlGreyUI
      tapSettingsMenuButton:chrome_test_util::SettingsSignInRowMatcher()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ConsistencySigninPrimaryButtonMatcher()]
      performAction:grey_tap()];

  // Confirm the fake reauthentication dialog.
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   grey_accessibilityID(
                                       kFakeAuthAddAccountButtonIdentifier),
                                   grey_sufficientlyVisible(), nil)]
      performAction:grey_tap()];

  // Confirm the sign-in finished successfully after completing the reauth.
  [SigninEarlGreyUI verifyWebSigninIsVisible:NO];
  [SigninEarlGrey verifySignedInWithFakeIdentity:fakeIdentity];
}

// Tests to add an identity and expect the choice screen to be removed, and
// the newly added identity to be selected in the bottom sheet.
- (void)testAddIdentity {
  FakeSystemIdentity* fakeIdentity1 = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity1];
  [ChromeEarlGreyUI openSettingsMenu];
  // Open the bottom sheet.
  [ChromeEarlGreyUI
      tapSettingsMenuButton:chrome_test_util::SettingsSignInRowMatcher()];
  // Open the identity chooser screen.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::AccountChooserButtonMatcher(
                                   fakeIdentity1)] performAction:grey_tap()];

  // Open the fake add account dialog.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kConsistencyAccountChooserAddAccountIdentifier)]
      performAction:grey_tap()];

  // Setup the fake add account dialog to add `fakeIdentity2`.
  FakeSystemIdentity* fakeIdentity2 = [FakeSystemIdentity fakeIdentity2];
  [SigninEarlGrey addFakeIdentityForSSOAuthAddAccountFlow:fakeIdentity2
                                  withUnknownCapabilities:NO];
  // Confirm the fake add account dialog.
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   grey_accessibilityID(
                                       kFakeAuthAddAccountButtonIdentifier),
                                   grey_sufficientlyVisible(), nil)]
      performAction:grey_tap()];

  // Sign-in.
  [ChromeEarlGrey
      waitForMatcher:chrome_test_util::ConsistencySigninPrimaryButtonMatcher()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ConsistencySigninPrimaryButtonMatcher()]
      performAction:grey_tap()];
  [SigninEarlGreyUI verifyWebSigninIsVisible:NO];
  [SigninEarlGrey verifySignedInWithFakeIdentity:fakeIdentity2];
}

// Tests that when there are multiple accounts on the device and the second
// account is preferred, the second account is selected in the bottom sheet.
- (void)testPreferredAccountSelectedWithMultipleIdentities {
  FakeSystemIdentity* fakeIdentity1 = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* fakeIdentity2 = [FakeSystemIdentity fakeIdentity2];
  [SigninEarlGrey addFakeIdentity:fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity2];
  [SigninEarlGrey setPreferredAccountForSignin:fakeIdentity2];

  [ChromeEarlGreyUI openSettingsMenu];
  [ChromeEarlGreyUI
      tapSettingsMenuButton:chrome_test_util::SettingsSignInRowMatcher()];

  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::AccountChooserButtonMatcher(
                                   fakeIdentity2)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ConsistencySigninPrimaryButtonMatcher()]
      performAction:grey_tap()];
  [SigninEarlGreyUI verifyWebSigninIsVisible:NO];
  [SigninEarlGrey verifySignedInWithFakeIdentity:fakeIdentity2];
}

// Tests that when there are multiple accounts on the device and no account is
// preferred, the first account is selected in the bottom sheet.
- (void)testFirstAccountSelectedWhenNoPreferredAccount {
  FakeSystemIdentity* fakeIdentity1 = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* fakeIdentity2 = [FakeSystemIdentity fakeIdentity2];
  [SigninEarlGrey addFakeIdentity:fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity2];

  [ChromeEarlGreyUI openSettingsMenu];
  [ChromeEarlGreyUI
      tapSettingsMenuButton:chrome_test_util::SettingsSignInRowMatcher()];

  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::AccountChooserButtonMatcher(
                                   fakeIdentity1)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ConsistencySigninPrimaryButtonMatcher()]
      performAction:grey_tap()];
  [SigninEarlGreyUI verifyWebSigninIsVisible:NO];
  [SigninEarlGrey verifySignedInWithFakeIdentity:fakeIdentity1];
}

// Tests that when multiple accounts are on the device and `prefilledEmail`
// matches the second account, that account is pre-selected in the web sign-in
// bottom sheet.
- (void)testPrefilledAccountSelected {
  FakeSystemIdentity* fakeIdentity1 = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* fakeIdentity2 = [FakeSystemIdentity fakeIdentity2];
  [SigninEarlGrey addFakeIdentity:fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity2];
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL url = self.testServer->GetURL("/echo");

  [SigninEarlGrey
      triggerConsistencyPromoSigninDialogWithURL:url
                                  prefilledEmail:fakeIdentity2.userEmail];

  [SigninEarlGreyUI verifyWebSigninIsVisible:YES];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::AccountChooserButtonMatcher(
                                   fakeIdentity2)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

@end

// Subclasses `ConsistencyPromoSigninCoordinatorTestCase` so every inherited
// test runs with `kConsistencySigninFormSheet` enabled.
// TODO(crbug.com/454848037): Remove this subclass once
// `kConsistencySigninFormSheet` is enabled by default and cleaned up.
@interface ConsistencyPromoSigninCoordinatorFormSheetTestCase
    : ConsistencyPromoSigninCoordinatorTestCase
@end

@implementation ConsistencyPromoSigninCoordinatorFormSheetTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  config.features_enabled.push_back(kConsistencySigninFormSheet);
  return config;
}

@end
