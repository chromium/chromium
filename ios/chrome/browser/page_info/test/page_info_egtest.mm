// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>
#import <XCTest/XCTest.h>

#import "base/ios/ios_util.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/content_settings/core/browser/content_settings_uma_util.h"
#import "components/content_settings/core/common/content_settings_types.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/optimization_guide/core/optimization_guide_permissions_util.h"
#import "components/page_info/core/page_info_action.h"
#import "components/strings/grit/components_branded_strings.h"
#import "components/strings/grit/components_strings.h"
#import "components/url_formatter/elide_url.h"
#import "ios/chrome/browser/history/ui_bundled/history_ui_constants.h"
#import "ios/chrome/browser/menu/public/menu_action_type.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/alert_constants.h"
#import "ios/chrome/browser/page_info/constants/page_info_constants.h"
#import "ios/chrome/browser/page_info/test/page_info_app_interface.h"
#import "ios/chrome/browser/permissions/ui_bundled/permissions_app_interface.h"
#import "ios/chrome/browser/permissions/ui_bundled/permissions_constants.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_actions.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/web/public/permissions/permissions.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "ui/base/l10n/l10n_util.h"

using chrome_test_util::DeleteButton;

namespace {

using ::base::test::ios::kWaitForUIElementTimeout;
using ::base::test::ios::WaitUntilConditionOrTimeout;
using chrome_test_util::HistoryEntry;
using chrome_test_util::NavigationBarDoneButton;

// Endpoints for the local server.
const char kURL1[] = "/pony.html";
const char kTitleOfURL1[] = "ponies";
const char kContentOfURL1[] = "Anyone know any good pony jokes?";
const char kURL2[] = "/destination.html";
// Title and content of the external website used for testing.
const char kTitleAndContentOfExternalWebsite[] = "Example Domain";
// URL (as string) of the external website.
const char kURLExternalWebsiteString[] = "https://www.example.com";
// URL of the external website.
const GURL kURLExternalWebsite = GURL(kURLExternalWebsiteString);

// Constant for timeout while waiting for asynchronous sync operations.
constexpr base::TimeDelta kSyncOperationTimeout = base::Seconds(10);

// Maximum number of iOS system authorization alerts a page can trigger: one
// per capture device (camera and microphone).
constexpr NSInteger kMaxSystemPermissionAlerts = 2;

// Matcher infobar modal camera permissions switch.
id<GREYMatcher> CameraPermissionsSwitch(BOOL isOn) {
  return chrome_test_util::TableViewSwitchCell(
      kPageInfoCameraSwitchAccessibilityIdentifier, isOn);
}

// Matcher infobar modal microphone permissions switch.
id<GREYMatcher> MicrophonePermissionsSwitch(BOOL isOn) {
  return chrome_test_util::TableViewSwitchCell(
      kPageInfoMicrophoneSwitchAccessibilityIdentifier, isOn);
}

// Matcher for the camera permission dropdown button in Page Info.
id<GREYMatcher> CameraPermissionsDropdown() {
  return grey_accessibilityLabel(l10n_util::GetNSString(
      IDS_IOS_AI_HUB_CAMERA_PERMISSION_DROPDOWN_ACCESSIBILITY_LABEL));
}

// Matcher for the microphone permission dropdown button in Page Info.
id<GREYMatcher> MicrophonePermissionsDropdown() {
  return grey_accessibilityLabel(l10n_util::GetNSString(
      IDS_IOS_AI_HUB_MICROPHONE_PERMISSION_DROPDOWN_ACCESSIBILITY_LABEL));
}

// Matcher for the search button.
id<GREYMatcher> SearchIconButton() {
  return grey_accessibilityID(kHistorySearchControllerSearchBarIdentifier);
}

void AddAboutThisSiteHint(GURL url) {
  [PageInfoAppInterface
      addAboutThisSiteHintForURL:
          [NSString stringWithCString:url.spec().c_str()
                             encoding:[NSString defaultCStringEncoding]]
                     description:
                         @"A domain used in illustrative examples in documents"
                aboutThisSiteURL:@"https://diner.com"];
}

void ExpectPageInfoActionHistograms(page_info::PageInfoAction action) {
  GREYAssertNil(
      [MetricsAppInterface
           expectCount:1
             forBucket:action
          forHistogram:base::SysUTF8ToNSString(
                           page_info::kWebsiteSettingsActionHistogram)],
      @"WebsiteSettings.Action histogram not logged.");
}

void ExpectPermissionChangedHistograms(ContentSettingsType type) {
  int bucket =
      content_settings_uma_util::ContentSettingTypeToHistogramValue(type);
  GREYAssertNil([MetricsAppInterface
                     expectCount:1
                       forBucket:bucket
                    forHistogram:base::SysUTF8ToNSString(
                                     kOriginInfoPermissionChangedHistogram)],
                @"PermissionChanged histogram not logged.");
  GREYAssertNil(
      [MetricsAppInterface
           expectCount:1
             forBucket:bucket
          forHistogram:base::SysUTF8ToNSString(
                           kOriginInfoPermissionChangedBlockedHistogram)],
      @"PermissionChanged.Blocked histogram not logged.");
  ExpectPageInfoActionHistograms(page_info::PAGE_INFO_CHANGED_PERMISSION);
}

void ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
    int count,
    MenuActionType action) {
  GREYAssertNil(
      [MetricsAppInterface
           expectCount:count
             forBucket:static_cast<int>(action)
          forHistogram:@"Mobile.ContextMenu.LastVisitedHistoryEntry.Actions"],
      @"Mobile.ContextMenu.LastVisitedHistoryEntry.Actions histogram for the "
      @"%d action "
      @"page entries did not have count %d.",
      static_cast<int>(action), count);
}

// Adds entry to the history service with `url` and visit `timestamp`.
void AddEntryToHistoryService(GURL url, base::Time timestamp) {
  [ChromeEarlGrey addHistoryServiceTypedURL:url visitTimestamp:timestamp];
  [ChromeEarlGrey waitForHistoryURL:url.GetWithEmptyPath()
                      expectPresent:YES
                            timeout:kSyncOperationTimeout];
}

}  // namespace

@interface PageInfoTestCase : ChromeTestCase
@end

@implementation PageInfoTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  config.relaunch_policy = NoForceRelaunchAndResetState;

  config.features_enabled.push_back(
      feature_engagement::kIPHiOSInlineEnhancedSafeBrowsingPromoFeature);
  config.additional_args.push_back(
      std::string("-") +
      optimization_guide::kDisableCheckingUserPermissionsForTestingSwitch);
  return config;
}

- (void)setUp {
  [super setUp];
  if (![ChromeTestCase forceRestartAndWipe]) {
    [ChromeEarlGrey clearBrowsingHistory];
  }
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);
}

- (void)tearDownHelper {
  [super tearDownHelper];
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface releaseHistogramTester]);
}

// Waits for the site permissions dialog and allows it. While the app has not
// yet been authorized by iOS to use the camera or microphone (e.g. on the first
// test after the app is installed), WebKit shows one system alert per capture
// device before the site permissions dialog. These alerts can appear after the
// page has loaded, so they are accepted as they show up while waiting for the
// dialog.
- (void)checkAndAllowPermissionAlerts {
  id<GREYMatcher> dialogMatcher =
      grey_accessibilityID(kPermissionsDialogAccessibilityIdentifier);
  // The system alert is checked first: while SpringBoard shows one, the app is
  // blocked and querying its hierarchy would only wait on EarlGrey
  // synchronization until the poll times out.
  __block BOOL dialogFound = NO;
  __block NSError* lastDialogError = nil;
  ConditionBlock systemAlertOrDialogShown = ^{
    if ([EarlGrey WaitForAlertVisibility:YES withTimeout:0.0]) {
      return YES;
    }
    NSError* error = nil;
    [[EarlGrey selectElementWithMatcher:dialogMatcher]
        assertWithMatcher:grey_sufficientlyVisible()
                    error:&error];
    lastDialogError = error;
    dialogFound = !error;
    return dialogFound;
  };

  for (NSInteger acceptedSystemAlerts = 0;
       acceptedSystemAlerts <= kMaxSystemPermissionAlerts;
       ++acceptedSystemAlerts) {
    GREYAssertTrue(
        WaitUntilConditionOrTimeout(kWaitForUIElementTimeout,
                                    systemAlertOrDialogShown),
        @"Neither a system alert nor the permissions dialog was shown after "
        @"accepting %ld system alert(s). Last dialog error: %@",
        (long)acceptedSystemAlerts, lastDialogError);
    if (dialogFound || acceptedSystemAlerts == kMaxSystemPermissionAlerts) {
      break;
    }
    NSError* acceptAlertError = nil;
    [EarlGrey AcceptSystemDialogWithError:&acceptAlertError];
    chrome_test_util::GREYAssertErrorNil(acceptAlertError,
                                         @"Error accepting system alert #%ld.",
                                         (long)(acceptedSystemAlerts + 1));
    // Waits for the accepted alert to be dismissed so that it is neither
    // mistaken for the next alert nor accepted twice.
    GREYAssertTrue(
        [EarlGrey WaitForAlertVisibility:NO
                             withTimeout:kSystemAlertVisibilityTimeout],
        @"System alert #%ld was not dismissed.",
        (long)(acceptedSystemAlerts + 1));
  }
  GREYAssertTrue(dialogFound,
                 @"Permissions dialog was not shown after accepting %ld "
                 @"system alerts. Last dialog error: %@",
                 (long)kMaxSystemPermissionAlerts, lastDialogError);

  // Allow site permission.
  id<GREYMatcher> legacyAllowButtonMatcher =
      grey_allOf(grey_ancestor(dialogMatcher),
                 grey_accessibilityLabel(l10n_util::GetNSString(
                     IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_GRANT)),
                 grey_accessibilityTrait(UIAccessibilityTraitStaticText), nil);
  id<GREYMatcher> allowButtonMatcher = grey_anyOf(
      chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
          IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_ALLOW_THIS_TIME),
      legacyAllowButtonMatcher, nil);
  // Check both `grey_enabled()` (for legacy `UIButton`) and absence of
  // `UIAccessibilityTraitNotEnabled` (for `UIAlertController` action views,
  // which are not `UIControl` subclasses).
  id<GREYMatcher> enabledAllowButtonMatcher = grey_allOf(
      allowButtonMatcher, grey_enabled(),
      grey_not(grey_accessibilityTrait(UIAccessibilityTraitNotEnabled)), nil);

  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:enabledAllowButtonMatcher];
  [[EarlGrey selectElementWithMatcher:enabledAllowButtonMatcher]
      performAction:grey_tap()];
}

// Checks `expectedStatesForPermissions` matches the actual states for
// permissions of the active web state; checks will fail if there is no active
// web state.
- (void)checkStatesForPermissions:
    (NSDictionary<NSNumber*, NSNumber*>*)expectedStatesForPermissions {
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
}

// Disables `permission` in Page Info via the dropdown menu (when
// `kDomainLevelSitePermissions` is enabled) or the toggle switch, and returns
// the expected `web::PermissionState` after disabling.
- (web::PermissionState)disablePermission:(web::Permission)permission {
  id<GREYMatcher> dropdownMatcher = (permission == web::PermissionCamera)
                                        ? CameraPermissionsDropdown()
                                        : MicrophonePermissionsDropdown();
  NSError* error = nil;
  [[EarlGrey selectElementWithMatcher:dropdownMatcher]
      assertWithMatcher:grey_sufficientlyVisible()
                  error:&error];
  if (!error) {
    [[EarlGrey selectElementWithMatcher:dropdownMatcher]
        performAction:grey_tap()];
    [[EarlGrey selectElementWithMatcher:
                   chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                       IDS_IOS_PERMISSIONS_SETTING_NOT_ALLOWED)]
        performAction:grey_tap()];
    return web::PermissionStateNotAccessible;
  }

  id<GREYMatcher> switchMatcher = (permission == web::PermissionCamera)
                                      ? CameraPermissionsSwitch(YES)
                                      : MicrophonePermissionsSwitch(YES);
  [[EarlGrey selectElementWithMatcher:switchMatcher]
      performAction:chrome_test_util::TurnTableViewSwitchOn(NO)];
  return web::PermissionStateBlocked;
}

// Tests that rotating the device will don't dismiss the page info view.
- (void)testShowPageInfoRotation {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGreyUI openPageInfo];

  ExpectPageInfoActionHistograms(page_info::PAGE_INFO_OPENED);

  // Checks that the page info view has appeared.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPageInfoViewAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Rotates the device and checks that the page info view is still presented.
  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationLandscapeRight
                                   error:nil];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPageInfoViewAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Closes the page info using the 'Done' button.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPageInfoViewAccessibilityIdentifier)]
      assertWithMatcher:grey_nil()];
}

// Tests that opening the page info on a Chromium page displays the correct
// information.
- (void)testShowPageInfoChromePage {
  [ChromeEarlGrey loadURL:GURL("chrome://version")];
  [ChromeEarlGreyUI openPageInfo];

  // Checks that the page info view has appeared.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPageInfoViewAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Checks that “You’re viewing a secure Chrome page.” is displayed.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_INTERNAL_PAGE))]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that the Permissions section is not displayed, as there isn't any
// accessible permissions.
- (void)testShowPageInfoWithNoAccessiblePermission {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGreyUI openPageInfo];
  // Checks that no permissions are visible.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kPageInfoCameraSwitchAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kPageInfoMicrophoneSwitchAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];
}

// Tests that single accessible permission is shown in Permissions section with
// toggle.
- (void)testShowOneAccessiblePermissionInPageInfo {
  // Open a page that requests microphone permissions.
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL("/permissions/microphone_only.html")];
  [self checkAndAllowPermissionAlerts];

  // Check that camera permission item is hidden, and in accordance with the
  // web state permission states.
  [ChromeEarlGreyUI openPageInfo];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateNotAccessible),
    @(web::PermissionMicrophone) : @(web::PermissionStateAllowed)
  }];
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kPageInfoCameraSwitchAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];
  // Check that microphone permission item is visible, and turn it off.
  web::PermissionState expectedState =
      [self disablePermission:web::PermissionMicrophone];
  [[EarlGrey  // Dismiss view.
      selectElementWithMatcher:grey_accessibilityID(
                                   kPageInfoViewAccessibilityIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateNotAccessible),
    @(web::PermissionMicrophone) : @(expectedState)
  }];

  // Check that the correct histograms are logged when a camera permission is
  // changed via Page Info.
  ExpectPermissionChangedHistograms(ContentSettingsType::MEDIASTREAM_MIC);
}

// Tests that two accessible permissions are shown in Permissions section with
// toggle.
- (void)testShowTwoAccessiblePermissionsInPageInfo {
  // Open a page that requests microphone permissions.
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey loadURL:self.testServer->GetURL(
                              "/permissions/camera_and_microphone.html")];
  [self checkAndAllowPermissionAlerts];

  // Check that controls for both permissions are visible.
  [ChromeEarlGreyUI openPageInfo];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(web::PermissionStateAllowed),
    @(web::PermissionMicrophone) : @(web::PermissionStateAllowed)
  }];
  // Check that both permission item is visible, and turn off camera
  // permission.
  [[EarlGrey
      selectElementWithMatcher:grey_anyOf(MicrophonePermissionsSwitch(YES),
                                          MicrophonePermissionsDropdown(), nil)]
      assertWithMatcher:grey_sufficientlyVisible()];
  web::PermissionState expectedState =
      [self disablePermission:web::PermissionCamera];
  [[EarlGrey  // Dismiss view.
      selectElementWithMatcher:grey_accessibilityID(
                                   kPageInfoViewAccessibilityIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  [self checkStatesForPermissions:@{
    @(web::PermissionCamera) : @(expectedState),
    @(web::PermissionMicrophone) : @(web::PermissionStateAllowed)
  }];

  // Check that the correct histograms are logged when a camera permission is
  // changed via Page Info.
  ExpectPermissionChangedHistograms(ContentSettingsType::MEDIASTREAM_CAMERA);
}

// Tests that rotating the device will not dismiss the navigation bar.
- (void)testShowPageInfoTitleRotation {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGreyUI openPageInfo];

  // Check that the navigation bar is visible.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kPageInfoViewNavigationBarAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Check that the navigation bar has both the page info's page title and the
  // page URL.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_IOS_PAGE_INFO_SITE_INFORMATION))]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:
                 grey_text([NSString
                     stringWithCString:[ChromeEarlGrey webStateVisibleURL]
                                           .GetHost()
                                           .c_str()
                              encoding:[NSString defaultCStringEncoding]])]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Rotate to landscape mode and check the navigation bar is still visible.
  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationLandscapeRight
                                   error:nil];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kPageInfoViewNavigationBarAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Rotate back to portrait mode and check the navigation bar is still visible.
  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationPortrait
                                   error:nil];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kPageInfoViewNavigationBarAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests the security section by checking that the correct connection label is
// displayed, that no security footer is displayed and that clicking on the
// security row leads to the security subpage.
- (void)testSecuritySection {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGreyUI openPageInfo];

  // Check that “Connection | Not secure” is displayed.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_IOS_PAGE_INFO_CONNECTION))]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:
                 grey_text(l10n_util::GetNSString(
                     IDS_IOS_PAGE_INFO_SECURITY_STATUS_NOT_SECURE))]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Check that tapping on the security row leads to the security subpage.
  [[EarlGrey selectElementWithMatcher:
                 grey_text(l10n_util::GetNSString(
                     IDS_IOS_PAGE_INFO_SECURITY_STATUS_NOT_SECURE))]
      performAction:grey_tap()];

  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kPageInfoSecurityViewAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];

  ExpectPageInfoActionHistograms(page_info::PAGE_INFO_SECURITY_DETAILS_OPENED);
}

// Most of the tests for AboutThisSite section are in chrome-internal
// (chrome/test/external_url/external_url_ssl_app_interface.mm).
// It seems that https pages in egtests always have an invalid certificate,
// NET::ERR_CERT_AUTHORITY_INVALID, which makes the page unsecure. The
// AboutThisSite section should only be available for secure pages. Tests in
// chrome-internal can use real pages and so we are able to test Page Info with
// secure pages.

// Tests that the AboutThisSite section does not appear even if optimization
// guide returns a hint but the connection is HTTP. The AboutThisSite section
// should only appear for secure pages.
- (void)testAboutThisSiteSectionWithHttp {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  GURL url = self.testServer->GetURL("/");

  AddAboutThisSiteHint(url);
  [ChromeEarlGrey loadURL:url];
  [ChromeEarlGreyUI openPageInfo];

  // Check that AboutThisSite section is not displayed.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_IOS_PAGE_INFO_ABOUT_THIS_PAGE))]
      assertWithMatcher:grey_nil()];
}

// Tests that the AboutThisSite section does not appear even if the connection
// is HTTPs and optimization guide returns a hint but the certificate is not
// valid. The AboutThisSite section should only appear for secure pages.
- (void)testAboutThisSiteSectionWithHttpsInvalidCert {
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  GREYAssertTrue(https_server.Start(), @"Test server failed to start.");
  GURL url = https_server.GetURL("/");

  AddAboutThisSiteHint(url);
  [ChromeEarlGrey loadURL:url];
  [ChromeEarlGreyUI openPageInfo];

  // Check that AboutThisSite section is not displayed.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_IOS_PAGE_INFO_ABOUT_THIS_PAGE))]
      assertWithMatcher:grey_nil()];
}

// Tests that the Last Visited section is not displayed when there is no
// previous visit to the current website.
- (void)testLastVisitedSectionWithNoPreviousVisit {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");

  [ChromeEarlGrey loadURL:kURLExternalWebsite];
  [ChromeEarlGreyUI openPageInfo];

  // Check that Last Visited section is not displayed.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_HISTORY))]
      assertWithMatcher:grey_nil()];
}

// Tests that the Last Visited section is displayed when there exists a previous
// visit, and also, it tests that the correct timestamp of the last visit is
// presented.
- (void)testLastVisitedSectionDisplaysYesterday {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");

  // Create an entry in History which took place one day ago on `URL`.
  const base::Time oneDayAgo = base::Time::Now() - base::Hours(24);
  AddEntryToHistoryService(kURLExternalWebsite, oneDayAgo);

  // Visit `URL` and open Page Info.
  [ChromeEarlGrey loadURL:kURLExternalWebsite];
  [ChromeEarlGreyUI openPageInfo];

  // Wait for the Last Visited row to be displayed.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_text(l10n_util::GetNSString(
                                              IDS_PAGE_INFO_HISTORY))];

  // Check that the Last Visited summary displays "Yesterday".
  [[EarlGrey
      selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                   IDS_PAGE_INFO_HISTORY_LAST_VISIT_YESTERDAY))]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests if the Last Visited UIs, i.e. the Last Visited page and Last Visited
// row, are correctly updated when history entries get deleted.
- (void)testLastVisitedUpdatesOnDeletion {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");

  // Create an entry in History which took place one day ago on `URL`.
  const base::Time oneDayAgo = base::Time::Now() - base::Hours(24);
  [ChromeEarlGrey addHistoryServiceTypedURL:kURLExternalWebsite
                             visitTimestamp:oneDayAgo];
  [ChromeEarlGrey addHistoryServiceTypedURL:kURLExternalWebsite
                             visitTimestamp:oneDayAgo];

  // Visit `URL` and open Page Info.
  [ChromeEarlGrey loadURL:kURLExternalWebsite];
  [ChromeEarlGreyUI openPageInfo];

  // Wait for the Last Visited row to be displayed.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_text(l10n_util::GetNSString(
                                              IDS_PAGE_INFO_HISTORY))];

  // Check that the Last Visited summary displays "Yesterday".
  [[EarlGrey
      selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                   IDS_PAGE_INFO_HISTORY_LAST_VISIT_YESTERDAY))]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Open Last Visited page.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_HISTORY))]
      performAction:grey_tap()];

  // Delete all history visits.
  [ChromeEarlGrey clearBrowsingHistory];

  // Wait for the Last Visited page to update to the empty view.
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      grey_accessibilityID(kHistoryTableViewIdentifier)];
  [ChromeEarlGreyUI assertHistoryHasNoEntries];

  // Go back to Page Info and wait for the Last Visited row to disappear.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::SettingsMenuBackButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForNotSufficientlyVisibleElementWithMatcher:
                      grey_text(l10n_util::GetNSString(IDS_PAGE_INFO_HISTORY))];
}

// Tests that tapping on the Last Visited row reveals the Last Visited subpage.
- (void)testLastVisitedSubpage {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");

  // Create an entry in History which took place one day ago on
  // `kURLExternalWebsite`.
  const base::Time oneDayAgo = base::Time::Now() - base::Hours(24);
  AddEntryToHistoryService(kURLExternalWebsite, oneDayAgo);

  // Visit `URL` and open Page Info.
  [ChromeEarlGrey loadURL:kURLExternalWebsite];
  [ChromeEarlGreyUI openPageInfo];

  // Check that tapping on the Last Visited Row leads to the Last Visited
  // subpage.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_HISTORY))]
      performAction:grey_tap()];

  // Assert that Last Visited subpage displays one entry.
  [[EarlGrey
      selectElementWithMatcher:
          HistoryEntry(
              base::UTF16ToUTF8(
                  url_formatter::
                      FormatUrlForDisplayOmitSchemePathTrivialSubdomainsAndMobilePrefix(
                          kURLExternalWebsite)),
              kTitleAndContentOfExternalWebsite)]
      assertWithMatcher:grey_notNil()];

  // Assert that page_info::PAGE_INFO_HISTORY_OPENED metric was recorded.
  ExpectPageInfoActionHistograms(page_info::PAGE_INFO_HISTORY_OPENED);
}

// Tests that tapping on the show full history button leads to the history page.
// Additionally, it tests that dismissing full history reveals back the Last
// Visited subpage.
- (void)testLastVisitedSubpageOpensFullHistory {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");

  // Create an entry in History which took place one day ago on
  // `kURLExternalWebsite`.
  const base::Time oneDayAgo = base::Time::Now() - base::Hours(24);
  AddEntryToHistoryService(kURLExternalWebsite, oneDayAgo);

  // Visit `URL` and open Page Info.
  [ChromeEarlGrey loadURL:kURLExternalWebsite];
  [ChromeEarlGreyUI openPageInfo];

  // Open Last Visited page.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_HISTORY))]
      performAction:grey_tap()];

  // Open full history by pressing on the "Show Full History" button.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kHistoryToolbarShowFullHistoryButtonIdentifier)]
      performAction:grey_tap()];

  // Check that full history page is displayed.
  [[EarlGrey selectElementWithMatcher:SearchIconButton()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Check that dismissing the full history reveals the Last Visited subpage.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kHistoryNavigationControllerDoneButtonIdentifier)]
      performAction:grey_tap()
              error:nil];

  [[EarlGrey
      selectElementWithMatcher:
          HistoryEntry(
              base::UTF16ToUTF8(
                  url_formatter::
                      FormatUrlForDisplayOmitSchemePathTrivialSubdomainsAndMobilePrefix(
                          kURLExternalWebsite)),
              kTitleAndContentOfExternalWebsite)]
      assertWithMatcher:grey_notNil()];

  // Assert that page_info::PAGE_INFO_SHOW_FULL_HISTORY_CLICKED metric was
  // recorded.
  ExpectPageInfoActionHistograms(
      page_info::PAGE_INFO_SHOW_FULL_HISTORY_CLICKED);
}

// Tests that tapping on a history entry from the Last Visited subpage dismisses
// Page Info (which presents the Last Visited subpage) and opens the
// corresponding URL.
- (void)testOpeningURLFromLastVisitedDismissesPageInfo {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL URL1 = self.testServer->GetURL(kURL1);
  const GURL URL2 = self.testServer->GetURL(kURL2);

  // Create an entry in History which took place one day ago on `URL1`, so that
  // the Last Visited row is displayed.
  const base::Time oneDayAgo = base::Time::Now() - base::Hours(24);
  AddEntryToHistoryService(URL1, oneDayAgo);

  // Visit `URL1` so that its history entries get a title, then visit `URL2` on
  // the same host, so that the content of `URL1` is not displayed before the
  // history entry is tapped.
  [ChromeEarlGrey loadURL:URL1];
  [ChromeEarlGrey loadURL:URL2];
  [ChromeEarlGreyUI openPageInfo];

  // Open Last Visited page.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_HISTORY))]
      performAction:grey_tap()];

  // Tap on a history entry of `URL1` from the Last Visited subpage. `atIndex:0`
  // is required because `URL1` has two entries (today and one day ago).
  [[[EarlGrey selectElementWithMatcher:HistoryEntry(URL1, kTitleOfURL1)]
      atIndex:0] performAction:grey_tap()];

  // Assert that Page Info was dismissed and that `URL1` was opened.
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(kPageInfoViewAccessibilityIdentifier)];
  [ChromeEarlGrey waitForWebStateContainingText:kContentOfURL1];

  // Assert that page_info::PAGE_INFO_HISTORY_ENTRY_CLICKED metric was recorded.
  ExpectPageInfoActionHistograms(page_info::PAGE_INFO_HISTORY_ENTRY_CLICKED);
}

// Tests that tapping on a history entry dismisses both full history and the
// underlying Page Info (which presents the Last Visited subpage).
- (void)testOpeningURLFromFullHistoryDismissesPageInfo {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL URL1 = self.testServer->GetURL(kURL1);
  const GURL URL2 = self.testServer->GetURL(kURL2);

  // Create an entry in History which took place one day ago on `URL1`, so that
  // the Last Visited row is displayed.
  const base::Time oneDayAgo = base::Time::Now() - base::Hours(24);
  AddEntryToHistoryService(URL1, oneDayAgo);

  // Visit `URL1` so that its history entries get a title, then visit `URL2` on
  // the same host, so that the content of `URL1` is not displayed before the
  // history entry is tapped.
  [ChromeEarlGrey loadURL:URL1];
  [ChromeEarlGrey loadURL:URL2];
  [ChromeEarlGreyUI openPageInfo];

  // Open Last Visited page.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_HISTORY))]
      performAction:grey_tap()];

  // Open full history by pressing on the "Show Full History" button.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kHistoryToolbarShowFullHistoryButtonIdentifier)]
      performAction:grey_tap()];

  // Tap on a history entry of `URL1` from full history. `atIndex:0` is required
  // because `URL1` has two entries (today and one day ago).
  [[[EarlGrey selectElementWithMatcher:HistoryEntry(URL1, kTitleOfURL1)]
      atIndex:0] performAction:grey_tap()];

  // Assert that both full history and Page Info were dismissed, and that `URL1`
  // was opened.
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:grey_accessibilityID(
                                                 kHistoryTableViewIdentifier)];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(kPageInfoViewAccessibilityIdentifier)];
  [ChromeEarlGrey waitForWebStateContainingText:kContentOfURL1];
}

// Tests display and selection of 'Open in New Tab' in a context menu on a
// history entry from the Last Visited subpage.
- (void)testContextMenuOpenInNewTab {
  // At the beginning of the test, the Context Menu Last Visited History Entry
  // Actions metric should be empty.
  ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
      /*count=*/0, /*action=*/MenuActionType::OpenInNewTab);

  // Create an entry in History which took place one day ago on
  // `kURLExternalWebsite`.
  const base::Time oneDayAgo = base::Time::Now() - base::Hours(24);
  AddEntryToHistoryService(kURLExternalWebsite, oneDayAgo);

  // Visit `kURLExternalWebsite`.
  [ChromeEarlGrey loadURL:kURLExternalWebsite];

  // Open Page Info.
  [ChromeEarlGreyUI openPageInfo];

  // Open Last Visited page.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_HISTORY))]
      performAction:grey_tap()];

  // Long press on the latest history element.
  [[[EarlGrey
      selectElementWithMatcher:
          HistoryEntry(
              base::UTF16ToUTF8(
                  url_formatter::
                      FormatUrlForDisplayOmitSchemePathTrivialSubdomainsAndMobilePrefix(
                          kURLExternalWebsite)),
              kTitleAndContentOfExternalWebsite)] atIndex:0]
      performAction:grey_longPress()];

  // Select "Open in New Tab" and confirm that new tab is opened with selected
  // URL.
  [ChromeEarlGrey verifyOpenInNewTabActionWithURL:kURLExternalWebsite];

  // Assert that the Context Menu Last Visited History Entry Actions metric is
  // populated.
  ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
      /*count=*/1, /*action=*/MenuActionType::OpenInNewTab);
}

// Tests display and selection of 'Open in New Window' in a context menu on a
// history entry from the Last Visited subpage.
- (void)testContextMenuOpenInNewWindow {
  if (![ChromeEarlGrey areMultipleWindowsSupported]) {
    EARL_GREY_TEST_DISABLED(@"Multiple windows can't be opened.");
  }

  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL testURL = self.testServer->GetURL(kURL1);

  // At the beginning of the test, the Context Menu Last Visited History Entry
  // Actions metric should be empty.
  ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
      /*count=*/0, /*action=*/MenuActionType::OpenInNewWindow);

  // Create an entry in History which took place one day ago on
  // `kURLExternalWebsite`.
  const base::Time oneDayAgo = base::Time::Now() - base::Hours(24);
  AddEntryToHistoryService(testURL, oneDayAgo);

  // Visit `kURLExternalWebsite`.
  [ChromeEarlGrey loadURL:testURL];

  // Open Page Info.
  [ChromeEarlGreyUI openPageInfo];

  // Open Last Visited page.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_HISTORY))]
      performAction:grey_tap()];

  // Long press on the latest history element.
  [[[EarlGrey
      selectElementWithMatcher:
          HistoryEntry(
              base::UTF16ToUTF8(
                  url_formatter::
                      FormatUrlForDisplayOmitSchemePathTrivialSubdomainsAndMobilePrefix(
                          testURL)),
              kTitleOfURL1)] atIndex:0] performAction:grey_longPress()];

  // Select "Open in New Window" and confirm that new window is opened with
  // selected URL.
  [ChromeEarlGrey verifyOpenInNewWindowActionWithContent:kContentOfURL1];

  // Assert that the Context Menu History Entry Actions metric is populated.
  ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
      /*count=*/1, /*action=*/MenuActionType::OpenInNewWindow);
}

// Tests display and selection of 'Open in New Incognito Tab' in a context menu
// on a history entry from the Last Visited subpage.
- (void)testContextMenuOpenInNewIncognitoTab {
  // At the beginning of the test, the Context Menu Last Visited History Entry
  // Actions metric should be empty.
  ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
      /*count=*/0, /*action=*/MenuActionType::OpenInNewIncognitoTab);

  // Create an entry in History which took place one day ago on
  // `kURLExternalWebsite`.
  const base::Time oneDayAgo = base::Time::Now() - base::Hours(24);
  AddEntryToHistoryService(kURLExternalWebsite, oneDayAgo);

  // Visit `kURLExternalWebsite`.
  [ChromeEarlGrey loadURL:kURLExternalWebsite];

  // Open Page Info.
  [ChromeEarlGreyUI openPageInfo];

  // Open Last Visited page.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_HISTORY))]
      performAction:grey_tap()];

  // Long press on the latest history element.
  [[[EarlGrey
      selectElementWithMatcher:
          HistoryEntry(
              base::UTF16ToUTF8(
                  url_formatter::
                      FormatUrlForDisplayOmitSchemePathTrivialSubdomainsAndMobilePrefix(
                          kURLExternalWebsite)),
              kTitleAndContentOfExternalWebsite)] atIndex:0]
      performAction:grey_longPress()];

  // Select "Open in New Incognito Tab" and confirm that new tab is opened in
  // incognito with the selected URL.
  [ChromeEarlGrey verifyOpenInIncognitoActionWithURL:kURLExternalWebsite];

  // Assert that the Context Menu Last Visited History Entry Actions metric is
  // populated.
  ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
      /*count=*/1, /*action=*/MenuActionType::OpenInNewIncognitoTab);
}

// Tests display and selection of 'Copy URL' in a context menu on a history
// entry from the Last Visited subpage.
- (void)testContextMenuCopy {
  // At the beginning of the test, the Context Menu Last Visited History Entry
  // Actions metric should be empty.
  ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
      /*count=*/0, /*action=*/MenuActionType::CopyURL);

  // Create an entry in History which took place one day ago on
  // `kURLExternalWebsite`.
  const base::Time oneDayAgo = base::Time::Now() - base::Hours(24);
  AddEntryToHistoryService(kURLExternalWebsite, oneDayAgo);

  // Visit `kURLExternalWebsite`.
  [ChromeEarlGrey loadURL:kURLExternalWebsite];

  // Open Page Info.
  [ChromeEarlGreyUI openPageInfo];

  // Open Last Visited page.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_HISTORY))]
      performAction:grey_tap()];

  // Long press on the latest history element.
  [[[EarlGrey
      selectElementWithMatcher:
          HistoryEntry(
              base::UTF16ToUTF8(
                  url_formatter::
                      FormatUrlForDisplayOmitSchemePathTrivialSubdomainsAndMobilePrefix(
                          kURLExternalWebsite)),
              kTitleAndContentOfExternalWebsite)] atIndex:0]
      performAction:grey_longPress()];

  // Tap "Copy URL" and wait for the URL to be copied to the pasteboard.
  [ChromeEarlGrey
      verifyCopyLinkActionWithText:[NSString
                                       stringWithUTF8String:kURLExternalWebsite
                                                                .spec()
                                                                .c_str()]];

  // Assert that the Context Menu Last Visited History Entry Actions metric is
  // populated.
  ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
      /*count=*/1, /*action=*/MenuActionType::CopyURL);
}

// Tests display and selection of "Share" in the context menu for a history
// entry from the Last Visited subpage.
- (void)testContextMenuShare {
  // At the beginning of the test, the Context Menu Last Visited History Entry
  // Actions metric should be empty.
  ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
      /*count=*/0, /*action=*/MenuActionType::Share);

  // Create an entry in History which took place one day ago on
  // `kURLExternalWebsite`.
  const base::Time oneDayAgo = base::Time::Now() - base::Hours(24);
  AddEntryToHistoryService(kURLExternalWebsite, oneDayAgo);

  // Visit `kURLExternalWebsite`.
  [ChromeEarlGrey loadURL:kURLExternalWebsite];

  // Open Page Info.
  [ChromeEarlGreyUI openPageInfo];

  // Open Last Visited page.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_HISTORY))]
      performAction:grey_tap()];

  // Long press on the history element.
  [[EarlGrey
      selectElementWithMatcher:
          HistoryEntry(
              base::UTF16ToUTF8(
                  url_formatter::
                      FormatUrlForDisplayOmitSchemePathTrivialSubdomainsAndMobilePrefix(
                          kURLExternalWebsite)),
              kTitleAndContentOfExternalWebsite)]
      performAction:grey_longPress()];

  [ChromeEarlGrey
      verifyShareActionWithURL:kURLExternalWebsite
                     pageTitle:[NSString
                                   stringWithUTF8String:
                                       kTitleAndContentOfExternalWebsite]];

  // Assert that the Context Menu Last Visited History Entry Actions metric is
  // populated.
  ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
      /*count=*/1, /*action=*/MenuActionType::Share);
}

// Tests the Delete context menu action for a History entry from the Last
// Visited subpage.
- (void)testContextMenuDelete {
  // At the beginning of the test, the Context Menu Last Visited History Entry
  // Actions metric should be empty.
  ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
      /*count=*/0, /*action=*/MenuActionType::Delete);

  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL URL1 = self.testServer->GetURL(kURL1);
  const GURL URL2 = self.testServer->GetURL(kURL2);

  // Create two entries in History which took place one day ago and two days
  // ago, respectively.
  const base::Time oneDayAgo = base::Time::Now() - base::Hours(24);
  const base::Time twoDaysAgo = base::Time::Now() - base::Hours(48);
  AddEntryToHistoryService(URL1, oneDayAgo);
  AddEntryToHistoryService(URL2, twoDaysAgo);

  // Visit `URL1`.
  [ChromeEarlGrey loadURL:URL1];

  // Open Page Info.
  [ChromeEarlGreyUI openPageInfo];

  // Open Last Visited page.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_PAGE_INFO_HISTORY))]
      performAction:grey_tap()];

  // Long press on the history element.
  [[EarlGrey
      selectElementWithMatcher:
          HistoryEntry(
              base::UTF16ToUTF8(
                  url_formatter::
                      FormatUrlForDisplayOmitSchemePathTrivialSubdomainsAndMobilePrefix(
                          URL1)),
              kTitleOfURL1)] performAction:grey_longPress()];

  [[EarlGrey selectElementWithMatcher:DeleteButton()] performAction:grey_tap()];

  // Wait for the animations to be done.
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:
          HistoryEntry(
              base::UTF16ToUTF8(
                  url_formatter::
                      FormatUrlForDisplayOmitSchemePathTrivialSubdomainsAndMobilePrefix(
                          URL2)),
              URL2.GetContent())];

  // Assert that the deleted entry is gone.
  [[EarlGrey
      selectElementWithMatcher:
          HistoryEntry(
              base::UTF16ToUTF8(
                  url_formatter::
                      FormatUrlForDisplayOmitSchemePathTrivialSubdomainsAndMobilePrefix(
                          URL1)),
              URL1.GetContent())] assertWithMatcher:grey_nil()];

  // Assert that the Context Menu Last Visited History Entry Actions metric is
  // populated.
  ExpectContextMenuLastVisitedHistoryEntryActionsHistogram(
      /*count=*/1, /*action=*/MenuActionType::Delete);

  // Assert that page_info::PAGE_INFO_HISTORY_ENTRY_REMOVED metric was recorded.
  ExpectPageInfoActionHistograms(page_info::PAGE_INFO_HISTORY_ENTRY_REMOVED);
}

// Tests that we don't crash when showing the page info twice (prevent
// regression from (crbug.com/1486309).
- (void)testShowingPageInfoTwice {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGreyUI openPageInfo];

  // Check that the page info view has appeared.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPageInfoViewAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];

  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPageInfoViewAccessibilityIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];

  // Check that the page info view has disappeared.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPageInfoViewAccessibilityIdentifier)]
      assertWithMatcher:grey_not(grey_sufficientlyVisible())];

  // Reopen the page.
  [ChromeEarlGreyUI openPageInfo];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPageInfoViewAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that Page Info is dismissed when the page navigates to another document
// while Page Info is open, so that it never describes a page that is no longer
// displayed.
- (void)testPageNavigationDismissesPageInfo {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL URL1 = self.testServer->GetURL(kURL1);
  const GURL URL2 = self.testServer->GetURL(kURL2);

  [ChromeEarlGrey loadURL:URL2];
  [ChromeEarlGreyUI openPageInfo];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kPageInfoViewAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Let the page navigate itself, as a timer-driven page would.
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:
          [NSString stringWithFormat:@"window.location.href = '%@';",
                                     base::SysUTF8ToNSString(URL1.spec())]];

  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          grey_accessibilityID(kPageInfoViewAccessibilityIdentifier)];
  [ChromeEarlGrey waitForWebStateContainingText:kContentOfURL1];
}

@end
