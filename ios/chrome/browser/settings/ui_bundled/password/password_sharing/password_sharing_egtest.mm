// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/test/ios/wait_util.h"
#import "build/branding_buildflags.h"
#import "components/password_manager/core/common/password_manager_pref_names.h"
#import "components/strings/grit/components_strings.h"
#import "components/sync/base/features.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/device_reauth/test/reauthentication_app_interface.h"
#import "ios/chrome/browser/settings/ui_bundled/elements/elements_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_details/password_details_table_view_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_manager_egtest_utils.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_settings_app_interface.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_sharing/password_sharing_constants.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/common/string_util.h"
#import "ios/chrome/common/ui/confirmation_alert/constants.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/earl_grey/test_switches.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ui/base/l10n/l10n_util.h"

#if !BUILDFLAG(GOOGLE_CHROME_BRANDING)
#import "components/password_manager/core/browser/password_manager_switches.h"
#endif  // !BUILDFLAG(GOOGLE_CHROME_BRANDING)

namespace {

using ::base::test::ios::kWaitForActionTimeout;
using ::chrome_test_util::NavigationBarCancelButton;
using ::chrome_test_util::PasswordsTableViewMatcher;
using ::password_manager_test_utils::EditDoneButton;
using ::password_manager_test_utils::kScrollAmount;
using ::password_manager_test_utils::NavigationBarEditButton;
using ::password_manager_test_utils::OpenPasswordManager;
using ::password_manager_test_utils::PasswordDetailsShareButtonMatcher;
using ::password_manager_test_utils::PasswordDetailsTableViewMatcher;
using ::password_manager_test_utils::SaveExamplePasskeyToStore;
using ::password_manager_test_utils::SavePasswordFormToProfileStore;

// Matcher for Password Sharing First Run.
id<GREYMatcher> PasswordSharingFirstRunMatcher() {
  return grey_accessibilityLabel(
      l10n_util::GetNSString(IDS_IOS_PASSWORD_SHARING_FIRST_RUN_TITLE));
}

// Matcher for the UITableView inside the Family Picker View.
id<GREYMatcher> FamilyPickerTableViewMatcher() {
  return grey_accessibilityID(kFamilyPickerTableViewID);
}

// Matcher for the Password Picker View.
id<GREYMatcher> PasswordPickerViewMatcher() {
  return grey_accessibilityID(kPasswordPickerViewID);
}

// Taps the credential entry matching `domain` and waits for the navigation
// push transition to the Password Details view to finish.
void TapCredentialEntryWithDomain(NSString* domain) {
  [[[EarlGrey
      selectElementWithMatcher:grey_allOf(grey_accessibilityID(domain),
                                          grey_accessibilityTrait(
                                              UIAccessibilityTraitButton),
                                          grey_sufficientlyVisible(), nil)]
         usingSearchAction:grey_scrollInDirection(kGREYDirectionDown,
                                                  kScrollAmount)
      onElementWithMatcher:PasswordsTableViewMatcher()]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:PasswordsTableViewMatcher()];
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      PasswordDetailsTableViewMatcher()];
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:NavigationBarEditButton()];
}

// Unless it's a first time sharing run or sharing is disabled by enterprise,
// the beginning of the sharing flow happens in the following order:
// 1) User taps the share button.
// 2) Share button turns into a spinner for at least 0.5s (for UX purposes).
// 3) Spinner turns back into a share button (when sharing data is fetched).
// 4) Appropriate view is displayed (based on user's family status).
//
// This helper simulates 1) and makes sure that 3) happens, so that tests can
// interact with the view displayed in 4).
void TapShareButtonAndWaitForSpinnerToDisappear() {
  id<GREYMatcher> shareButtonMatcher = PasswordDetailsShareButtonMatcher();
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:shareButtonMatcher];
  [[EarlGrey selectElementWithMatcher:shareButtonMatcher]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:shareButtonMatcher];
}

}  // namespace

// Test case for the Password Sharing flow.
@interface PasswordSharingTestCase : ChromeTestCase

- (void)saveExamplePasswordToProfileStoreAndOpenDetails;

- (void)saveExamplePasswordsToProfileStoreAndOpenDetails;

- (void)saveExamplePasskeyToStoreAndOpenDetails;

- (void)saveExamplePasskeyAndPasswordToStoreAndOpenDetails;

@end

@implementation PasswordSharingTestCase

- (void)saveExamplePasswordToProfileStoreAndOpenDetails {
  // Mock successful reauth for opening the Password Manager.
  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  SavePasswordFormToProfileStore();
  OpenPasswordManager();
  TapCredentialEntryWithDomain(@"example.com");
}

- (void)saveExamplePasswordsToProfileStoreAndOpenDetails {
  // Mock successful reauth for opening the Password Manager.
  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  SavePasswordFormToProfileStore(/*password=*/@"password1",
                                 /*username=*/@"username1");
  SavePasswordFormToProfileStore(/*password=*/@"password2",
                                 /*username=*/@"username2");
  OpenPasswordManager();
  TapCredentialEntryWithDomain(@"example.com, 2 accounts");
}

- (void)saveExamplePasskeyToStoreAndOpenDetails {
  // Mock successful reauth for opening the Password Manager.
  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  SaveExamplePasskeyToStore();
  OpenPasswordManager();
  TapCredentialEntryWithDomain(@"example.com");
}

- (void)saveExamplePasskeyAndPasswordToStoreAndOpenDetails {
  // Mock successful reauth for opening the Password Manager.
  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  SaveExamplePasskeyToStore();
  SavePasswordFormToProfileStore();
  OpenPasswordManager();
  TapCredentialEntryWithDomain(@"example.com, 2 accounts");
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  config.relaunch_policy = NoForceRelaunchAndResetState;
  // Make recipients fetcher return `FetchFamilyMembersRequestStatus::kSuccess`
  // by default. Individual tests can override it.
  config.additional_args.push_back(std::string("-") +
                                   test_switches::kFamilyStatus + "=1");
#if !BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // Make tests run on unbranded builds.
  config.additional_args.push_back(
      std::string("-") + password_manager::kEnableShareButtonUnbranded);
#endif  // !BUILDFLAG(GOOGLE_CHROME_BRANDING)

  return config;
}

- (void)setUp {
  [super setUp];

  // Make sure the following pref is in its non-default state (which should be
  // the case for all tests that do not test the first run experience flow).
  [ChromeEarlGrey setBoolValue:YES
                   forUserPref:prefs::kPasswordSharingFlowHasBeenEntered];
  // Make sure the password sharing pref is in its default state.
  [ChromeEarlGrey
      setBoolValue:YES
       forUserPref:password_manager::prefs::kPasswordSharingEnabled];
}

- (void)tearDownHelper {
  [PasswordSettingsAppInterface clearPasskeyStore];

  // Reset preference to its non-default state (which should be the case
  // for all tests that do not test the first run experience flow).
  [ChromeEarlGrey setBoolValue:YES
                   forUserPref:prefs::kPasswordSharingFlowHasBeenEntered];
  // Reset the password sharing pref to its default state.
  [ChromeEarlGrey
      setBoolValue:YES
       forUserPref:password_manager::prefs::kPasswordSharingEnabled];

  [super tearDownHelper];
}

- (void)testShareButtonVisibility {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
}

- (void)testShareButtonVisibilityForSignedOutUser {
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_not(grey_sufficientlyVisible())];
}

- (void)testShareButtonVisibilityForUserOptedInToAccountStorage {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fake_identity];

  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
}

- (void)testShareButtonVisibilityWithSharingPolicyDisabled {
  [ChromeEarlGrey
      setBoolValue:NO
       forUserPref:password_manager::prefs::kPasswordSharingEnabled];

  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  // Share button should be visible and display the policy info popup upon tap.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
  TapShareButtonAndWaitForSpinnerToDisappear();

  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kEnterpriseInfoBubbleViewId)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

- (void)testShareButtonVisibilityDuringPasswordEditing {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Share button should not be visible during password details editing.
  [[EarlGrey selectElementWithMatcher:NavigationBarEditButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_not(grey_sufficientlyVisible())];

  // Share button should be visible again after editing is confirmed.
  [[EarlGrey selectElementWithMatcher:EditDoneButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // The same behaviour should be observed if editing is cancelled.
  [[EarlGrey selectElementWithMatcher:NavigationBarEditButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_not(grey_sufficientlyVisible())];
  [[EarlGrey selectElementWithMatcher:NavigationBarCancelButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
}

- (void)testShareButtonDisabledWithJustPasskeys {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasskeyToStoreAndOpenDetails];

  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_not(grey_enabled())];
}

- (void)testShareButtonEnabledWithMixOfPasswordsAndPasskeys {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasskeyAndPasswordToStoreAndOpenDetails];

  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_enabled()];
}

- (void)testFamilyPickerCancelFlow {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  TapShareButtonAndWaitForSpinnerToDisappear();

  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kFamilyPickerCancelButtonID)]
      performAction:grey_tap()];

  // Check that the current view is the password details view.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsTableViewMatcher()]
      assertWithMatcher:grey_notNil()];
}

- (void)testPasswordPickerCancelFlow {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordsToProfileStoreAndOpenDetails];

  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
  TapShareButtonAndWaitForSpinnerToDisappear();

  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPasswordPickerCancelButtonID)]
      performAction:grey_tap()];

  // Check that the current view is the password details view.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsTableViewMatcher()]
      assertWithMatcher:grey_notNil()];
}

- (void)testFamilyPickerSwipeToDismissFlow {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  TapShareButtonAndWaitForSpinnerToDisappear();

  [[EarlGrey selectElementWithMatcher:FamilyPickerTableViewMatcher()]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];

  // Check that the current view is the password details view.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsTableViewMatcher()]
      assertWithMatcher:grey_notNil()];
}

- (void)testFamilyPromoSwipeToDismissFlow {
  // Override family status with `FetchFamilyMembersRequestStatus::kNoFamily`.
  AppLaunchConfiguration config = [self appConfigurationForTestCase];
  config.additional_args.push_back(std::string("-") +
                                   test_switches::kFamilyStatus + "=3");
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];
  [ChromeEarlGrey setBoolValue:YES
                   forUserPref:prefs::kPasswordSharingFlowHasBeenEntered];

  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  TapShareButtonAndWaitForSpinnerToDisappear();

  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(kFamilyPromoViewID)]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];

  // Check that the current view is the password details view.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsTableViewMatcher()]
      assertWithMatcher:grey_notNil()];
}

- (void)testPasswordPickerSwipeToDismissFlow {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordsToProfileStoreAndOpenDetails];

  TapShareButtonAndWaitForSpinnerToDisappear();

  [[EarlGrey selectElementWithMatcher:PasswordPickerViewMatcher()]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];

  // Check that the current view is the password details view.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsTableViewMatcher()]
      assertWithMatcher:grey_notNil()];
}

- (void)testSharingStatusSwipeToDismissFlow {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  TapShareButtonAndWaitForSpinnerToDisappear();

  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(@"user1@gmail.com")]
      performAction:grey_tap()];

  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(kFamilyPickerShareButtonID)]
      performAction:grey_tap()];

  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(kSharingStatusViewID)]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];

  // Check that the current view is the password details view.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsTableViewMatcher()]
      assertWithMatcher:grey_notNil()];
}

- (void)testFetchingRecipientsNoFamilyStatus {
  // Override family status with `FetchFamilyMembersRequestStatus::kNoFamily`.
  AppLaunchConfiguration config = [self appConfigurationForTestCase];
  config.additional_args.push_back(std::string("-") +
                                   test_switches::kFamilyStatus + "=3");
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];
  [ChromeEarlGrey setBoolValue:YES
                   forUserPref:prefs::kPasswordSharingFlowHasBeenEntered];

  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  TapShareButtonAndWaitForSpinnerToDisappear();

  // Check that the family promo view was displayed.
  [[EarlGrey selectElementWithMatcher:
                 grey_allOf(grey_accessibilityID(
                                kConfirmationAlertTitleAccessibilityIdentifier),
                            grey_accessibilityLabel(l10n_util::GetNSString(
                                IDS_IOS_PASSWORD_SHARING_FAMILY_PROMO_TITLE)),
                            nil)] assertWithMatcher:grey_sufficientlyVisible()];

  // Click the "Got It" button.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackPrimaryButton()]
      performAction:grey_tap()];

  // Check that the current view is the password details view.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsTableViewMatcher()]
      assertWithMatcher:grey_notNil()];
}

- (void)testTappingGotItInFamilyPromoInviteMembersView {
  // Override family status with
  // `FetchFamilyMembersRequestStatus::kNoOtherFamilyMembers`.
  AppLaunchConfiguration config = [self appConfigurationForTestCase];
  config.additional_args.push_back(std::string("-") +
                                   test_switches::kFamilyStatus + "=5");
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];
  [ChromeEarlGrey setBoolValue:YES
                   forUserPref:prefs::kPasswordSharingFlowHasBeenEntered];

  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  TapShareButtonAndWaitForSpinnerToDisappear();

  // Check that the family promo view was displayed.
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(
              grey_accessibilityID(
                  kConfirmationAlertTitleAccessibilityIdentifier),
              grey_accessibilityLabel(l10n_util::GetNSString(
                  IDS_IOS_PASSWORD_SHARING_FAMILY_PROMO_INVITE_MEMBERS_TITLE)),
              nil)] assertWithMatcher:grey_sufficientlyVisible()];

  // Click the "Got It" button.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackPrimaryButton()]
      performAction:grey_tap()];

  // Check that the current view is the password details view.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsTableViewMatcher()]
      assertWithMatcher:grey_notNil()];
}

- (void)testFetchingRecipientsError {
  // Override family status with `FetchFamilyMembersRequestStatus::kUnknown`.
  AppLaunchConfiguration config = [self appConfigurationForTestCase];
  config.additional_args.push_back(std::string("-") +
                                   test_switches::kFamilyStatus + "=0");
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];
  [ChromeEarlGrey setBoolValue:YES
                   forUserPref:prefs::kPasswordSharingFlowHasBeenEntered];

  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  TapShareButtonAndWaitForSpinnerToDisappear();

  // Check that the error view was displayed and close it.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityLabel(l10n_util::GetNSString(
                     IDS_IOS_PASSWORD_SHARING_FETCHING_RECIPIENTS_ERROR_TITLE))]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::AlertItemWithAccessibilityLabelId(
                     IDS_CANCEL)] performAction:grey_tap()];

  // Check that the current view is the password details view.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsTableViewMatcher()]
      assertWithMatcher:grey_notNil()];
}

- (void)testPasswordSharingSuccess {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
  TapShareButtonAndWaitForSpinnerToDisappear();

  // Make sure that the share button is disabled before the recipient selection
  // and enabled after.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(kFamilyPickerShareButtonID)]
      assertWithMatcher:grey_not(grey_enabled())];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(@"user1@gmail.com")]
      performAction:grey_tap()];
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(kFamilyPickerShareButtonID)]
      assertWithMatcher:grey_enabled()];

  // Initiate sharing and wait for the animation to finish.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(kFamilyPickerShareButtonID)]
      performAction:grey_tap()];
  GREYCondition* waitForAnimationEnding = [GREYCondition
      conditionWithName:@"Wait for sharing animation to end"
                  block:^{
                    NSError* error = nil;
                    [[EarlGrey
                        selectElementWithMatcher:
                            grey_allOf(
                                grey_accessibilityLabel(l10n_util::GetNSString(
                                    IDS_IOS_PASSWORD_SHARING_SUCCESS_TITLE)),
                                grey_kindOfClassName(@"UILabel"), nil)]
                        assertWithMatcher:grey_sufficientlyVisible()
                                    error:&error];
                    return error == nil;
                  }];
  GREYAssertTrue([waitForAnimationEnding
                     waitWithTimeout:kWaitForActionTimeout.InSecondsF()],
                 @"Animation did not finish.");

  // Dismiss the success status view and check that the password details view is
  // currently displayed.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(kSharingStatusDoneButtonID)]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:PasswordDetailsTableViewMatcher()]
      assertWithMatcher:grey_notNil()];
}

- (void)testNavigationBetweenPasswordAndFamilyPicker {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordsToProfileStoreAndOpenDetails];

  TapShareButtonAndWaitForSpinnerToDisappear();

  // Check that the next button is enabled by default.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPasswordPickerNextButtonID)]
      assertWithMatcher:grey_enabled()];

  // Select second row and click "Next".
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(grey_accessibilityID(@"username2"),
                                          grey_sufficientlyVisible(), nil)]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPasswordPickerNextButtonID)]
      performAction:grey_tap()];

  // Tap "Back" in family picker view and confirm it opens password picker.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(kFamilyPickerBackButtonID)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(kFamilyPickerBackButtonID)]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPasswordPickerNextButtonID)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

- (void)testTappingFamilyPickerIneligibleRecipientInfoPopup {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
  TapShareButtonAndWaitForSpinnerToDisappear();

  // Scroll down to the last recipient (the ineligible ones are on the bottom).
  [[EarlGrey selectElementWithMatcher:FamilyPickerTableViewMatcher()]
      performAction:grey_scrollToContentEdge(kGREYContentEdgeBottom)];

  // Tap on the info button next to the ineligible recipient row.
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(grey_accessibilityID([NSString
                         stringWithFormat:@"%@ %@", kFamilyPickerInfoButtonID,
                                          @"user4@gmail.com"]),
                     grey_kindOfClass([UIButton class]), nil)]
      performAction:grey_tap()];

  // Check that the info popup about ineligibility is visible.
  [[EarlGrey
      selectElementWithMatcher:
          grey_text(ParseStringWithLinks(
                        l10n_util::GetNSString(
                            IDS_IOS_PASSWORD_SHARING_FAMILY_MEMBER_INELIGIBLE))
                        .string)] assertWithMatcher:grey_sufficientlyVisible()];
}

- (void)testTappingCancelInFirstRunExperienceView {
  [ChromeEarlGrey setBoolValue:NO
                   forUserPref:prefs::kPasswordSharingFlowHasBeenEntered];

  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  TapShareButtonAndWaitForSpinnerToDisappear();

  // Tap the cancel button.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackSecondaryButton()]
      performAction:grey_tap()];

  // Check that the current view is the password details view.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsTableViewMatcher()]
      assertWithMatcher:grey_notNil()];

  // Tap the share button again and verify that the first run view is still
  // displayed since it was not acknowledged.
  TapShareButtonAndWaitForSpinnerToDisappear();
  [[EarlGrey selectElementWithMatcher:PasswordSharingFirstRunMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
}

- (void)testTappingShareInFirstRunExperienceView {
  [ChromeEarlGrey setBoolValue:NO
                   forUserPref:prefs::kPasswordSharingFlowHasBeenEntered];

  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  // The first run view is presented directly, without a spinner, so wait for
  // it rather than for the share button it covers.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      PasswordSharingFirstRunMatcher()];

  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackPrimaryButton()]
      performAction:grey_tap()];

  // Check that the current view is the family picker view.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:FamilyPickerTableViewMatcher()
                                  timeout:kWaitForActionTimeout];

  // Tap the cancel button and wait for the family picker to be dismissed before
  // starting the next share flow.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kFamilyPickerCancelButtonID)]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:FamilyPickerTableViewMatcher()];

  // Tap the share button in password details view and verify that the first run
  // view will not be displayed anymore since it was acknowledged. Wait for the
  // family picker itself rather than for the share button, which stays covered
  // by the presented sheet.
  [[EarlGrey selectElementWithMatcher:PasswordDetailsShareButtonMatcher()]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:FamilyPickerTableViewMatcher()
                                  timeout:kWaitForActionTimeout];
  [[EarlGrey selectElementWithMatcher:PasswordSharingFirstRunMatcher()]
      assertWithMatcher:grey_nil()];
}

- (void)testFirstRunExperienceViewDismissedForAuthentication {
  [ChromeEarlGrey setBoolValue:NO
                   forUserPref:prefs::kPasswordSharingFlowHasBeenEntered];

  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  TapShareButtonAndWaitForSpinnerToDisappear();

  [[EarlGrey selectElementWithMatcher:PasswordSharingFirstRunMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Background then foreground app so reauthentication UI is displayed.
  [[AppLaunchManager sharedManager] backgroundAndForegroundApp];

  // Check that first run experience is gone and password details is visible.
  [[EarlGrey selectElementWithMatcher:PasswordSharingFirstRunMatcher()]
      assertWithMatcher:grey_nil()];

  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPasswordDetailsViewControllerID)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

- (void)testFamilyPickerViewDismissedForAuthentication {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordToProfileStoreAndOpenDetails];

  TapShareButtonAndWaitForSpinnerToDisappear();

  [[EarlGrey selectElementWithMatcher:FamilyPickerTableViewMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Background then foreground app so reauthentication UI is displayed.
  [[AppLaunchManager sharedManager] backgroundAndForegroundApp];

  // Check that the family picker is gone and password details is visible.
  [[EarlGrey selectElementWithMatcher:FamilyPickerTableViewMatcher()]
      assertWithMatcher:grey_nil()];

  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPasswordDetailsViewControllerID)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

- (void)testPasswordPickerViewDismissedForAuthentication {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [self saveExamplePasswordsToProfileStoreAndOpenDetails];

  TapShareButtonAndWaitForSpinnerToDisappear();

  [[EarlGrey selectElementWithMatcher:PasswordPickerViewMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Background then foreground app so reauthentication UI is displayed.
  [[AppLaunchManager sharedManager] backgroundAndForegroundApp];

  // Check that the password picker is gone and password details is visible.
  [[EarlGrey selectElementWithMatcher:PasswordPickerViewMatcher()]
      assertWithMatcher:grey_nil()];

  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPasswordDetailsViewControllerID)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

@end
