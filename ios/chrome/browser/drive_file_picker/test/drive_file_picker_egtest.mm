// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/ios/ios_util.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/authentication/test/signin_matchers.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_metrics_constants.h"
#import "ios/chrome/browser/drive_file_picker/test/drive_file_picker_app_interface.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_constants.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/testing/earl_grey/matchers.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Matcher for the drive file picker navigation view controller.
id<GREYMatcher> DriveFilePickerNavigationViewControllerMatcher() {
  return grey_accessibilityID(kDriveFilePickerAccessibilityIdentifier);
}

// Matcher for the confirm button, depending on an enabled/disabled state.
id<GREYMatcher> ConfirmButtonMatcher(BOOL enabled) {
  id<GREYMatcher> enabled_matcher =
      enabled ? grey_enabled() : grey_not(grey_enabled());
  return grey_allOf(
      grey_accessibilityID(kDriveFilePickerConfirmButtonIdentifier),
      enabled_matcher, nil);
}

// Matcher for the sort button, depending on an enabled/disabled state.
id<GREYMatcher> SortButtonMatcher(BOOL enabled) {
  id<GREYMatcher> enabled_matcher =
      enabled ? grey_enabled() : grey_not(grey_enabled());
  return grey_allOf(grey_accessibilityID(kDriveFilePickerSortButtonIdentifier),
                    enabled_matcher, nil);
}

// Matcher for the filter button, depending on an enabled/disabled state.
id<GREYMatcher> FilterButtonMatcher(BOOL enabled) {
  id<GREYMatcher> enabled_matcher =
      enabled ? grey_enabled() : grey_not(grey_enabled());
  return grey_allOf(
      grey_accessibilityID(kDriveFilePickerFilterButtonIdentifier),
      enabled_matcher, nil);
}

// Matcher for the identity button based on a given email.
id<GREYMatcher> IdentityButtonMatcher(NSString* email) {
  return grey_allOf(grey_accessibilityID(kDriveFilePickerIdentityIdentifier),
                    chrome_test_util::ButtonWithAccessibilityLabel(email),
                    grey_enabled(), nil);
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

// Configures the fake Drive service to return a single item on the next list
// request.
void SetNextDriveListSingleItem(NSString* identifier,
                                NSString* name,
                                BOOL is_folder,
                                BOOL can_download) {
  [DriveFilePickerAppInterface beginDriveListResult];
  [DriveFilePickerAppInterface addDriveItemWithIdentifier:identifier
                                                     name:name
                                                 isFolder:is_folder
                                                 mimeType:nil
                                              canDownload:can_download];
  [DriveFilePickerAppInterface endDriveListResult];
}

// Duration long enough for UIKit to present the navigation bar back-button
// history menu.
constexpr NSTimeInterval kBackButtonLongPressDuration = 1.5;

// Vertical offset (in points) from the back button center to the second row
// (root) of a two-entry navigation history menu. Row 0 overlaps the back
// button (`dy ~= 0`) and each standard menu row is ~44pt tall on both iOS 18
// and iOS 26+.
constexpr CGFloat kSecondHistoryMenuRowVerticalOffset = 45.0;

}  // namespace

@interface DriveFilePickerTestCase : ChromeTestCase
@end

@implementation DriveFilePickerTestCase

- (void)setUp {
  [super setUp];
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;

  if ([self isRunningTest:@selector(testMultifileSelection)] ||
      [self isRunningTest:@selector(testFileSelectionSignedOut)] ||
      [self isRunningTest:@selector(testSignedOutNoAccountMetrics)]) {
    config.features_enabled.push_back(kIOSChooseFromDriveSignedOut);
  }

  return config;
}

- (void)tearDownHelper {
  [DriveFilePickerAppInterface hideDriveFilePicker];
  [super tearDownHelper];
}

#pragma mark - Tests

// Tests the presence of the different buttons in the drive file picker.
- (void)testDriveFilePicker {
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  [DriveFilePickerAppInterface startChoosingSingleFileInCurrentWebState];
  [DriveFilePickerAppInterface showDriveFilePicker];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      DriveFilePickerNavigationViewControllerMatcher()];
  [[EarlGrey selectElementWithMatcher:ConfirmButtonMatcher(NO)]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey selectElementWithMatcher:SortButtonMatcher(NO)]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey selectElementWithMatcher:FilterButtonMatcher(NO)]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey
      selectElementWithMatcher:IdentityButtonMatcher(fakeIdentity.userEmail)]
      assertWithMatcher:grey_notNil()];
}

// Tests identity change from the root.
- (void)testIdentityChangeFromTheRoot {
  FakeSystemIdentity* primaryIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:primaryIdentity];

  FakeSystemIdentity* secondaryIdentity = [FakeSystemIdentity fakeIdentity2];
  [SigninEarlGrey addFakeIdentity:secondaryIdentity];

  [DriveFilePickerAppInterface startChoosingSingleFileInCurrentWebState];
  [DriveFilePickerAppInterface showDriveFilePicker];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      DriveFilePickerNavigationViewControllerMatcher()];

  [[EarlGrey
      selectElementWithMatcher:IdentityButtonMatcher(primaryIdentity.userEmail)]
      performAction:grey_tap()];

  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabel(
                     secondaryIdentity.userEmail)] performAction:grey_tap()];

  [[EarlGrey selectElementWithMatcher:IdentityButtonMatcher(
                                          secondaryIdentity.userEmail)]
      assertWithMatcher:grey_notNil()];
}

// Tests identity change when browsing a drive folder.
- (void)testIdentityChangeAfterBrowsing {
  FakeSystemIdentity* primaryIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:primaryIdentity];

  FakeSystemIdentity* secondaryIdentity = [FakeSystemIdentity fakeIdentity2];
  [SigninEarlGrey addFakeIdentity:secondaryIdentity];

  [DriveFilePickerAppInterface startChoosingSingleFileInCurrentWebState];
  [DriveFilePickerAppInterface showDriveFilePicker];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      DriveFilePickerNavigationViewControllerMatcher()];

  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kDriveFilePickerMyDriveItemIdentifier)]
      performAction:grey_tap()];

  [[EarlGrey
      selectElementWithMatcher:IdentityButtonMatcher(primaryIdentity.userEmail)]
      performAction:grey_tap()];

  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabel(
                     secondaryIdentity.userEmail)] performAction:grey_tap()];

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      grey_accessibilityID(
                          kDriveFilePickerRootTitleAccessibilityIdentifier)];
  [[EarlGrey selectElementWithMatcher:IdentityButtonMatcher(
                                          secondaryIdentity.userEmail)]
      assertWithMatcher:grey_notNil()];
}

// Tests the sort button context menu options are present.
- (void)testSortButtonContextMenuItems {
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  [DriveFilePickerAppInterface startChoosingSingleFileInCurrentWebState];
  [DriveFilePickerAppInterface showDriveFilePicker];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      DriveFilePickerNavigationViewControllerMatcher()];

  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kDriveFilePickerMyDriveItemIdentifier)]
      performAction:grey_tap()];

  [[EarlGrey selectElementWithMatcher:SortButtonMatcher(YES)]
      performAction:grey_tap()];

  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_DRIVE_SORT_BY_NAME)]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_DRIVE_SORT_BY_MODIFICATION)]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_DRIVE_SORT_BY_OPENING)]
      assertWithMatcher:grey_notNil()];
}

// Tests the filter button context menu options are present.
- (void)testFilterButtonContextMenuItems {
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  [DriveFilePickerAppInterface startChoosingSingleFileInCurrentWebState];
  [DriveFilePickerAppInterface showDriveFilePicker];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      DriveFilePickerNavigationViewControllerMatcher()];

  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kDriveFilePickerMyDriveItemIdentifier)]
      performAction:grey_tap()];

  [[EarlGrey selectElementWithMatcher:FilterButtonMatcher(YES)]
      performAction:grey_tap()];

  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabel(
                     l10n_util::GetNSString(
                         IDS_IOS_DRIVE_FILE_PICKER_FILTER_MORE_OPTIONS))]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabel(
                     l10n_util::GetNSString(
                         IDS_IOS_DRIVE_FILE_PICKER_FILTER_ARCHIVES))]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ContextMenuItemWithAccessibilityLabel(
              l10n_util::GetNSString(IDS_IOS_DRIVE_FILE_PICKER_FILTER_AUDIO))]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ContextMenuItemWithAccessibilityLabel(
              l10n_util::GetNSString(IDS_IOS_DRIVE_FILE_PICKER_FILTER_VIDEOS))]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ContextMenuItemWithAccessibilityLabel(
              l10n_util::GetNSString(IDS_IOS_DRIVE_FILE_PICKER_FILTER_IMAGES))]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ContextMenuItemWithAccessibilityLabel(
              l10n_util::GetNSString(IDS_IOS_DRIVE_FILE_PICKER_FILTER_PDF))]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabel(
                     l10n_util::GetNSString(
                         IDS_IOS_DRIVE_FILE_PICKER_FILTER_ALL_FILES))]
      assertWithMatcher:grey_notNil()];
}

// Tests that several files can be selected and submitted to the page.
- (void)testMultifileSelection {
  // Initialize the Drive file picker.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];
  [DriveFilePickerAppInterface startChoosingMultipleFilesInCurrentWebState];
  [DriveFilePickerAppInterface showDriveFilePicker];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      DriveFilePickerNavigationViewControllerMatcher()];

  // Prepare a custom list of items with three downloadable files.
  [DriveFilePickerAppInterface beginDriveListResult];
  [DriveFilePickerAppInterface addDriveItemWithIdentifier:@"kTestDriveFile1"
                                                     name:@"File 1"
                                                 isFolder:NO
                                                 mimeType:nil
                                              canDownload:YES];
  [DriveFilePickerAppInterface addDriveItemWithIdentifier:@"kTestDriveFile2"
                                                     name:@"File 2"
                                                 isFolder:NO
                                                 mimeType:nil
                                              canDownload:YES];
  [DriveFilePickerAppInterface addDriveItemWithIdentifier:@"kTestDriveFile3"
                                                     name:@"File 3"
                                                 isFolder:NO
                                                 mimeType:nil
                                              canDownload:YES];
  [DriveFilePickerAppInterface endDriveListResult];

  // Open "My Drive".
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kDriveFilePickerMyDriveItemIdentifier)]
      performAction:grey_tap()];

  // Select all three files.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(@"kTestDriveFile1")]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(@"kTestDriveFile2")]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(@"kTestDriveFile3")]
      performAction:grey_tap()];

  // Check that all three files appear as selected.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(@"kTestDriveFile1")]
      assertWithMatcher:grey_selected()];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(@"kTestDriveFile2")]
      assertWithMatcher:grey_selected()];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(@"kTestDriveFile3")]
      assertWithMatcher:grey_selected()];

  // Tap the "Confirm" button.
  [[EarlGrey selectElementWithMatcher:ConfirmButtonMatcher(/* enabled= */ YES)]
      performAction:grey_tap()];

  // Check that the sign-in status histogram records kSignedIn.
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:
                                static_cast<int>(
                                    FilePickerDriveSignInStatus::kSignedIn)
                         forHistogram:@("IOS.FilePicker.Drive.SignIn.Status")],
      @"Unexpected histogram error for sign in status.");
}

// Tests that a single file can be selected and submitted to the page when not
// signed in.
- (void)testFileSelectionSignedOut {
  // Initialize the Drive file picker.
  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fakeIdentity];

  [DriveFilePickerAppInterface startChoosingMultipleFilesInCurrentWebState];
  [DriveFilePickerAppInterface showDriveFilePicker];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SigninPromo()];
  [[EarlGrey selectElementWithMatcher:SigninPromoPrimaryButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      DriveFilePickerNavigationViewControllerMatcher()];

  // Create a test drive file.
  [DriveFilePickerAppInterface beginDriveListResult];
  [DriveFilePickerAppInterface addDriveItemWithIdentifier:@"kTestDriveFile1"
                                                     name:@"File 1"
                                                 isFolder:NO
                                                 mimeType:nil
                                              canDownload:YES];
  [DriveFilePickerAppInterface endDriveListResult];

  // Open "My Drive".
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kDriveFilePickerMyDriveItemIdentifier)]
      performAction:grey_tap()];

  // Select a file.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(@"kTestDriveFile1")]
      performAction:grey_tap()];

  // Check that the file appears as selected.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(@"kTestDriveFile1")]
      assertWithMatcher:grey_selected()];

  // Tap the "Confirm" button.
  [[EarlGrey selectElementWithMatcher:ConfirmButtonMatcher(/* enabled= */ YES)]
      performAction:grey_tap()];

  // Check that the sign-in status histogram records
  // kSignedOutWithAccountOnDevice.
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:static_cast<int>(
                                          FilePickerDriveSignInStatus::
                                              kSignedOutWithAccountOnDevice)
                         forHistogram:@("IOS.FilePicker.Drive.SignIn.Status")],
      @"Unexpected histogram error for sign in status.");
  // Check that the sign-in result histogram records kSignInSuccess.
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:
                                static_cast<int>(
                                    FilePickerDriveSignInResult::kSignInSuccess)
                         forHistogram:@("IOS.FilePicker.Drive.SignIn.Result")],
      @"Unexpected histogram error for sign in result.");
}

// Tests that the sign-in status histogram records
// kSignedOutWithoutAccountOnDevice when the user is not signed in and no
// accounts are available on the device.
- (void)testSignedOutNoAccountMetrics {
  [DriveFilePickerAppInterface startChoosingMultipleFilesInCurrentWebState];
  [DriveFilePickerAppInterface showDriveFilePicker];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:SigninPromo()];
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:static_cast<int>(
                                          FilePickerDriveSignInStatus::
                                              kSignedOutWithoutAccountOnDevice)
                         forHistogram:@("IOS.FilePicker.Drive.SignIn.Status")],
      @"Unexpected histogram error for sign in status.");
}

// Tests that jumping back to the root via the navigation bar back-button
// history menu tears down intermediate coordinators so folders can still be
// opened from the root.
- (void)testBackButtonLongPressJumpToRootAllowsBrowsingAgain {
  // TODO(crbug.com/599976952): Failing on iOS 18.5 because the back button
  // does not expose accessibility identifier "BackButton" on iOS < 26.
  if (!base::ios::IsRunningOnIOS26OrLater()) {
    EARL_GREY_TEST_DISABLED(@"Disabled on iOS < 26; see crbug.com/599976952.");
  }

  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];
  [DriveFilePickerAppInterface startChoosingSingleFileInCurrentWebState];
  [DriveFilePickerAppInterface showDriveFilePicker];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      DriveFilePickerNavigationViewControllerMatcher()];

  // Drill two levels deep (Root -> "My Drive" -> "Folder 1") so "My Drive" is
  // an already-hidden intermediate view controller when popping back to root.
  SetNextDriveListSingleItem(@"kTestDriveFolder1", @"Folder 1",
                             /*is_folder=*/YES, /*can_download=*/NO);
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kDriveFilePickerMyDriveItemIdentifier)]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_accessibilityID(
                                              @"kTestDriveFolder1")];

  SetNextDriveListSingleItem(@"kTestDriveFile1", @"File 1",
                             /*is_folder=*/NO, /*can_download=*/YES);
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(@"kTestDriveFolder1")]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:grey_accessibilityID(
                                                          @"kTestDriveFile1")];

  XCUIApplication* app = [[XCUIApplication alloc] init];
  XCUIElement* picker =
      app.otherElements[kDriveFilePickerAccessibilityIdentifier];
  // Not scoped to `navigationBars`: UIKit's floating vertical bar (iPhone Duo
  // folded layout, 27.1+ SDK) hosts the back button outside of the navigation
  // bar.
  XCUIElement* backButton = picker.buttons[@"BackButton"];
  if (!backButton.exists && !base::ios::IsRunningOnIOS26OrLater()) {
    // iOS 18 doesn't set the "BackButton" identifier on the back button, which
    // is then the first button of the navigation bar. Later versions
    // (including folded iPhone Duo, where that first button is Confirm) must
    // find it by identifier.
    backButton = picker.navigationBars.buttons.firstMatch;
  }
  GREYAssertTrue(backButton.exists, @"Expected back button.");

  if ([ChromeEarlGrey isDuoFoldedLayout]) {
    // The skip is intentionally after the navigation above (not at the top of
    // the test), so folded Duo still covers drilling into folders and finding
    // the back button outside of the navigation bar.
    // TODO(crbug.com/585252907): Support the history menu drag on iPhone Duo.
    EARL_GREY_TEST_SKIPPED(@"The back button history menu is anchored to the "
                           @"floating vertical bar on iPhone Duo, so the "
                           @"menu row offset below doesn't apply.");
  }

  // Drag straight down from the back button to the second menu row (root).
  // Releasing without dragging activates row 0 ("My Drive") because the menu
  // overlaps the back button, and row labels are empty or generic "Back"
  // because `DriveFilePickerTableViewController` only sets `titleView`.
  XCUICoordinate* backButtonCenter =
      [backButton coordinateWithNormalizedOffset:CGVectorMake(0.5, 0.5)];
  XCUICoordinate* rootMenuItem = [backButtonCenter
      coordinateWithOffset:CGVectorMake(0,
                                        kSecondHistoryMenuRowVerticalOffset)];
  [backButtonCenter pressForDuration:kBackButtonLongPressDuration
                thenDragToCoordinate:rootMenuItem];

  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(kDriveFilePickerMyDriveItemIdentifier)];
  // Wait for the popped subfolder transition and context-menu dismissal
  // animation to finish before tapping "My Drive".
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:grey_accessibilityID(
                                                 @"kTestDriveFile1")];
  [ChromeEarlGreyUI waitForAppToIdle];

  // Confirm root's `_childBrowseCoordinator` was cleared so tapping "My Drive"
  // opens it again instead of being silently ignored.
  SetNextDriveListSingleItem(@"kTestDriveFileAfterJump", @"File After Jump",
                             /*is_folder=*/NO, /*can_download=*/YES);
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kDriveFilePickerMyDriveItemIdentifier)]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_accessibilityID(
                                              @"kTestDriveFileAfterJump")];
}

@end
