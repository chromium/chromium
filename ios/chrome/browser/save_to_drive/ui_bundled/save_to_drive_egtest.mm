// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/notreached.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/enterprise/connectors/core/cloud_content_scanning/upload_request_test_server.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/policy/policy_constants.h"
#import "components/safe_browsing/core/common/safebrowsing_switches.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_confirmation/account_picker_confirmation_screen_constants.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_screen/account_picker_screen_constants.h"
#import "ios/chrome/browser/authentication/test/separate_profiles_util.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/authentication/test/signin_matchers.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/views/views_constants.h"
#import "ios/chrome/browser/download/ui/download_manager_constants.h"
#import "ios/chrome/browser/drive/model/drive_metrics.h"
#import "ios/chrome/browser/drive/model/drive_policy.h"
#import "ios/chrome/browser/drive/model/test_constants.h"
#import "ios/chrome/browser/enterprise/connectors/analysis/test/analysis_connectors_app_interface.h"
#import "ios/chrome/browser/google_one/test/constants.h"
#import "ios/chrome/browser/google_one/test/google_one_app_interface.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/policy/model/policy_earl_grey_utils.h"
#import "ios/chrome/browser/policy/model/scoped_policy_list.h"
#import "ios/chrome/browser/save_to_drive/ui_bundled/file_destination_picker_constants.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/earl_grey/earl_grey_scoped_block_swizzler.h"
#import "ios/public/provider/chrome/browser/google_one/google_one_api.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/testing/embedded_test_server_handlers.h"
#import "net/base/url_util.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/request_handler_util.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Matcher for "SAVE..." button on Download Manager UI, which is presented
// instead of the "DOWNLOAD" button when multiple destinations are available for
// downloads.
id<GREYMatcher> SaveEllipsisButton() {
  return grey_allOf(
      grey_accessibilityID(kDownloadManagerSaveEllipsisAccessibilityIdentifier),
      grey_enabled(), grey_sufficientlyVisible(), nil);
}

// Matcher for "DOWNLOAD" button when one destination is available for
// downloads.
id<GREYMatcher> DownloadButton() {
  return grey_allOf(
      grey_accessibilityID(kDownloadManagerDownloadAccessibilityIdentifier),
      grey_enabled(), nil);
}

// Matcher for "Files" destination button in File destination picker UI.
id<GREYMatcher> FileDestinationFilesButton() {
  return grey_allOf(
      grey_accessibilityID(kFileDestinationPickerFilesAccessibilityIdentifier),
      grey_interactable(), nil);
}

// Matcher for "Files" with subtitle "Blocked by your organization" destination
// button in File destination picker UI.
id<GREYMatcher> FileDestinationDownloadRestrictionFilesButton() {
  return grey_allOf(
      grey_accessibilityID(
          kFileDestinationPickerDownloadRestrictionFilesAccessibilityIdentifier),
      grey_interactable(), nil);
}

// Matcher for "Drive" destination button in File destination picker UI.
id<GREYMatcher> FileDestinationDriveButton() {
  return grey_allOf(
      grey_accessibilityID(kFileDestinationPickerDriveAccessibilityIdentifier),
      grey_interactable(), nil);
}

// Matcher for "GET THE APP" button on Download Manager UI.
id<GREYMatcher> DownloadManagerGetTheAppButton() {
  return grey_allOf(
      grey_accessibilityID(kDownloadManagerInstallAppAccessibilityIdentifier),
      grey_enabled(), grey_interactable(), nil);
}

// Matcher for "OPEN" (in Drive) button on Download Manager UI.
id<GREYMatcher> DownloadManagerOpenInDriveButton() {
  return grey_allOf(
      grey_accessibilityID(kDownloadManagerOpenInDriveAccessibilityIdentifier),
      grey_enabled(), grey_interactable(), nil);
}

// Matcher for "TRY AGAIN" button on Download Manager UI.
id<GREYMatcher> DownloadManagerTryAgainButton() {
  return grey_allOf(
      grey_accessibilityID(kDownloadManagerTryAgainAccessibilityIdentifier),
      grey_enabled(), grey_interactable(), nil);
}

// Matcher for "Couldn't download" error label (non-resumable failure).
id<GREYMatcher> DownloadManagerCannotBeRetriedLabel() {
  return grey_allOf(grey_text(l10n_util::GetNSString(
                        IDS_IOS_DOWNLOAD_MANAGER_CANNOT_BE_RETRIED)),
                    grey_sufficientlyVisible(), nil);
}

// Matcher for the close button on the Download Manager UI.
id<GREYMatcher> DownloadManagerCloseButton() {
  return grey_allOf(
      grey_accessibilityID(kDownloadManagerCloseButtonAccessibilityIdentifier),
      grey_sufficientlyVisible(), nil);
}

// Matcher for the account picker.
id<GREYMatcher> AccountPicker() {
  return grey_allOf(
      grey_accessibilityID(
          kAccountPickerScreenNavigationControllerAccessibilityIdentifier),
      grey_sufficientlyVisible(), nil);
}

// Matcher for the "Save" button in the account picker.
id<GREYMatcher> AccountPickerPrimaryButton() {
  return grey_allOf(
      grey_accessibilityID(kAccountPickerPrimaryButtonAccessibilityIdentifier),
      grey_interactable(), nil);
}

// Matcher for "Manage storage" button in the alert
id<GREYMatcher> ManageStorageButton() {
  // For some reason, the alert buttons are not buttons. Use "interactable
  // labels" instead.
  return grey_allOf(grey_text(l10n_util::GetNSString(
                        IDS_IOS_MANAGE_STORAGE_ALERT_MANAGE_STORAGE_BUTTON)),
                    grey_interactable(), nil);
}

// Matcher for "GoogleOne" view (or at least a mock of it).
id<GREYMatcher> G1View() {
  return grey_accessibilityID(kTestGoogleOneControllerAccessibilityID);
}

// Matcher for consistency sign-in promo.
id<GREYMatcher> SigninPromo() {
  return grey_allOf(
      grey_accessibilityID(kConsistencySigninAccessibilityIdentifier),
      grey_sufficientlyVisible(), nil);
}

// Matcher for consistency sign-in promo primary button.
id<GREYMatcher> SigninPromoPrimaryButton() {
  return chrome_test_util::ConsistencySigninPrimaryButtonMatcher();
}

// Matcher for consistency sign-in promo cancel button.
id<GREYMatcher> SigninPromoCancelButton() {
  return chrome_test_util::ConsistencySigninSkipButtonMatcher();
}

// Provides downloads landing page with download link.
std::unique_ptr<net::test_server::HttpResponse> GetResponse(
    const net::test_server::HttpRequest& request) {
  auto result = std::make_unique<net::test_server::BasicHttpResponse>();
  result->set_code(net::HTTP_OK);
  std::string size = "50000";
  net::GetValueForKeyInQuery(request.GetURL(), "size", &size);
  result->set_content(base::StringPrintf(
      "<a id='download' href='/download-example?%s'>Download</a>",
      size.c_str()));
  return result;
}

}  // namespace

@interface SaveToDriveTestCase : ChromeTestCase
@end

@implementation SaveToDriveTestCase {
  std::unique_ptr<enterprise_connectors::test::UploadRequestTestServer>
      _uploadServer;
}

- (void)setUp {
  if ([self isEnterpriseDownloadTest]) {
    _uploadServer = std::make_unique<
        enterprise_connectors::test::UploadRequestTestServer>();
    // Start must be called before `[super setUp]` as the server URL is passed
    // in `appConfigurationForTestCase`.
    if (!_uploadServer->Start()) {
      NOTREACHED();
    }
  }

  [super setUp];

  self.testServer->RegisterRequestHandler(
      base::BindRepeating(&net::test_server::HandlePrefixedRequest, "/",
                          base::BindRepeating(&GetResponse)));

  self.testServer->RegisterRequestHandler(base::BindRepeating(
      &net::test_server::HandlePrefixedRequest, "/download-example",
      base::BindRepeating(&testing::HandleDownload)));

  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");

  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);
}

- (void)tearDownHelper {
  if ([self isEnterpriseDownloadTest]) {
    [AnalysisConnectorsAppInterface clearBrowserDMToken];
    [AnalysisConnectorsAppInterface clearDownloadProtectionRules];
  }
  [GoogleOneAppInterface restoreGoogleOneController];
  [super tearDownHelper];
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration configuration = [super appConfigurationForTestCase];
  if ([self isRunningTest:@selector(testCanRetryDownloadToDrive)]) {
    const std::string commandLineSwitch =
        std::string(kTestDriveFileUploaderCommandLineSwitch);
    const std::string commandLineValue =
        std::string(kTestDriveFileUploaderCommandLineSwitchFailAndThenSucceed);
    configuration.additional_args.push_back(base::StringPrintf(
        "--%s=%s", commandLineSwitch.c_str(), commandLineValue.c_str()));
  }
  if ([self isRunningTest:@selector(testDriveFullStorage)] ||
      [self isRunningTest:@selector(testDriveFullStorageSignedOut)]) {
    const std::string commandLineSwitch =
        std::string(kTestDriveFileUploaderCommandLineSwitch);
    const std::string commandLineValue =
        std::string(kTestDriveFileUploaderCommandLineSwitchFullStorage);
    configuration.additional_args.push_back(base::StringPrintf(
        "--%s=%s", commandLineSwitch.c_str(), commandLineValue.c_str()));
  }
  if ([self isEnterpriseDownloadTest]) {
    configuration.additional_args.push_back(base::StringPrintf(
        "--%s=%s", safe_browsing::switches::kCloudBinaryUploadServiceUrlFlag,
        _uploadServer->GetServiceURL().spec().c_str()));
    if ([self isRunningTest:@selector(testSaveToDriveHiddenTabWarningClosed)]) {
      _uploadServer->SetScanResultWarn();
    } else {
      _uploadServer->SetScanResultSuccess();
    }
  }
  return configuration;
}

- (BOOL)isEnterpriseDownloadTest {
  return [self isRunningTest:@selector(testSaveToDriveNonBlockingDLPScan)] ||
         [self isRunningTest:@selector(testSaveToDriveHiddenTabWarningClosed)];
}

// Signs in, loads the download page at `relativePath`, opens the Save to Drive
// picker, selects Drive, and starts the download.
- (void)startSaveToDriveDownloadAtPath:(const std::string&)relativePath {
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [ChromeEarlGrey loadURL:self.testServer->GetURL(relativePath)];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:FileDestinationDriveButton()];
  [[EarlGrey selectElementWithMatcher:FileDestinationDriveButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:AccountPicker()];
}

// Tests that when the user is signed-in, they can choose "Files" as destination
// for their download in the file destination picker, tap "Save" in the account
// picker. Tests that after a few seconds, the file has been downloaded
// successfully and a "OPEN IN..." button is displayed.
- (void)testCanDownloadToFiles {
  // Sign-in.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "Drive" button is presented and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  // Wait for the account picker to appear, select "Files" and tap "Save".
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:FileDestinationFilesButton()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kFileDestinationPickerFilesAccessibilityIdentifier),
                     grey_accessibilityTrait(UIAccessibilityTraitButton), nil)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:FileDestinationFilesButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];
  // Wait for the account picker to disappear.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:AccountPicker()];
  // Check that after a few seconds, the "OPEN IN..." button appears.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:chrome_test_util::OpenInButton()
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];
}

// Tests that when the user is signed-in with an invalid auth, they can choose
// "Files" as destination for their download in the file destination picker, tap
// "Save" in the account picker. Tests that after a few seconds, the file has
// been downloaded successfully and a "OPEN IN..." button is displayed.
- (void)testCanDownloadToFilesWithInvalidAuth {
  // Sign-in.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  [SigninEarlGrey setPersistentAuthErrorForAccount:CoreAccountId::FromGaiaId(
                                                       fakeIdentity.gaiaId)];
  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "Drive" button is presented and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  // Wait for the account picker to appear, select "Files" and tap "Save".
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:FileDestinationFilesButton()];
  [[EarlGrey selectElementWithMatcher:FileDestinationFilesButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];
  // Wait for the account picker to disappear.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:AccountPicker()];
  // Check that after a few seconds, the "OPEN IN..." button appears.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:chrome_test_util::OpenInButton()
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];
}

// Tests that when the user is signed-in, the destination "Files" shows a
// subtitle regarding download restrictions.
- (void)testDownloadRestrictionToFiles {
  [ChromeEarlGrey
      setIntegerValue:static_cast<int>(policy::DownloadRestriction::ALL_FILES)
          forUserPref:policy::policy_prefs::kDownloadRestrictions];
  // Sign-in.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "Save in" button is presented and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  // Wait for the account picker to appear with download restrictions on files.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      FileDestinationDownloadRestrictionFilesButton()];
}

// Tests that when the user is signed-in, they can choose "Drive" as destination
// for their download in the file destination picker, tap "Save" in the account
// picker. Tests that after a few seconds, the file has been downloaded
// successfully and a "GET THE APP" button is displayed.
- (void)testCanDownloadToDrive {
  // Sign-in.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "Drive" button is presented and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  // Wait for the account picker to appear, select "Drive" and tap "Save".
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:FileDestinationDriveButton()];
  [[EarlGrey selectElementWithMatcher:FileDestinationDriveButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];
  // Wait for the account picker to disappear.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:AccountPicker()];
  // Check that after a few seconds, the "GET THE APP" button appears.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:DownloadManagerGetTheAppButton()
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];
  // Check that the sign-in status histogram records kSignedIn.
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:static_cast<int>(
                                          SaveToDriveSignInStatus::kSignedIn)
                         forHistogram:@(kSaveToDriveSignInStatus)],
      @"Unexpected histogram error for sign in status.");
}

// Tests that if the storage is full, an alert is displayed and user can open G1
// settings to manage their storage.
- (void)testDriveFullStorage {
  [GoogleOneAppInterface overrideGoogleOneController];
  // Sign-in.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "Drive" button is presented and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  // Wait for the account picker to appear, select "Drive" and tap "Save".
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:FileDestinationDriveButton()];
  [[EarlGrey selectElementWithMatcher:FileDestinationDriveButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];

  // Wait for the alert to appear and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ManageStorageButton()];
  [[EarlGrey selectElementWithMatcher:ManageStorageButton()]
      performAction:grey_tap()];

  // Wait for the G1 view to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:G1View()];
}

// Tests that if the storage is full when signed out, an alert is displayed and
// user can open G1 settings to manage their storage.
- (void)testDriveFullStorageSignedOut {
  [GoogleOneAppInterface overrideGoogleOneController];
  // Add account on device.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity];
  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "Drive" button is presented and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  // Wait for the account picker to appear, select "Drive" and tap "Save".
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:FileDestinationDriveButton()];
  [[EarlGrey selectElementWithMatcher:FileDestinationDriveButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];
  // Wait for the consistency sign in promo to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SigninPromo()];
  // Tap the "Sign in" button.
  [[EarlGrey selectElementWithMatcher:SigninPromoPrimaryButton()]
      performAction:grey_tap()];
  // Tap the "Sign in" confirmation popup.
  [SigninEarlGreyUI dismissSigninConfirmationSnackbarForIdentity:fakeIdentity
                                                   assertVisible:YES];
  // Wait for the alert to appear and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ManageStorageButton()];
  [[EarlGrey selectElementWithMatcher:ManageStorageButton()]
      performAction:grey_tap()];
  // Wait for the G1 view to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:G1View()];
}

// Tests that when the user is signed-in, they can choose Drive as destination
// for their download, tap "Save" in the account picker. Tests that after a few
// seconds, if the file upload fails, the user can tap "TRY AGAIN..." in the
// download manager, and after a few seconds, when the upload succeeds, an "GET
// THE APP" button is displayed.
- (void)testCanRetryDownloadToDrive {
  // Sign-in.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  // Load a page with a download button and tap the download button. The file
  // name of the file to download is set to
  // `kTestDriveFileUploaderTryAgainFileName` so that the upload fails during
  // the first attempt.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "Drive" button is presented and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  // Wait for the account picker to appear, select "Drive" and tap "Save".
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:FileDestinationDriveButton()];
  [[EarlGrey selectElementWithMatcher:FileDestinationDriveButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];
  // Wait for the account picker to disappear.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:AccountPicker()];
  // Check that after a few seconds, when the uplaod fails, the "Try Again..."
  // button appears.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:DownloadManagerTryAgainButton()
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];
  [[EarlGrey selectElementWithMatcher:DownloadManagerTryAgainButton()]
      performAction:grey_tap()];
  // Check that after a few seconds, when the upload succeeds, the "GET THE APP"
  // button appears.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:DownloadManagerGetTheAppButton()
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];
}

// Test that the account picker is displayed when signed out without account on
// device.
- (void)testSaveToDriveDisplayedWhenSignedOut {
  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "SAVE..." button is presented instead of the "DOWNLOAD"
  // button.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  // Tap that the "SAVE..." button.
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  // Wait for the account picker to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  // Tap the "Drive" button.
  [[EarlGrey selectElementWithMatcher:FileDestinationDriveButton()]
      performAction:grey_tap()];
  // Check that the identity button is hidden.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::AccountChooserButtonMatcher(
                                   nil)] assertWithMatcher:grey_notVisible()];
  // Tap the "Save" button.
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];
  // Wait for the account picker to disappear.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:AccountPicker()];
  // Wait for the consistency sign in promo to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SigninPromo()];
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_IOS_SIGNIN_PROMO_SAVE_TO_DRIVE))]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Tap the "Cancel" button.
  [[EarlGrey selectElementWithMatcher:SigninPromoCancelButton()]
      performAction:grey_tap()];
  // Check that the sign-in status histogram records
  // kSignedOutWithoutAccountOnDevice.
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:static_cast<int>(
                                          SaveToDriveSignInStatus::
                                              kSignedOutWithoutAccountOnDevice)
                         forHistogram:@(kSaveToDriveSignInStatus)],
      @"Unexpected histogram error for sign in status.");
  // Check that the sign-in result histogram records kSignInCanceled.
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:static_cast<int>(SaveToDriveSignInResult::
                                                           kSignInCanceled)
                         forHistogram:@(kSaveToDriveSignInResult)],
      @"Unexpected histogram error for sign in result.");
}

// Test Save to Drive when signed out with account on device.
- (void)testSaveToDriveWhenSignedOutWithAccountOnDevice {
  // Add fake identity.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity];
  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "SAVE..." button is presented instead of the "DOWNLOAD"
  // button.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  // Tap that the "SAVE..." button.
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  // Wait for the account picker to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  // Tap the "Drive" button.
  [[EarlGrey selectElementWithMatcher:FileDestinationDriveButton()]
      performAction:grey_tap()];
  // Check that the identity button is hidden.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::AccountChooserButtonMatcher(
                                   fakeIdentity)]
      assertWithMatcher:grey_notVisible()];
  // Tap the "Save" button.
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];
  // Wait for the account picker to disappear.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:AccountPicker()];
  // Wait for the consistency sign in promo to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SigninPromo()];
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetNSString(
                                          IDS_IOS_SIGNIN_PROMO_SAVE_TO_DRIVE))]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Tap the "Sign in" button.
  [[EarlGrey selectElementWithMatcher:SigninPromoPrimaryButton()]
      performAction:grey_tap()];
  // Tap the "Sign in" confirmation popup.
  [SigninEarlGreyUI dismissSigninConfirmationSnackbarForIdentity:fakeIdentity
                                                   assertVisible:YES];
  // Check that after a few seconds, the "GET THE APP" button appears.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:DownloadManagerGetTheAppButton()
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];
  // Check that the sign-in status histogram records
  // kSignedOutWithAccountOnDevice.
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:static_cast<int>(
                                          SaveToDriveSignInStatus::
                                              kSignedOutWithAccountOnDevice)
                         forHistogram:@(kSaveToDriveSignInStatus)],
      @"Unexpected histogram error for sign in status.");
  // Check that the sign-in result histogram records kSignInSuccess.
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:static_cast<int>(SaveToDriveSignInResult::
                                                           kSignInSuccess)
                         forHistogram:@(kSaveToDriveSignInResult)],
      @"Unexpected histogram error for sign in result.");
}

// Tests that "DOWNLOAD" button is presented instead of "SAVE..." in Incognito.
- (void)testIncognitoDisablesSaveToDrive {
  // Sign-in.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  // Switch to Incognito.
  [ChromeEarlGrey openNewIncognitoTab];
  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "DOWNLOAD" button is presented instead of "SAVE...".
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:DownloadButton()];
}

// Tests that "DOWNLOAD" button is presented instead of "SAVE..." when
// enterprise policy explicitly disables Save to Drive.
- (void)testPolicyDisablesSaveToDrive {
  // Temporary disable Save to Drive using policy.
  ScopedPolicyList disableSaveToDrive;
  disableSaveToDrive.SetPolicy(
      static_cast<int>(SaveToDrivePolicySettings::kDisabled),
      policy::key::kDownloadManagerSaveToDriveSettings);
  // Sign-in.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "DOWNLOAD" button is presented instead of "SAVE...".
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:DownloadButton()];
}

// Tests that when the user taps "Save" in the account selection, the selected
// account and file destination are memorized and presented as the default
// option for the next time.
- (void)testSaveToDriveMemorizesLastSelectedAccount {
  [ChromeEarlGrey clearUserPrefWithName:prefs::kIosSaveToDriveDefaultGaiaId];
  // Sign-in.
  FakeSystemIdentity* fakeIdentity1 = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity1];
  // Add a second fake identity to the device.
  FakeSystemIdentity* fakeIdentity2 = [FakeSystemIdentity fakeIdentity2];
  [SigninEarlGrey addFakeIdentity:fakeIdentity2];
  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "SAVE..." button is presented and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  // Check that the identity button is hidden.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::AccountChooserButtonMatcher(
                                   fakeIdentity1)]
      assertWithMatcher:grey_notVisible()];
  // Select "Drive" as destination.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:FileDestinationDriveButton()];
  [[EarlGrey selectElementWithMatcher:FileDestinationDriveButton()]
      performAction:grey_tap()];
  // Check that the selected identity is initially the signed-in identity.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::AccountChooserButtonMatcher(
                                   fakeIdentity1)]
      assertWithMatcher:grey_interactable()];
  // Tap the identity button and select the second account.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::AccountChooserButtonMatcher(
                                   fakeIdentity1)] performAction:grey_tap()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::IdentityCellMatcherForEmail(
                                   fakeIdentity2.userEmail)]
      performAction:grey_tap()];
  // Check that the second identity is now selected.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::AccountChooserButtonMatcher(
                                   fakeIdentity2)]
      assertWithMatcher:grey_interactable()];
  // Tap "Save".
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];
  // Wait for the account picker to disappear.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:AccountPicker()];
  // Check that after a few seconds, the "GET THE APP" button appears.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:DownloadManagerGetTheAppButton()
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];
  // Tap the download button and the "SAVE..." button again.
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  // Check that the second identity is now selected by default.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::AccountChooserButtonMatcher(
                                   fakeIdentity2)]
      assertWithMatcher:grey_interactable()];
}

// Tests that removing the account while a Save to Drive download is in progress
// fails the download and shows an error, instead of getting stuck.
- (void)testSaveToDriveAccountRemoved {
  // Sign-in.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];

  // Load a page with a download button and tap the download button. Use a
  // larger size so the download is still in progress when the identity is
  // removed.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/?size=100000")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];

  // Check that the "Drive" button is presented and tap it.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kDownloadManagerSaveEllipsisAccessibilityIdentifier),
                     grey_enabled(), nil)];
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kDownloadManagerSaveEllipsisAccessibilityIdentifier),
                     grey_enabled(), nil)] performAction:grey_tap()];

  // Wait for the account picker to appear, select "Drive" and tap "Save".
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:FileDestinationDriveButton()];
  [[EarlGrey selectElementWithMatcher:FileDestinationDriveButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];

  // Wait for the download manager to appear (signifying that the picker was
  // successfully dismissed and download has started).
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:DownloadManagerCloseButton()];

  // While download is in progress, remove account.
  [SigninEarlGrey forgetFakeIdentity:fakeIdentity];

  // Wait for the identity to be fully removed from the system.
  ConditionBlock condition = ^bool {
    return ![SigninEarlGrey isIdentityAdded:fakeIdentity];
  };
  GREYAssert(base::test::ios::WaitUntilConditionOrTimeout(
                 base::test::ios::kWaitForActionTimeout, condition),
             @"Identity was not removed.");

  // Verify that the user is signed out.
  [SigninEarlGrey verifySignedOut];

  // Verify that "Couldn't download" error is displayed.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:DownloadManagerCannotBeRetriedLabel()
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];

  // Verify that the "Try Again" button does NOT appear (non-resumable).
  [[EarlGrey selectElementWithMatcher:DownloadManagerTryAgainButton()]
      assertWithMatcher:grey_nil()];
}

// Tests that when the user is signed-out and has a managed account on device,
// selecting that account for Save to Drive triggers a profile switch alert.
// In this test, the user cancels the profile switch.
- (void)testSaveToDriveSwitchProfileCancel {
  // Add fake managed identity.
  FakeSystemIdentity* fakeManagedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:fakeManagedIdentity];

  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];

  // Check that the "SAVE..." button is presented and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];

  // Select "Drive" as destination.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  [[EarlGrey selectElementWithMatcher:FileDestinationDriveButton()]
      performAction:grey_tap()];

  // Tap "Save".
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];

  // Wait for the sign-in flow to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SigninPromo()];

  // Tap the "Sign in" button.
  [[EarlGrey selectElementWithMatcher:SigninPromoPrimaryButton()]
      performAction:grey_tap()];

  // Wait for and confirm enterprise onboarding.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      ManagedProfileCreationScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackPrimaryButton()]
      performAction:grey_tap()];

  // Check for the profile switch alert.
  id<GREYMatcher> titleMatcher = grey_text(l10n_util::GetNSString(
      IDS_IOS_SAVE_TO_DRIVE_CONFIRM_CHANGE_PROFILE_TITLE));
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:titleMatcher];

  // Cancel the alert.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::AlertItemWithAccessibilityLabelId(
                     IDS_CANCEL)] performAction:grey_tap()];

  // Check that the alert and the sign-in promo disappear.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:titleMatcher];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:SigninPromo()];
}

// Tests that when the user is signed-out and has a managed account on device,
// selecting that account for Save to Drive triggers a profile switch alert.
// In this test, the user confirms the profile switch and the save succeeds.
- (void)testSaveToDriveSwitchProfileSwitch {
  // Add fake managed identity.
  FakeSystemIdentity* fakeManagedIdentity =
      [FakeSystemIdentity fakeManagedIdentity];
  [SigninEarlGrey addFakeIdentity:fakeManagedIdentity];

  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];

  // Check that the "SAVE..." button is presented and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];

  // Select "Drive" as destination.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  [[EarlGrey selectElementWithMatcher:FileDestinationDriveButton()]
      performAction:grey_tap()];

  // Tap "Save".
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];

  // Wait for the sign-in flow to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SigninPromo()];

  // Tap the "Sign in" button.
  [[EarlGrey selectElementWithMatcher:SigninPromoPrimaryButton()]
      performAction:grey_tap()];

  // Wait for and confirm enterprise onboarding.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      ManagedProfileCreationScreenMatcher()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::ButtonStackPrimaryButton()]
      performAction:grey_tap()];

  // Check for the profile switch alert.
  id<GREYMatcher> titleMatcher = grey_text(l10n_util::GetNSString(
      IDS_IOS_SAVE_TO_DRIVE_CONFIRM_CHANGE_PROFILE_TITLE));
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:titleMatcher];

  // Switch profiles.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::AlertItemWithAccessibilityLabelId(
                     IDS_IOS_SAVE_TO_DRIVE_CONFIRM_CHANGE_PROFILE_BUTTON)]
      performAction:grey_tap()];

  // Wait for the history sync screen.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:HistoryScreenMatcher()];
}

// Tests that uninstalling the Google Drive app while download manager UI is
// shown updates the button from "OPEN" in Drive to "GET THE APP".
- (void)testDownloadToDriveAppUninstalledUpdatesButton {
  auto canOpenURLSwizzler = std::make_unique<EarlGreyScopedBlockSwizzler>(
      @"UIApplication", @"canOpenURL:", ^BOOL(id blockSelf, NSURL* url) {
        if ([url.scheme isEqualToString:@"googledrive"]) {
          return YES;
        }
        return NO;
      });

  // Sign-in.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  // Load a page with a download button and tap the download button.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  // Check that the "SAVE..." button is presented and tap it.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SaveEllipsisButton()];
  [[EarlGrey selectElementWithMatcher:SaveEllipsisButton()]
      performAction:grey_tap()];
  // Wait for the account picker to appear, select "Drive" and tap "Save".
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:AccountPicker()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:FileDestinationDriveButton()];
  [[EarlGrey selectElementWithMatcher:FileDestinationDriveButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:AccountPickerPrimaryButton()]
      performAction:grey_tap()];
  // Wait for the account picker to disappear.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:AccountPicker()];
  // Check that after a few seconds, the "OPEN" (in Drive) button appears.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:DownloadManagerOpenInDriveButton()
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];

  // Simulate Drive app being uninstalled.
  canOpenURLSwizzler.reset();
  [[AppLaunchManager sharedManager] backgroundAndForegroundApp];

  // Check that the "GET THE APP" button appears.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:DownloadManagerGetTheAppButton()
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];
}

// Tests that Save to Drive proceeds with uploading to Drive while a
// non-blocking DLP scan runs asynchronously in the background.
- (void)testSaveToDriveNonBlockingDLPScan {
  [AnalysisConnectorsAppInterface setNonBlockingDownloadProtectionRules];
  [AnalysisConnectorsAppInterface setBrowserDMToken];

  [self startSaveToDriveDownloadAtPath:"/?size=5000"];

  // Upload to Drive proceeds after the non-blocking file clone completes.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:DownloadManagerGetTheAppButton()
                                  timeout:base::test::ios::
                                              kWaitForDownloadTimeout];

  // Background DLP scan request also completes.
  enterprise_connectors::test::UploadRequestTestServer* uploadServer =
      _uploadServer.get();
  GREYAssert(base::test::ios::WaitUntilConditionOrTimeout(
                 base::test::ios::kWaitForDownloadTimeout,
                 ^{
                   return uploadServer->GetRequestCount() == 1;
                 }),
             @"Expected 1 scan request but received %d request(s)",
             _uploadServer->GetRequestCount());
}

// Tests that closing a hidden tab with a deferred Save to Drive DLP warning
// cleans up safely without crashing.
- (void)testSaveToDriveHiddenTabWarningClosed {
  [AnalysisConnectorsAppInterface setDownloadProtectionRules];
  [AnalysisConnectorsAppInterface setBrowserDMToken];

  // Use a 30 KB download (~3s) so switching to a new tab hides the download tab
  // before the download and blocking DLP scan finish.
  [self startSaveToDriveDownloadAtPath:"/?size=30000"];
  [ChromeEarlGrey openNewTab];

  // Wait for the blocking DLP scan request from the hidden tab.
  enterprise_connectors::test::UploadRequestTestServer* uploadServer =
      _uploadServer.get();
  GREYAssert(base::test::ios::WaitUntilConditionOrTimeout(
                 base::test::ios::kWaitForDownloadTimeout,
                 ^{
                   return uploadServer->GetRequestCount() == 1;
                 }),
             @"Expected 1 scan request but received %d request(s)",
             _uploadServer->GetRequestCount());

  // Close the hidden tab carrying the deferred warning callback.
  [ChromeEarlGrey closeTabAtIndex:0];
  [ChromeEarlGrey waitForMainTabCount:1];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::AlertItemWithAccessibilityLabelId(
                     IDS_IOS_ENTERPRISE_FILE_DOWNLOAD_WARN_CONTINUE_BUTTON)]
      assertWithMatcher:grey_nil()];
}

@end
