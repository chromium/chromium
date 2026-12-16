// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <XCTest/XCTest.h>

#import "base/ios/ios_util.h"
#import "base/logging.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/signin/internal/identity_manager/account_capabilities_constants.h"
#import "components/translate/core/browser/translate_pref_names.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_constants.h"
#import "ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_constants.h"
#import "ios/chrome/browser/infobars/ui_bundled/infobar_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/infobars/ui_bundled/modals/infobar_modal_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/alert_constants.h"
#import "ios/chrome/browser/permissions/ui_bundled/permissions_app_interface.h"
#import "ios/chrome/browser/permissions/ui_bundled/permissions_constants.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_actions.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/scoped_eg_synchronization_disabler.h"
#import "ios/testing/earl_grey/app_launch_configuration.h"
#import "ios/testing/earl_grey/disabled_test_macros.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/web/public/permissions/permissions.h"
#import "net/test/embedded_test_server/default_handlers.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

using ::base::test::ios::kWaitForPageLoadTimeout;
using ::base::test::ios::kWaitForUIElementTimeout;
using ::base::test::ios::WaitUntilConditionOrTimeout;

// Matcher for banner shown when camera permission is enabled.
id<GREYMatcher> InfobarBannerCameraOnly() {
  return grey_allOf(
      grey_accessibilityID(kInfobarBannerLabelsStackViewIdentifier),
      grey_accessibilityLabel(l10n_util::GetNSString(
          IDS_IOS_PERMISSIONS_INFOBAR_BANNER_CAMERA_ACCESSIBLE)),
      nil);
}

// Matcher for banner shown when microphone permission is enabled.
id<GREYMatcher> InfobarBannerMicrophoneOnly() {
  return grey_allOf(
      grey_accessibilityID(kInfobarBannerLabelsStackViewIdentifier),
      grey_accessibilityLabel(l10n_util::GetNSString(
          IDS_IOS_PERMISSIONS_INFOBAR_BANNER_MICROPHONE_ACCESSIBLE)),
      nil);
}

// Matcher for banner shown when both camera and microphone permissions are
// enabled.
id<GREYMatcher> InfobarBannerCameraAndMicrophone() {
  return grey_allOf(
      grey_accessibilityID(kInfobarBannerLabelsStackViewIdentifier),
      grey_accessibilityLabel(l10n_util::GetNSString(
          IDS_IOS_PERMISSIONS_INFOBAR_BANNER_CAMERA_AND_MICROPHONE_ACCESSIBLE)),
      nil);
}

// Matcher for infobar banner "Edit" button.
id<GREYMatcher> InfobarBannerEditButton() {
  return grey_accessibilityID(kInfobarBannerAcceptButtonIdentifier);
}

// Matcher for camera infobar badge with acceptance state `accepted`;
id<GREYMatcher> CameraBadge(BOOL accepted) {
  NSString* axid =
      accepted ? kBadgeButtonPermissionsCameraAcceptedAccessibilityIdentifier
               : kBadgeButtonPermissionsCameraAccessibilityIdentifier;
  return grey_accessibilityID(axid);
}

// Matcher for microphone infobar badge with acceptance state `accepted`;
id<GREYMatcher> MicrophoneBadge(BOOL accepted) {
  NSString* axid =
      accepted
          ? kBadgeButtonPermissionsMicrophoneAcceptedAccessibilityIdentifier
          : kBadgeButtonPermissionsMicrophoneAccessibilityIdentifier;
  return grey_accessibilityID(axid);
}

// Matcher infobar modal camera permissions switch.
id<GREYMatcher> InfobarModalCameraPermissionsSwitch(BOOL isOn) {
  return chrome_test_util::TableViewSwitchCell(
      kInfobarModalCameraSwitchAccessibilityIdentifier, isOn);
}

// Matcher infobar modal microphone permissions switch.
id<GREYMatcher> InfobarModalMicrophonePermissionsSwitch(BOOL isOn) {
  return chrome_test_util::TableViewSwitchCell(
      kInfobarModalMicrophoneSwitchAccessibilityIdentifier, isOn);
}

// Taps "Done" button to dismiss modal when shown.
void TapDoneButtonOnInfobarModal() {
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(kInfobarModalCancelButton)]
      performAction:grey_tap()];
}

// Waits for an action sheet item matching `matcher` to be visible and enabled.
// `UIAlertController` action views are not `UIControl` subclasses, so enabled
// state is reflected by the absence of `UIAccessibilityTraitNotEnabled`.
void WaitForEnabledActionSheetItem(id<GREYMatcher> matcher) {
  id<GREYMatcher> enabled_matcher = grey_allOf(
      grey_not(grey_accessibilityTrait(UIAccessibilityTraitNotEnabled)),
      matcher, nil);
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:enabled_matcher];
}

// Waits for the action sheet item with `title_id` to become enabled, taps it,
// and waits for the permissions action sheet to disappear.
void TapPermissionsActionSheetItem(int title_id) {
  id<GREYMatcher> item_matcher =
      chrome_test_util::ActionSheetItemWithAccessibilityLabelId(title_id);
  WaitForEnabledActionSheetItem(item_matcher);
  [[EarlGrey selectElementWithMatcher:item_matcher] performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(kPermissionsDialogAccessibilityIdentifier)];
}

// Waits for the active tab's microphone permission state to match
// `expected_state`.
void WaitForMicrophonePermissionState(web::PermissionState expected_state) {
  ConditionBlock condition = ^{
    NSDictionary<NSNumber*, NSNumber*>* states =
        [PermissionsAppInterface statesForAllPermissions];
    return [states[@(web::PermissionMicrophone)]
        isEqualToNumber:@(expected_state)];
  };
  bool reached =
      WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, condition);
  NSDictionary<NSNumber*, NSNumber*>* states =
      [PermissionsAppInterface statesForAllPermissions];
  GREYAssertEqualObjects(@(expected_state),
                         states[@(web::PermissionMicrophone)],
                         @"Unexpected microphone permission state.");
  GREYAssertTrue(reached,
                 @"Timed out waiting for microphone permission state.");
}

}  // namespace

// This test tests the infobar banner, modal and badge behaviors related to
// permissions.
@interface PermissionsTestCase : ChromeTestCase
@end

@implementation PermissionsTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  // `PermissionsTestCase` tests the legacy permissions infobar modal, location
  // bar badge states, and per-navigation permission reset flows, which are
  // bypassed when `kDomainLevelSitePermissions` or `kPageActionMenu` are
  // enabled.
  config.features_disabled.push_back(kDomainLevelSitePermissions);
  config.features_disabled.push_back(kPageActionMenu);
  config.features_enabled.push_back(kGeminiKillSwitch);
  return config;
}

- (void)setUp {
  [super setUp];
  // Disable translate to avoid the translate badge showing automatically.
  [ChromeEarlGrey setBoolValue:NO
                   forUserPref:translate::prefs::kOfferTranslateEnabled];
}

- (void)tearDownHelper {
  // Reactivate translation.
  [ChromeEarlGrey setBoolValue:YES
                   forUserPref:translate::prefs::kOfferTranslateEnabled];
  [super tearDownHelper];
}

#pragma mark - Helper functions

// Checks that if the alert for site permissions pops up with
// `permissionsString` that shows permissions requested, and allow or deny it.
- (void)checkAndTapAlertContainingPermissions:(NSString*)permissionsString
                                  shouldAllow:(BOOL)allow {
  //  Allow system permission if shown.
  NSError* systemAlertFoundError = nil;
  [[EarlGrey selectElementWithMatcher:grey_systemAlertViewShown()]
      assertWithMatcher:grey_nil()
                  error:&systemAlertFoundError];
  if (systemAlertFoundError) {
    NSError* acceptAlertError = nil;
    [self grey_acceptSystemDialogWithError:&acceptAlertError];
    GREYAssertNil(acceptAlertError, @"Error accepting system alert.\n%@",
                  acceptAlertError);
  }
  // Click button on site permissions dialog.
  id<GREYMatcher> dialogMatcher =
      grey_accessibilityID(kPermissionsDialogAccessibilityIdentifier);
  ConditionBlock condition = ^{
    NSError* error = nil;
    [[EarlGrey selectElementWithMatcher:dialogMatcher]
        assertWithMatcher:grey_sufficientlyVisible()
                    error:&error];
    return !error;
  };
  GREYAssert(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, condition),
             @"Permissions dialog was not shown.");
  NSString* alertText = l10n_util::GetNSStringF(
      IDS_IOS_PERMISSIONS_ALERT_DIALOG_MESSAGE,
      base::UTF8ToUTF16(self.testServer->base_url().GetHost()),
      base::SysNSStringToUTF16(permissionsString));
  id<GREYMatcher> textMatcher = grey_allOf(
      grey_ancestor(dialogMatcher), grey_accessibilityLabel(alertText), nil);
  [[EarlGrey selectElementWithMatcher:textMatcher]
      assertWithMatcher:grey_sufficientlyVisible()];
  id<GREYMatcher> buttonLabelMatcher =
      allow
          ? grey_anyOf(
                grey_accessibilityLabel(l10n_util::GetNSString(
                    IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_GRANT)),
                grey_accessibilityLabel(l10n_util::GetNSString(
                    IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_ALLOW_THIS_TIME)),
                nil)
          : grey_anyOf(
                grey_accessibilityLabel(l10n_util::GetNSString(
                    IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_DENY)),
                grey_accessibilityLabel(l10n_util::GetNSString(
                    IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_NEVER_ALLOW)),
                nil);

  id<GREYMatcher> buttonMatcher =
      grey_allOf(grey_ancestor(dialogMatcher), buttonLabelMatcher,
                 grey_accessibilityTrait(UIAccessibilityTraitStaticText), nil);

  [[[EarlGrey selectElementWithMatcher:buttonMatcher]
      assertWithMatcher:grey_sufficientlyVisible()] performAction:grey_tap()];
}

// Checks `expectedStatesForPermissions` matches the actual states for
// permissions of the active web state; checks will fail if there is no active
// web state.
- (void)checkStatesForPermissions:
    (NSDictionary<NSNumber*, NSNumber*>*)expectedStatesForPermissions {
  // WebKit updates `WKWebView` media capture states asynchronously, so wait
  // for `WebState` permission states to reach `expectedStatesForPermissions`.
  ConditionBlock condition = ^{
    NSDictionary<NSNumber*, NSNumber*>* actualStatesForPermissions =
        [PermissionsAppInterface statesForAllPermissions];
    return [expectedStatesForPermissions[@(web::PermissionCamera)]
               isEqualToNumber:actualStatesForPermissions[
                                   @(web::PermissionCamera)]] &&
           [expectedStatesForPermissions[@(web::PermissionMicrophone)]
               isEqualToNumber:actualStatesForPermissions[
                                   @(web::PermissionMicrophone)]];
  };
  BOOL permissionsUpdated =
      WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, condition);
  NSDictionary<NSNumber*, NSNumber*>* actualStatesForPermissions =
      [PermissionsAppInterface statesForAllPermissions];
  GREYAssertEqualObjects(
      expectedStatesForPermissions[@(web::PermissionCamera)],
      actualStatesForPermissions[@(web::PermissionCamera)],
      @"Camera state: %@ does not match expected: %@.",
      actualStatesForPermissions[@(web::PermissionCamera)],
      expectedStatesForPermissions[@(web::PermissionCamera)]);
  GREYAssertEqualObjects(
      expectedStatesForPermissions[@(web::PermissionMicrophone)],
      actualStatesForPermissions[@(web::PermissionMicrophone)],
      @"Microphone state: %@ does not match expected: %@.",
      actualStatesForPermissions[@(web::PermissionMicrophone)],
      expectedStatesForPermissions[@(web::PermissionMicrophone)]);
  GREYAssertTrue(permissionsUpdated,
                 @"Timed out waiting for permission states.");
}

#pragma mark - Test cases

// Tests that when camera permission is granted, the user could see a banner
// notification and then toggle camera permission through the infobar modal
// through pressing the "Edit" button on the banner.
- (void)testAllowAndBlockCameraPermission {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL("/permissions/camera_only.html")];
  [self checkAndTapAlertContainingPermissions:
            l10n_util::GetNSString(
                IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_CAMERA)
                                  shouldAllow:YES];
  [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:YES];
  [[EarlGrey selectElementWithMatcher:InfobarBannerCameraOnly()]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Tap "Edit" to show infobar modal.
  [[[EarlGrey selectElementWithMatcher:InfobarBannerEditButton()]
      performAction:grey_tap()] assertWithMatcher:grey_notVisible()];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateAllowed),
    @(web::PermissionMicrophone) : @(web::PermissionStateNotAccessible)
  }];
  [[EarlGrey selectElementWithMatcher:InfobarModalCameraPermissionsSwitch(YES)]
      performAction:chrome_test_util::TurnTableViewSwitchOn(NO)];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateBlocked),
    @(web::PermissionMicrophone) : @(web::PermissionStateNotAccessible)
  }];
  TapDoneButtonOnInfobarModal();
  [[EarlGrey selectElementWithMatcher:CameraBadge(/*accepted=*/NO)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that when microphone permission is granted, the user could see a banner
// notification and then toggle microphone permission through the infobar modal
// through the location bar badge.
- (void)testAllowAndBlockMicrophonePermission {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL("/permissions/microphone_only.html")];
  [self checkAndTapAlertContainingPermissions:
            l10n_util::GetNSString(
                IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_MICROPHONE)
                                  shouldAllow:YES];
  [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:YES];
  [[EarlGrey selectElementWithMatcher:InfobarBannerMicrophoneOnly()]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Swipe up to dismiss.
  [[[EarlGrey selectElementWithMatcher:InfobarBannerMicrophoneOnly()]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)]
      assertWithMatcher:grey_notVisible()];
  // Tap badges button to show modal.
  [[EarlGrey selectElementWithMatcher:MicrophoneBadge(/*accepted=*/YES)]
      performAction:grey_tap()];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateNotAccessible),
    @(web::PermissionMicrophone) : @(web::PermissionStateAllowed)
  }];
  [[EarlGrey
      selectElementWithMatcher:InfobarModalMicrophonePermissionsSwitch(YES)]
      performAction:chrome_test_util::TurnTableViewSwitchOn(NO)];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateNotAccessible),
    @(web::PermissionMicrophone) : @(web::PermissionStateBlocked)
  }];
  TapDoneButtonOnInfobarModal();
  [[EarlGrey selectElementWithMatcher:MicrophoneBadge(/*accepted=*/NO)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that when both camera and microphone permissions are granted, the user
// could see a banner notification and then toggle the permissions through both
// the infobar modal and the location bar badge.
- (void)testAllowAndBlockCameraAndMicrophonePermissions {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey loadURL:self.testServer->GetURL(
                              "/permissions/camera_and_microphone.html")];
  [self
      checkAndTapAlertContainingPermissions:
          l10n_util::GetNSString(
              IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_CAMERA_AND_MICROPHONE)
                                shouldAllow:YES];
  [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:YES];
  [[EarlGrey selectElementWithMatcher:InfobarBannerCameraAndMicrophone()]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Tap "Edit" to show infobar modal.
  [[[EarlGrey selectElementWithMatcher:InfobarBannerEditButton()]
      performAction:grey_tap()] assertWithMatcher:grey_notVisible()];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateAllowed),
    @(web::PermissionMicrophone) : @(web::PermissionStateAllowed)
  }];
  // Block camera permission.
  [[EarlGrey selectElementWithMatcher:InfobarModalCameraPermissionsSwitch(YES)]
      performAction:chrome_test_util::TurnTableViewSwitchOn(NO)];
  // Taps "Done" button. Check infobar badge and tap it.
  TapDoneButtonOnInfobarModal();
  [[EarlGrey selectElementWithMatcher:MicrophoneBadge(/*accepted=*/YES)]
      performAction:grey_tap()];
  // Check current permission states and block microphone permission as
  // well.
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateBlocked),
    @(web::PermissionMicrophone) : @(web::PermissionStateAllowed)
  }];
  [[EarlGrey
      selectElementWithMatcher:InfobarModalMicrophonePermissionsSwitch(YES)]
      performAction:chrome_test_util::TurnTableViewSwitchOn(NO)];
  // Taps "Done" button. Check infobar badge and tap it again.
  TapDoneButtonOnInfobarModal();
  [[EarlGrey selectElementWithMatcher:CameraBadge(/*accepted=*/NO)]
      performAction:grey_tap()];
  // Check current permission states and re-enable camera permission.
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateBlocked),
    @(web::PermissionMicrophone) : @(web::PermissionStateBlocked)
  }];
  [[EarlGrey selectElementWithMatcher:InfobarModalCameraPermissionsSwitch(NO)]
      performAction:chrome_test_util::TurnTableViewSwitchOn(YES)];
  TapDoneButtonOnInfobarModal();
  [[EarlGrey selectElementWithMatcher:CameraBadge(/*accepted=*/YES)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateAllowed),
    @(web::PermissionMicrophone) : @(web::PermissionStateBlocked)
  }];
}

// Tests that when permissions are denied, there will not be a banner or badge.
- (void)testDenyPermissions {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey loadURL:self.testServer->GetURL(
                              "/permissions/camera_and_microphone.html")];
  {
    // It is suspected that the video element in the test page performs some
    // fast repetitive animations that, combined with the EarlGrey
    // synchronization, delays the invocation of the infobar appearance
    // animation completion block. As a workaround, we disables EarlGrey
    // synchronization whenever the test is showing the video element.
    ScopedSynchronizationDisabler disabler;
    [self
        checkAndTapAlertContainingPermissions:
            l10n_util::GetNSString(
                IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_CAMERA_AND_MICROPHONE)
                                  shouldAllow:NO];
    [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:NO];
    id<GREYMatcher> anyPermissionBadge =
        grey_anyOf(CameraBadge(/*accepted=*/YES), CameraBadge(NO),
                   MicrophoneBadge(YES), MicrophoneBadge(NO), nil);
    [[EarlGrey selectElementWithMatcher:anyPermissionBadge]
        assertWithMatcher:grey_nil()];
    [self checkStatesForPermissions:@{
      @(web::PermissionCamera) : @(web::PermissionStateNotAccessible),
      @(web::PermissionMicrophone) : @(web::PermissionStateNotAccessible)
    }];
  }
}

// Tests that permissions infobar banner, modal and badge works the same way in
// incognito by toggling camera access.
- (void)testTogglePermissionsInIncognito {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey openNewIncognitoTab];
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL("/permissions/camera_only.html")];
  [self checkAndTapAlertContainingPermissions:
            l10n_util::GetNSString(
                IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_CAMERA)
                                  shouldAllow:YES];
  [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:YES];
  [[EarlGrey selectElementWithMatcher:InfobarBannerCameraOnly()]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Tap "Edit" to show infobar modal.
  [[[EarlGrey selectElementWithMatcher:InfobarBannerEditButton()]
      performAction:grey_tap()] assertWithMatcher:grey_notVisible()];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateAllowed),
    @(web::PermissionMicrophone) : @(web::PermissionStateNotAccessible)
  }];
  [[EarlGrey selectElementWithMatcher:InfobarModalCameraPermissionsSwitch(YES)]
      performAction:chrome_test_util::TurnTableViewSwitchOn(NO)];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateBlocked),
    @(web::PermissionMicrophone) : @(web::PermissionStateNotAccessible)
  }];
  TapDoneButtonOnInfobarModal();
  [[EarlGrey selectElementWithMatcher:CameraBadge(/*accepted=*/NO)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that permissions infobar banner is correctly dismissed when the
// incognito browser is killed.
- (void)testDismissPermissionsWhenIncognitoKilled {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey openNewIncognitoTab];
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL("/permissions/camera_only.html")];
  {
    // It is suspected that the video element in the test page performs some
    // fast repetitive animations that, combined with the EarlGrey
    // synchronization, delays the invocation of the infobar appearance
    // animation completion block. As a workaround, we disables EarlGrey
    // synchronization whenever the test is showing the video element.
    ScopedSynchronizationDisabler disabler;
    [self checkAndTapAlertContainingPermissions:
              l10n_util::GetNSString(
                  IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_CAMERA)
                                    shouldAllow:YES];
    [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:YES];

    // Kill the incognito browser while the banner is still presented.
    [ChromeEarlGreyUI openTabGrid];
  }
  [[EarlGrey selectElementWithMatcher:chrome_test_util::
                                          TabGridCloseButtonForCellAtIndex(0)]
      performAction:grey_tap()];
}

// Tests that permissions are reset after user navigation.
- (void)testPermissionsAfterNavigation {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL("/permissions/microphone_only.html")];
  [self checkAndTapAlertContainingPermissions:
            l10n_util::GetNSString(
                IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_MICROPHONE)
                                  shouldAllow:YES];
  [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:YES];
  [[EarlGrey selectElementWithMatcher:InfobarBannerEditButton()]
      performAction:grey_tap()];
  [[EarlGrey
      selectElementWithMatcher:InfobarModalMicrophonePermissionsSwitch(YES)]
      performAction:chrome_test_util::TurnTableViewSwitchOn(NO)];
  TapDoneButtonOnInfobarModal();
  [[EarlGrey selectElementWithMatcher:MicrophoneBadge(/*accepted=*/NO)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Navigate away and go back.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/pony.html")];
  [ChromeEarlGrey goBack];

  // Note: There's currently an existing WebKit bug that WKUIDelegate method
  // `requestMediaCapturePermissionForOrigin:` would not be invoked when the
  // user hits backward/forward; therefore, the alert and banner would not
  // show again, and the checks for the alert and the infobar banner are
  // commented out. Once this issue is fixed, these checks should be
  // uncommented.

  /*[self checkAndTapAlertContainingPermissions:
            l10n_util::GetNSString(
                IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_MICROPHONE)
                                  shouldAllow:YES];
  [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:YES];*/
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateNotAccessible),
    @(web::PermissionMicrophone) : @(web::PermissionStateNotAccessible)
  }];
}

// Tests that permissions stay the same after user switches to another tab then
// comes back.
- (void)testPermissionsAfterTabSwitch {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  // Opens a page that requests both camera and microphone permissions, and
  // block microphone permission.
  [ChromeEarlGrey loadURL:self.testServer->GetURL(
                              "/permissions/camera_and_microphone.html")];
  {
    // It is suspected that the video element in the test page performs some
    // fast repetitive animations that, combined with the EarlGrey
    // synchronization, delays the invocation of the infobar appearance
    // animation completion block. As a workaround, we disables EarlGrey
    // synchronization whenever the test is showing the video element.
    ScopedSynchronizationDisabler disabler;
    [self
        checkAndTapAlertContainingPermissions:
            l10n_util::GetNSString(
                IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_CAMERA_AND_MICROPHONE)
                                  shouldAllow:YES];
    [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:YES];
    [[EarlGrey selectElementWithMatcher:InfobarBannerEditButton()]
        performAction:grey_tap()];
    [[EarlGrey
        selectElementWithMatcher:InfobarModalCameraPermissionsSwitch(YES)]
        performAction:chrome_test_util::TurnTableViewSwitchOn(NO)];
  }
  TapDoneButtonOnInfobarModal();
  [[EarlGrey selectElementWithMatcher:MicrophoneBadge(/*accepted=*/YES)]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Switches tab and go back.
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/pony.html")];
  [ChromeEarlGrey selectTabAtIndex:0];
  // Check if permission states stay the same. Wrap this in a GREYCondition
  // since it takes a small timeout for the web state to retrieve its state.
  GREYCondition* microphoneAcceptedBadgeShown = [GREYCondition
      conditionWithName:@"Microphone accepted badge visible"
                  block:^BOOL {
                    NSError* error;
                    [[EarlGrey selectElementWithMatcher:MicrophoneBadge(
                                                            /*accepted=*/YES)]
                        assertWithMatcher:grey_sufficientlyVisible()
                                    error:&error];
                    return error == nil;
                  }];
  // Wait for infobar to be shown or timeout after kWaitForUIElementTimeout.
  BOOL success = [microphoneAcceptedBadgeShown
      waitWithTimeout:base::test::ios::kWaitForUIElementTimeout.InSecondsF()];
  GREYAssertTrue(success, @"Did not find accepted microphone badge.");
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateBlocked),
    @(web::PermissionMicrophone) : @(web::PermissionStateAllowed)
  }];
}

// Tests that permissions are reset after reload.
- (void)testPermissionsAfterReload {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  // Opens a page that requests camera permission.
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL("/permissions/camera_only.html")];

  [self checkAndTapAlertContainingPermissions:
            l10n_util::GetNSString(
                IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_CAMERA)
                                  shouldAllow:YES];
  [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:YES];
  [[EarlGrey selectElementWithMatcher:InfobarBannerCameraOnly()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Reload and allow again and check if things work as expected. Wait until
  // permissions are reset to validate behaviors.
  [ChromeEarlGrey reload];
  GREYCondition* permissionReset = [GREYCondition
      conditionWithName:@"Permission is reset"
                  block:^BOOL {
                    NSDictionary<NSNumber*, NSNumber*>*
                        actualStatesForPermissions =
                            [PermissionsAppInterface statesForAllPermissions];
                    return [actualStatesForPermissions[@(web::PermissionCamera)]
                        isEqualToNumber:@(web::PermissionStateNotAccessible)];
                  }];
  BOOL success = [permissionReset
      waitWithTimeout:base::test::ios::kWaitForPageLoadTimeout.InSecondsF()];
  GREYAssertTrue(success,
                 @"Camera permission state is not reset after reload.");
  [self checkAndTapAlertContainingPermissions:
            l10n_util::GetNSString(
                IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_CAMERA)
                                  shouldAllow:YES];
  [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:YES];
  [[EarlGrey selectElementWithMatcher:InfobarBannerCameraOnly()]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
  [[EarlGrey selectElementWithMatcher:CameraBadge(/*accepted=*/YES)]
      performAction:grey_tap()];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateAllowed),
    @(web::PermissionMicrophone) : @(web::PermissionStateNotAccessible)
  }];
  [[EarlGrey selectElementWithMatcher:InfobarModalCameraPermissionsSwitch(YES)]
      performAction:chrome_test_util::TurnTableViewSwitchOn(NO)];
  TapDoneButtonOnInfobarModal();
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateBlocked),
    @(web::PermissionMicrophone) : @(web::PermissionStateNotAccessible)
  }];

  // Reload and deny to check if permissions are no longer accessible.
  [ChromeEarlGrey reload];
  [self checkAndTapAlertContainingPermissions:
            l10n_util::GetNSString(
                IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_CAMERA)
                                  shouldAllow:NO];
  [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:NO];
  id<GREYMatcher> anyPermissionBadge =
      grey_anyOf(CameraBadge(/*accepted=*/YES), CameraBadge(NO),
                 MicrophoneBadge(YES), MicrophoneBadge(NO), nil);
  [[EarlGrey selectElementWithMatcher:anyPermissionBadge]
      assertWithMatcher:grey_nil()];
}

// Tests that a supervised user account with parental controls enabled does not
// have access to modify camera or microphone site permissions.
- (void)testSupervisedUserPermissionsNoCameraOrMicAccess {
  // These settings are controlled in Family Link and would be updated through
  // Sync content settings.
  [ChromeEarlGrey setContentSetting:ContentSetting::CONTENT_SETTING_BLOCK
             forContentSettingsType:ContentSettingsType::MEDIASTREAM_CAMERA];
  [ChromeEarlGrey setContentSetting:ContentSetting::CONTENT_SETTING_BLOCK
             forContentSettingsType:ContentSettingsType::MEDIASTREAM_MIC];

  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity
                 withCapabilities:@{
                   @(kIsSubjectToParentalControlsCapabilityName) : @YES,
                 }];

  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];

  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey loadURL:self.testServer->GetURL(
                              "/permissions/camera_and_microphone.html")];

  [[EarlGrey selectElementWithMatcher:grey_systemAlertViewShown()]
      assertWithMatcher:grey_nil()];
  [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:NO];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateNotAccessible),
    @(web::PermissionMicrophone) : @(web::PermissionStateNotAccessible)
  }];
}

// Tests that by enabling permissions, then triggering Reader mode, then
// disabling Reader mode, the permission badges are still visible at the end.
- (void)testPermissionsWithReaderMode {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL("/permissions/camera_only.html")];

  {
    // It is suspected that the video element in the test page performs some
    // fast repetitive animations that, combined with the EarlGrey
    // synchronization, delays the invocation of the infobar appearance
    // animation completion block. As a workaround, we disables EarlGrey
    // synchronization whenever the test is showing the video element.
    ScopedSynchronizationDisabler disabler;
    [self checkAndTapAlertContainingPermissions:
              l10n_util::GetNSString(
                  IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_CAMERA)
                                    shouldAllow:YES];

    // Verify Camera Badge is visible (accepted state).
    [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:YES];
    [[EarlGrey selectElementWithMatcher:InfobarBannerCameraOnly()]
        performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
    [ChromeEarlGrey
        waitForSufficientlyVisibleElementWithMatcher:CameraBadge(
                                                         /*accepted=*/YES)];

    // Inject a lot of text to make the page distillable (eligible for Reader
    // Mode).
    NSString* loremIpsum =
        @"Lorem ipsum dolor sit amet, consectetur adipiscing elit. Sed do "
         "eiusmod tempor incididunt ut labore et dolore magna aliqua. Ut enim "
         "ad minim veniam, quis nostrud exercitation ullamco laboris nisi ut "
         "aliquip ex ea commodo consequat. Duis aute irure dolor in "
         "reprehenderit in voluptate velit esse cillum dolore eu fugiat nulla "
         "pariatur. Excepteur sint occaecat cupidatat non proident, sunt in "
         "culpa qui officia deserunt mollit anim id est laborum.";
    NSString* script = [NSString
        stringWithFormat:
            @"(function() { for (var i = 0; i < 20; i++) { var p = "
            @"document.createElement('p'); "
            @"p.innerText = '%@'; document.body.appendChild(p); } })();",
            loremIpsum];
    [ChromeEarlGrey evaluateJavaScriptForSideEffect:script];

    // Enable Reader Mode.
    [ChromeEarlGrey showReaderModeAndWaitUntilReaderModeWebStateIsReady];

    // Disable Reader Mode.
    [ChromeEarlGrey hideReaderMode];

    // Verify Camera Badge is visible (accepted state) at the end.
    [ChromeEarlGrey
        waitForSufficientlyVisibleElementWithMatcher:CameraBadge(
                                                         /*accepted=*/YES)];
  }
}

// Tests that denying microphone permissions on a webpage that recursively
// re-requests permission upon denial does not cause a synchronous WebKit
// re-entrancy crash (regression test for issue 529634846).
- (void)testMicrophonePermissionRecursionCrashRegression {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey loadURL:self.testServer->GetURL(
                              "/permissions/microphone_recursion.html")];

  {
    ScopedSynchronizationDisabler disabler;
    // Deny the initial microphone permission alert.
    [self checkAndTapAlertContainingPermissions:
              l10n_util::GetNSString(
                  IDS_IOS_PERMISSIONS_ALERT_DIALOG_PERMISSION_MICROPHONE)
                                    shouldAllow:NO];

    // Verify that Chrome survives the recursion loop and updates the title.
    GREYAssert(WaitUntilConditionOrTimeout(
                   kWaitForPageLoadTimeout,
                   ^{
                     return [[ChromeEarlGrey currentTabTitle]
                         isEqualToString:@"Denied And Survived"];
                   }),
               @"Page title was not updated after recursion loop.");
  }
}

@end

// Tests for the native anchored action sheet shown when
// `kDomainLevelSitePermissions` is enabled.
@interface DomainLevelSitePermissionsDialogTestCase : ChromeTestCase
@end

@implementation DomainLevelSitePermissionsDialogTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  config.features_enabled.push_back(kDomainLevelSitePermissions);
  return config;
}

// Waits for the native permissions action sheet to appear, accepting any
// iOS system permission dialog shown beforehand.
- (void)waitForPermissionsActionSheet {
  id<GREYMatcher> systemAlertMatcher = grey_systemAlertViewShown();
  id<GREYMatcher> nilMatcher = grey_nil();
  id<GREYMatcher> dialogMatcher =
      grey_accessibilityID(kPermissionsDialogAccessibilityIdentifier);
  id<GREYMatcher> visibleMatcher = grey_sufficientlyVisible();

  // Poll for a system permission dialog that may appear asynchronously on the
  // first microphone/camera request in a simulator session.
  __block BOOL systemAlertShown = NO;
  ConditionBlock promptShown = ^{
    NSError* systemAlertError = nil;
    [[EarlGrey selectElementWithMatcher:systemAlertMatcher]
        assertWithMatcher:nilMatcher
                    error:&systemAlertError];
    if (systemAlertError) {
      systemAlertShown = YES;
      return YES;
    }
    NSError* dialogError = nil;
    [[EarlGrey selectElementWithMatcher:dialogMatcher]
        assertWithMatcher:visibleMatcher
                    error:&dialogError];
    return !dialogError;
  };
  GREYAssert(
      WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, promptShown),
      @"Neither system permission alert nor permissions dialog appeared.");

  if (systemAlertShown) {
    NSError* acceptAlertError = nil;
    [self grey_acceptSystemDialogWithError:&acceptAlertError];
    GREYAssertNil(acceptAlertError, @"Error accepting system alert.\n%@",
                  acceptAlertError);
    [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:dialogMatcher];
  }
}

// Starts the test server, loads the microphone permissions test page, waits for
// the permissions action sheet to appear, and returns the loaded URL.
- (GURL)loadMicrophonePageAndWaitForActionSheet {
  net::EmbeddedTestServer* testServer = self.testServer;
  GREYAssertTrue(testServer->Start(), @"Test server failed to start.");
  const GURL microphoneURL =
      testServer->GetURL("/permissions/microphone_only.html");
  [ChromeEarlGrey loadURL:microphoneURL];
  [self waitForPermissionsActionSheet];
  return microphoneURL;
}

// Tests that dismissing the permissions action sheet without choosing an option
// denies the current request without blocking future prompts on reload.
- (void)testDismissActionSheetDoesNotPersistBlock {
  [self loadMicrophonePageAndWaitForActionSheet];

  // Verify the 3 neutral decision actions are shown and become enabled.
  id<GREYMatcher> allowOnceMatcher =
      chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
          IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_ALLOW_THIS_TIME);
  id<GREYMatcher> alwaysAllowMatcher =
      chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
          IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_ALWAYS_ALLOW);
  id<GREYMatcher> neverAllowMatcher =
      chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
          IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_NEVER_ALLOW);

  WaitForEnabledActionSheetItem(allowOnceMatcher);
  id<GREYMatcher> enabledTraitMatcher =
      grey_not(grey_accessibilityTrait(UIAccessibilityTraitNotEnabled));
  [[EarlGrey selectElementWithMatcher:alwaysAllowMatcher]
      assertWithMatcher:grey_allOf(enabledTraitMatcher,
                                   grey_sufficientlyVisible(), nil)];
  [[EarlGrey selectElementWithMatcher:neverAllowMatcher]
      assertWithMatcher:grey_allOf(enabledTraitMatcher,
                                   grey_sufficientlyVisible(), nil)];

  // Dismiss the action sheet by tapping outside the popover (on iPad and
  // iOS 26+) or tapping Cancel (on pre-iOS 26 iPhone).
  if ([ChromeEarlGrey isIPadIdiom] || base::ios::IsRunningOnIOS26OrLater()) {
    [ChromeEarlGreyUI
        tapOutsideElementWithMatcher:
            grey_accessibilityID(kPermissionsDialogAccessibilityIdentifier)];
  } else {
    [[EarlGrey
        selectElementWithMatcher:chrome_test_util::ActionSheetCancelButton()]
        performAction:grey_tap()];
  }
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(kPermissionsDialogAccessibilityIdentifier)];

  // Permission must remain denied/inaccessible for the current request.
  WaitForMicrophonePermissionState(web::PermissionStateNotAccessible);

  // Reloading must prompt again because dismissal did not persist a block.
  [ChromeEarlGrey reload];
  [self waitForPermissionsActionSheet];

  // Clean up by denying via Never allow.
  TapPermissionsActionSheetItem(
      IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_NEVER_ALLOW);
}

// Tests that tapping "Allow once" grants microphone access for the current
// visit and prompts again after reloading.
- (void)testAllowOnceGrantsTemporarilyAndRepromptsOnReload {
  [self loadMicrophonePageAndWaitForActionSheet];
  TapPermissionsActionSheetItem(
      IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_ALLOW_THIS_TIME);
  WaitForMicrophonePermissionState(web::PermissionStateAllowed);

  [ChromeEarlGrey reload];
  [self waitForPermissionsActionSheet];

  TapPermissionsActionSheetItem(
      IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_NEVER_ALLOW);
}

// Tests that tapping "Allow while visiting the site" grants microphone access
// and persists the grant on subsequent visits without re-prompting.
- (void)testAlwaysAllowPersistsAcrossNavigations {
  const GURL microphoneURL = [self loadMicrophonePageAndWaitForActionSheet];
  TapPermissionsActionSheetItem(
      IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_ALWAYS_ALLOW);
  WaitForMicrophonePermissionState(web::PermissionStateAllowed);

  // Navigate away so the active session permission resets, then revisit and
  // confirm permission is automatically granted without re-prompting.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/pony.html")];
  WaitForMicrophonePermissionState(web::PermissionStateNotAccessible);

  [ChromeEarlGrey loadURL:microphoneURL];
  WaitForMicrophonePermissionState(web::PermissionStateAllowed);
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kPermissionsDialogAccessibilityIdentifier)]
      assertWithMatcher:grey_nil()];
}

// Tests that opening a new tab hides the permissions action sheet and switching
// back to the original tab re-presents it.
- (void)testTabSwitchHidesAndRepresentsActionSheet {
  [self loadMicrophonePageAndWaitForActionSheet];

  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(kPermissionsDialogAccessibilityIdentifier)];

  [ChromeEarlGrey selectTabAtIndex:0];
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:
          grey_accessibilityID(kPermissionsDialogAccessibilityIdentifier)];

  // Navigate away to clean up the active overlay request.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/pony.html")];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(kPermissionsDialogAccessibilityIdentifier)];
}

// Tests that navigating away dismisses the permissions action sheet without
// persisting a block.
- (void)testNavigationDismissesActionSheet {
  const GURL microphoneURL = [self loadMicrophonePageAndWaitForActionSheet];

  [ChromeEarlGrey loadURL:self.testServer->GetURL("/pony.html")];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(kPermissionsDialogAccessibilityIdentifier)];

  // Returning to the page must prompt again.
  [ChromeEarlGrey loadURL:microphoneURL];
  [self waitForPermissionsActionSheet];

  TapPermissionsActionSheetItem(
      IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_NEVER_ALLOW);
}

// Tests that a queued web-content-area overlay (a JavaScript `alert()`) is
// presented after tapping a choice on the permissions action sheet.
- (void)testQueuedJavaScriptAlertShowsAfterActionSheetDecision {
  [self loadMicrophonePageAndWaitForActionSheet];

  // Queue a JavaScript alert while the permissions action sheet is presented.
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:@"setTimeout(() => alert('queued'), 0);"];

  TapPermissionsActionSheetItem(
      IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_NEVER_ALLOW);

  id<GREYMatcher> jsDialogMatcher =
      grey_accessibilityID(kJavaScriptDialogAccessibilityIdentifier);
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:jsDialogMatcher];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::StaticTextWithAccessibilityLabel(@"queued")]
      assertWithMatcher:grey_sufficientlyVisible()];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::OKButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:jsDialogMatcher];
}

@end
