// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/signin/public/base/signin_metrics.h"
#import "components/sync/base/user_selectable_type.h"
#import "ios/chrome/browser/authentication/history_sync/public/pref_names.h"
#import "ios/chrome/browser/authentication/test/expected_signin_histograms.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/authentication/test/signin_matchers.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/test_constants.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/earl_grey/test_switches.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// The primary identity. It has no names, so the alert's primary button uses
// a fixed label.
FakeSystemIdentity* const kPrimaryIdentity =
    [FakeSystemIdentity fakeIdentityWithMissingNames];

}  // namespace

@interface PostRestoreSigninTestCase : ChromeTestCase
@end

@implementation PostRestoreSigninTestCase

// Signs in with `kPrimaryIdentity`, sets pre-restore history/tabs sync state,
// and relaunches Chrome to simulate a device restore.
- (void)simulatePostRestoreWithHistorySyncEnabled:(BOOL)historySyncEnabled {
  [SigninEarlGrey signinWithFakeIdentity:kPrimaryIdentity];
  [SigninEarlGrey setSelectedType:syncer::UserSelectableType::kHistory
                          enabled:historySyncEnabled];
  [SigninEarlGrey setSelectedType:syncer::UserSelectableType::kTabs
                          enabled:historySyncEnabled];

  // Create the config to relaunch Chrome without `kPrimaryIdentity` to simulate
  // the restore.
  AppLaunchConfiguration config;
  config.relaunch_policy = ForceRelaunchByCleanShutdown;

  config.additional_args.push_back(std::string("-") +
                                   test_switches::kSimulatePostDeviceRestore);
  // The post-restore signin alert is a promo, and promo are implemented as IPH.
  // All IPH are disabled by default in EGtests. This flag enable this
  // particular IPH.
  config.additional_args.push_back(std::string("-") +
                                   test_switches::kEnableIPH +
                                   "=IPH_iOSPromoPostRestore");

  // Relaunch the app to take the configuration into account.
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);

  [SigninEarlGrey verifySignedOut];
  [[EarlGrey selectElementWithMatcher:
                 grey_text(l10n_util::GetNSString(
                     IDS_IOS_POST_RESTORE_SIGN_IN_ALERT_PROMO_TITLE))]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Taps 'Continue' on the post-restore alert and re-adds `kPrimaryIdentity`.
- (void)tapContinueAndAddPrimaryAccount {
  // Tap on 'Continue' to present the add account view. `kPrimaryIdentity` has
  // no given name, so the button uses the short label.
  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::AlertItemWithAccessibilityLabelId(
              IDS_IOS_POST_RESTORE_SIGN_IN_FULLSCREEN_PRIMARY_ACTION_SHORT)]
      performAction:grey_tap()];

  // Add back `kPrimaryIdentity`.
  [SigninEarlGreyUI addFakeAccountInFakeAddAccountMenu:kPrimaryIdentity];
}

// Verifies sign-in completion, histograms, and the resulting history/tabs sync
// state.
- (void)verifyPostRestoreSigninWithHistorySyncEnabled:(BOOL)expectedEnabled {
  [SigninEarlGrey verifySignedInWithFakeIdentity:kPrimaryIdentity];
  GREYAssertEqual(
      [SigninEarlGrey
          isSelectedTypeEnabled:syncer::UserSelectableType::kHistory],
      expectedEnabled,
      expectedEnabled ? @"History sync should be enabled."
                      : @"History sync should be disabled.");
  GREYAssertEqual(
      [SigninEarlGrey isSelectedTypeEnabled:syncer::UserSelectableType::kTabs],
      expectedEnabled,
      expectedEnabled ? @"Tabs sync should be enabled."
                      : @"Tabs sync should be disabled.");

  ExpectedSigninHistograms* expecteds = [[ExpectedSigninHistograms alloc]
      initWithAccessPoint:signin_metrics::AccessPoint::
                              kPostDeviceRestoreSigninPromo];
  expecteds.signinSigninStartedAccessPoint = 1;
  expecteds.signinSignInStarted = 1;
  expecteds.signinSignInCompleted = 1;
  // TODO(crbug.com/41493423): We should log that the signin was offered.
  [SigninEarlGrey assertExpectedSigninHistograms:expecteds];
}

// Taps 'Continue', re-adds `kPrimaryIdentity`, accepts or declines History
// Sync, and verifies sign-in histograms and the resulting history/tabs sync
// state.
- (void)continueSignInAndAcceptHistorySync:(BOOL)acceptHistorySync {
  [self tapContinueAndAddPrimaryAccount];

  id<GREYMatcher> buttonMatcher =
      acceptHistorySync ? chrome_test_util::ButtonStackPrimaryButton()
                        : chrome_test_util::ButtonStackSecondaryButton();
  [[[EarlGrey selectElementWithMatcher:buttonMatcher]
         usingSearchAction:chrome_test_util::HistoryOptInScrollDown()
      onElementWithMatcher:chrome_test_util::HistoryOptInPromoMatcher()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:
                      chrome_test_util::HistoryOptInPromoMatcher()];

  [self verifyPostRestoreSigninWithHistorySyncEnabled:acceptHistorySync];
}

// Tests that declining History Sync keeps History and Tabs Sync disabled even
// when it was enabled before device restore.
- (void)testContinueDeclineHistorySyncWhenPreviouslyEnabled {
  [self simulatePostRestoreWithHistorySyncEnabled:YES];
  [self continueSignInAndAcceptHistorySync:NO];
}

// Tests that accepting History Sync keeps History and Tabs Sync enabled even
// when it was disabled before device restore.
- (void)testContinueAcceptHistorySyncWhenPreviouslyDisabled {
  [self simulatePostRestoreWithHistorySyncEnabled:NO];
  [self continueSignInAndAcceptHistorySync:YES];
}

// Tests that History Sync opt-in is still presented when it was enabled before
// restore even if the decline limit was previously reached, and respects a
// subsequent decline.
- (void)testContinueShowsHistorySyncWhenPreviouslyEnabledAtDeclineLimit {
  [ChromeEarlGrey
      setIntegerValue:2
          forUserPref:history_sync_prefs::kHistorySyncSuccessiveDeclineCount];
  [self simulatePostRestoreWithHistorySyncEnabled:YES];
  [self continueSignInAndAcceptHistorySync:NO];
}

// Tests that History Sync opt-in is skipped when it was disabled before restore
// and the decline limit was previously reached.
- (void)testContinueSkipsHistorySyncWhenPreviouslyDisabledAtDeclineLimit {
  [ChromeEarlGrey
      setIntegerValue:2
          forUserPref:history_sync_prefs::kHistorySyncSuccessiveDeclineCount];
  [self simulatePostRestoreWithHistorySyncEnabled:NO];
  [self tapContinueAndAddPrimaryAccount];

  [self verifyPostRestoreSigninWithHistorySyncEnabled:NO];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::HistoryOptInPromoMatcher()]
      assertWithMatcher:grey_notVisible()];
}

// Tests that cancel does not open the add account view.
- (void)testCancel {
  [self simulatePostRestoreWithHistorySyncEnabled:NO];
  // Tap on 'Cancel' to present the add account view.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::AlertItemWithAccessibilityLabelId(
                     IDS_IOS_POST_RESTORE_SIGN_IN_ALERT_PROMO_CANCEL_ACTION)]
      performAction:grey_tap()];

  // Ensure the fake add-account menu is
  // not displayed. The absence of the "add
  // account" accessibility button on screen verifies that the screen
  // was not shown.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kFakeAuthCancelButtonIdentifier)]
      assertWithMatcher:grey_nil()];

  ExpectedSigninHistograms* expecteds = [[ExpectedSigninHistograms alloc]
      initWithAccessPoint:signin_metrics::AccessPoint::
                              kPostDeviceRestoreSigninPromo];
  // TODO(crbug.com/41493423): We should log that the signin was offered.
  [SigninEarlGrey assertExpectedSigninHistograms:expecteds];
}

@end
