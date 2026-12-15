// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Foundation/Foundation.h>

#import "base/ios/block_types.h"
#import "base/strings/strcat.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/signin/internal/identity_manager/account_capabilities_constants.h"
#import "components/signin/public/base/signin_switches.h"
#import "components/strings/grit/components_strings.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/authentication/account_menu/public/account_menu_constants.h"
#import "ios/chrome/browser/authentication/test/separate_profiles_util.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/authentication/test/signin_matchers.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/earl_grey/test_switches.h"
#import "ios/testing/earl_grey/app_launch_configuration.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ui/base/l10n/l10n_util_mac.h"

using chrome_test_util::ButtonWithAccessibilityLabelId;
using chrome_test_util::FullscreenSigninPrimaryButtonMatcher;
using chrome_test_util::StaticTextWithAccessibilityLabelId;

namespace {

// Matcher for the secondary account button in the account menu for `identity`.
// Pass `managed` as `true` for a managed identity and `false` for an unmanaged
// identity, which selects the matching accessibility label format.
id<GREYMatcher> AccountMenuSecondaryAccountMatcher(FakeSystemIdentity* identity,
                                                   bool managed) {
  NSString* label = l10n_util::GetNSStringF(
      managed
          ? IDS_IOS_OPTIONS_ACCOUNTS_SIGNIN_WITH_NAME_MANAGED_ACCESSIBILITY_LABEL
          : IDS_IOS_OPTIONS_ACCOUNTS_SIGNIN_WITH_NAME_ACCESSIBILITY_LABEL,
      base::SysNSStringToUTF16(identity.userFullName),
      base::SysNSStringToUTF16(identity.userEmail));
  return grey_allOf(grey_accessibilityID(kAccountMenuSecondaryAccountButtonId),
                    grey_accessibilityLabel(label), grey_sufficientlyVisible(),
                    nil);
}

// If `scrollToEndMandatory` displays the "More" button on the Account Switching
// promo, taps it to scroll to the bottom and waits for it to disappear before
// interacting with the primary or secondary buttons.
void ScrollAccountSwitchingPromoToBottomIfNeeded() {
  id<GREYMatcher> read_more_button = grey_allOf(
      chrome_test_util::ButtonStackPrimaryButton(),
      grey_ancestor(chrome_test_util::SigninScreenPromoMatcher()),
      grey_accessibilityLabel(
          l10n_util::GetNSString(IDS_IOS_FIRST_RUN_SCREEN_READ_MORE)),
      nil);
  NSError* error = nil;
  [[EarlGrey selectElementWithMatcher:read_more_button]
      assertWithMatcher:grey_sufficientlyVisible()
                  error:&error];
  if (!error) {
    [[EarlGrey selectElementWithMatcher:read_more_button]
        performAction:grey_tap()];
    ConditionBlock read_more_disappeared_condition = ^{
      NSError* condition_error = nil;
      [[EarlGrey selectElementWithMatcher:read_more_button]
          assertWithMatcher:grey_notVisible()
                      error:&condition_error];
      return condition_error == nil;
    };
    GREYAssert(base::test::ios::WaitUntilConditionOrTimeout(
                   base::test::ios::kWaitForActionTimeout,
                   read_more_disappeared_condition),
               @"Read More button did not disappear after scrolling.");
  }
}

}  // namespace

// Tests the Smart Account Switching startup promo UI.
@interface AccountSwitchingPromoTestCase : ChromeTestCase
@end

@implementation AccountSwitchingPromoTestCase

- (void)tearDownHelper {
  [SigninEarlGrey clearUseFakeResponsesForProfileSeparationPolicyRequests];
  ClearHistorySyncPrefs();
  [super tearDownHelper];
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  config.features_enabled.push_back(
      switches::kEnableAccountPreviewSwitchingAccount);
  config.iph_feature_enabled =
      feature_engagement::kIPHAccountSwitchingPromoFeature.name;
  return config;
}

// Tests that the Account Switching promo is presented without crashing and
// switches the primary account when the user taps the primary action button.
- (void)testAccountSwitchingPromoShownAndAccepted {
  // Sign in with `primaryIdentity` and add `targetIdentity` on the device.
  FakeSystemIdentity* primaryIdentity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* targetIdentity = [FakeSystemIdentity fakeIdentity2];
  [self setUpAndRelaunchWithPrimaryIdentity:primaryIdentity
                                 identities:@[ primaryIdentity, targetIdentity ]
                             targetIdentity:targetIdentity];

  // Wait for the Account Switching promo to appear and verify its contents.
  [ChromeEarlGrey waitForMatcher:chrome_test_util::SigninScreenPromoMatcher()];

  [[EarlGrey
      selectElementWithMatcher:StaticTextWithAccessibilityLabelId(
                                   IDS_IOS_ACCOUNT_SWITCHING_PROMO_TITLE)]
      assertWithMatcher:grey_sufficientlyVisible()];

  NSString* expectedSubtitle = l10n_util::GetNSStringF(
      IDS_IOS_ACCOUNT_SWITCHING_PROMO_SUBTITLE,
      base::SysNSStringToUTF16(targetIdentity.userEmail));
  [[EarlGrey selectElementWithMatcher:grey_accessibilityLabel(expectedSubtitle)]
      assertWithMatcher:grey_sufficientlyVisible()];

  ScrollAccountSwitchingPromoToBottomIfNeeded();

  id<GREYMatcher> primaryButton =
      FullscreenSigninPrimaryButtonMatcher(targetIdentity);
  [[EarlGrey selectElementWithMatcher:primaryButton]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey
      selectElementWithMatcher:ButtonWithAccessibilityLabelId(IDS_NOT_NOW)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Tap the primary button to accept the promo and switch accounts.
  [[EarlGrey selectElementWithMatcher:primaryButton] performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:
                      chrome_test_util::SigninScreenPromoMatcher()];

  // Wait for the History Sync screen and decline it.
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:HistoryScreenMatcher()];

  // Verify the account switch confirmation snackbar and the new primary
  // account.
  [SigninEarlGreyUI dismissSigninConfirmationSnackbarForIdentity:targetIdentity
                                                   assertVisible:YES];
  [SigninEarlGrey verifySignedInWithFakeIdentity:targetIdentity];
}

// Tests that tapping "Not now" dismisses the Account Switching promo and keeps
// the current primary account signed in.
- (void)testAccountSwitchingPromoDismissed {
  // Sign in with `primaryIdentity` and add `targetIdentity` on the device.
  FakeSystemIdentity* primaryIdentity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* targetIdentity = [FakeSystemIdentity fakeIdentity2];
  [self setUpAndRelaunchWithPrimaryIdentity:primaryIdentity
                                 identities:@[ primaryIdentity, targetIdentity ]
                             targetIdentity:targetIdentity];

  // Wait for the Account Switching promo to appear and tap "Not now".
  [ChromeEarlGrey waitForMatcher:chrome_test_util::SigninScreenPromoMatcher()];
  ScrollAccountSwitchingPromoToBottomIfNeeded();

  [[EarlGrey
      selectElementWithMatcher:ButtonWithAccessibilityLabelId(IDS_NOT_NOW)]
      performAction:grey_tap()];

  // Verify the promo is dismissed and the primary account did not change.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:
                      chrome_test_util::SigninScreenPromoMatcher()];
  [SigninEarlGrey verifySignedInWithFakeIdentity:primaryIdentity];
}

// Tests that switching from the personal profile to a managed profile and back
// to the personal profile without signing out does not display the Account
// Switching promo immediately after switching back, and does not delay showing
// the promo on the next launch.
- (void)testAccountSwitchingPromoNotShownTwiceAfterSwitchingToManagedAndBack {
  FakeSystemIdentity* primaryIdentity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* targetIdentity = [FakeSystemIdentity fakeIdentity2];
  FakeSystemIdentity* managedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [self setUpAndRelaunchWithPrimaryIdentity:primaryIdentity
                                 identities:@[
                                   primaryIdentity, targetIdentity,
                                   managedIdentity
                                 ]
                             targetIdentity:targetIdentity];
  [SigninEarlGrey setUseFakeResponsesForProfileSeparationPolicyRequests];
  ClearHistorySyncPrefs();
  NSString* personalProfileName = [ChromeEarlGrey currentProfileName];

  // Dismiss the promo once on the first launch (one dismissal does not reach
  // the per-pair cap of 2 explicit dismissals).
  [ChromeEarlGrey waitForMatcher:chrome_test_util::SigninScreenPromoMatcher()];
  ScrollAccountSwitchingPromoToBottomIfNeeded();
  [[EarlGrey
      selectElementWithMatcher:ButtonWithAccessibilityLabelId(IDS_NOT_NOW)]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:
                      chrome_test_util::SigninScreenPromoMatcher()];
  [SigninEarlGrey verifySignedInWithFakeIdentity:primaryIdentity];

  // Switch from the personal profile to the managed profile via the account
  // menu.
  OpenAccountMenu();
  [[EarlGrey selectElementWithMatcher:AccountMenuSecondaryAccountMatcher(
                                          managedIdentity, /*managed=*/true)]
      performAction:grey_tap()];
  ConfirmEnterpriseOnboardingScreen();
  [ChromeEarlGrey waitForMatcher:HistoryScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:IdentityDiscMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
  [SigninEarlGrey verifySignedInWithFakeIdentity:managedIdentity];

  // Switch back to the personal profile without clearing
  // `prefs::kLastSigninTimestamp` and without skipping the 28-day time check.
  OpenAccountMenu();
  [[EarlGrey selectElementWithMatcher:AccountMenuSecondaryAccountMatcher(
                                          primaryIdentity, /*managed=*/false)]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForCurrentProfileName:personalProfileName];
  [SigninEarlGrey verifySignedInWithFakeIdentity:primaryIdentity];
  [ChromeEarlGreyUI waitForAppToIdle];

  // Verify that the promo is not shown a second time in the same run.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::SigninScreenPromoMatcher()]
      assertWithMatcher:grey_nil()];

  // Relaunch and verify that switching back to the personal profile did not
  // delay the promo on the next startup.
  [self relaunchWithIdentities:@[
    primaryIdentity, targetIdentity, managedIdentity
  ]
                targetIdentity:targetIdentity];
  [ChromeEarlGrey waitForMatcher:chrome_test_util::SigninScreenPromoMatcher()];
}

#pragma mark - Helpers

// Registers `identities`, signs in with `primaryIdentity`, marks parental
// controls as `@NO` for `primaryIdentity`, clears
// `prefs::kLastSigninTimestamp`, and relaunches with `targetIdentity` as the
// preferred switching candidate.
- (void)setUpAndRelaunchWithPrimaryIdentity:(FakeSystemIdentity*)primaryIdentity
                                 identities:
                                     (NSArray<FakeSystemIdentity*>*)identities
                             targetIdentity:
                                 (FakeSystemIdentity*)targetIdentity {
  for (FakeSystemIdentity* identity in identities) {
    [SigninEarlGrey addFakeIdentity:identity];
  }
  [SigninEarlGrey signinWithFakeIdentity:primaryIdentity];
  [SigninEarlGrey setCapabilities:@{
    @(kIsSubjectToParentalControlsCapabilityName) : @NO,
  }
                      forIdentity:primaryIdentity];
  // Clears the last sign-in timestamp, so that the promo is not suppressed by
  // the recent sign-in.
  [ChromeEarlGrey clearUserPrefWithName:prefs::kLastSigninTimestamp];
  // The promo is only evaluated at startup.
  [self relaunchWithIdentities:identities targetIdentity:targetIdentity];
}

// Relaunches the app with `identities` on the device and `targetIdentity` as
// the preferred account for switching, so that the promo is evaluated at
// startup.
- (void)relaunchWithIdentities:(NSArray<FakeSystemIdentity*>*)identities
                targetIdentity:(FakeSystemIdentity*)targetIdentity {
  // Background the app before killing it so the clean-exit beacon is recorded
  // (`ShouldPromoManagerDisplayPromos()` requires `WasLastShutdownClean()`),
  // while using `ForceRelaunchByKilling` instead of
  // `ForceRelaunchByCleanShutdown` to avoid crashing in `+gracefulTerminate`
  // (https://crbug.com/527964556).
  [ChromeEarlGrey saveSessionImmediately];
  GREYAssertTrue([[AppLaunchManager sharedManager] backgroundApplication],
                 @"Failed to background application.");
  AppLaunchConfiguration config = [self appConfigurationForTestCase];
  config.relaunch_policy = ForceRelaunchByKilling;
  config.additional_args.push_back(
      base::StrCat({"-", test_switches::kAddFakeIdentitiesAtStartup, "=",
                    [FakeSystemIdentity encodeIdentitiesToBase64:identities]}));
  config.additional_args.push_back(
      base::StrCat({"-", test_switches::kPreferredAccountForSwitchingGaiaId,
                    "=", targetIdentity.gaiaId.ToString()}));
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];
}

@end
