// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>

#import "base/functional/bind.h"
#import "base/ios/ios_util.h"
#import "base/test/ios/wait_util.h"
#import "ios/chrome/browser/download/model/download_app_interface.h"
#import "ios/chrome/browser/download/ui/download_egtest_util.h"
#import "ios/chrome/browser/download/ui/download_manager_constants.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/app_launch_configuration.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/testing/embedded_test_server_handlers.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/request_handler_util.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Matcher for the Auto-deletion promo half-sheet title.
id<GREYMatcher> PromoTitleMatcher() {
  return grey_allOf(
      grey_text(l10n_util::GetNSString(IDS_IOS_AUTO_DELETION_IPH_TITLE)),
      grey_sufficientlyVisible(), nil);
}

// Matcher for the primary ("Turn On") button in the Auto-deletion promo.
id<GREYMatcher> PromoPrimaryButton() {
  return grey_allOf(chrome_test_util::ButtonStackPrimaryButton(),
                    grey_interactable(), nil);
}

// Matcher for the secondary ("No thanks") button in the Auto-deletion promo.
id<GREYMatcher> PromoSecondaryButton() {
  return grey_allOf(chrome_test_util::ButtonStackSecondaryButton(),
                    grey_interactable(), nil);
}

// Matcher for the primary ("Delete in 1 Month") action in the Auto-deletion
// enrollment action sheet.
id<GREYMatcher> ActionSheetPrimaryButton() {
  return chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
      IDS_IOS_AUTO_DELETION_ACTION_SHEET_PRIMARY_ACTION);
}

// Dismisses the Auto-deletion enrollment action sheet without enrolling.
void DismissActionSheet() {
  if ([ChromeEarlGrey isIPadIdiom] || base::ios::IsRunningOnIOS26OrLater()) {
    // On iPad and iOS 26+, action sheets anchored to a source view/rect are
    // presented as popovers without a Cancel button.
    [[EarlGrey
        selectElementWithMatcher:grey_allOf(grey_accessibilityID(
                                                @"PopoverDismissRegion"),
                                            grey_kindOfClassName(
                                                @"_UIPopoverDimmingView"),
                                            nil)]
        performAction:grey_tapAtPoint(CGPointMake(0, 0))];
  } else {
    [[EarlGrey selectElementWithMatcher:
                   chrome_test_util::ActionSheetItemWithAccessibilityLabelId(
                       IDS_IOS_AUTO_DELETION_ACTION_SHEET_CANCEL_ACTION)]
        performAction:grey_tap()];
  }
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:ActionSheetPrimaryButton()];
}

// Closes the Download Manager banner so the underlying `DownloadTask` is
// destroyed and `AutoDeletionService` resets its active slot.
void CloseDownloadBanner() {
  id<GREYMatcher> closeButton =
      grey_accessibilityID(kDownloadManagerCloseButtonAccessibilityIdentifier);
  [[EarlGrey selectElementWithMatcher:closeButton] performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:closeButton];
}

// Waits until `prefs::kDownloadAutoDeletionScheduledFiles` contains
// `expected_count` entries.
[[nodiscard]] bool WaitForScheduledFileCount(int expected_count) {
  return base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForDownloadTimeout, ^{
        return [DownloadAppInterface scheduledAutoDeletionFileCount] ==
               expected_count;
      });
}

}  // namespace

// Integration tests for Download Auto-deletion promo and enrollment flows.
// Tests run in Incognito so that promo eligibility is deterministic and local
// downloads start directly from the Download Manager banner without presenting
// the Save to Drive account picker (whose dismissal in SaveToDriveMediator
// currently starts after DownloadManagerTabHelper::StartDownload()).
@interface AutoDeletionEGTest : ChromeTestCase
@end

@implementation AutoDeletionEGTest

- (void)setUp {
  [super setUp];
  self.testServer->RegisterRequestHandler(
      base::BindRepeating(&net::test_server::HandlePrefixedRequest, "/",
                          base::BindRepeating(&download::GetResponse)));
  self.testServer->RegisterRequestHandler(base::BindRepeating(
      &net::test_server::HandlePrefixedRequest, "/download-example",
      base::BindRepeating(&testing::HandleDownload)));
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");

  [self resetAutoDeletionPrefs];
}

- (void)tearDownHelper {
  [self resetAutoDeletionPrefs];
  [super tearDownHelper];
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration configuration;
  configuration.features_enabled.push_back(kDownloadAutoDeletionFeatureEnabled);
  // Matches DownloadManagerTestCase (crbug.com/502586050).
  configuration.features_disabled.push_back(kChromeNextIa);
  return configuration;
}

#pragma mark - Helpers

// Resets all local state prefs used by Download Auto-deletion.
- (void)resetAutoDeletionPrefs {
  [ChromeEarlGrey
      resetDataForLocalStatePref:prefs::kDownloadAutoDeletionEnabled];
  [ChromeEarlGrey
      resetDataForLocalStatePref:prefs::kDownloadAutoDeletionIPHShown];
  [ChromeEarlGrey
      resetDataForLocalStatePref:prefs::kDownloadAutoDeletionScheduledFiles];
}

// Taps the download link on the already-loaded test page and starts a local
// download from the Download Manager banner.
- (void)startDownloadFromLoadedPage {
  [ChromeEarlGrey tapWebStateElementWithID:@"download"];
  GREYAssert(download::WaitForDownloadButton(/*loading=*/true),
             @"Download button did not show up.");
  download::StartLocalDownload();
}

// Opens a new Incognito tab, loads the download test page, and starts a local
// download.
- (void)loadAndStartDownloadInIncognito {
  [ChromeEarlGrey openNewIncognitoTab];
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Download"];
  [self startDownloadFromLoadedPage];
}

#pragma mark - Tests

// Tests that declining the Auto-deletion promo in Incognito records that the
// promo was shown, leaves the feature disabled, completes the download, and
// does not schedule the file for deletion.
- (void)testDeclinePromoInIncognitoDoesNotEnableAutoDeletion {
  [self loadAndStartDownloadInIncognito];

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:PromoTitleMatcher()];
  GREYAssertTrue(
      [ChromeEarlGrey
          localStateBooleanPref:prefs::kDownloadAutoDeletionIPHShown],
      @"Auto-deletion promo shown pref should be set.");

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:PromoSecondaryButton()];
  [[EarlGrey selectElementWithMatcher:PromoSecondaryButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:PromoTitleMatcher()];

  GREYAssertFalse(
      [ChromeEarlGrey
          localStateBooleanPref:prefs::kDownloadAutoDeletionEnabled],
      @"Declining the promo should keep auto-deletion disabled.");
  [[EarlGrey selectElementWithMatcher:ActionSheetPrimaryButton()]
      assertWithMatcher:grey_nil()];

  GREYAssert(download::WaitForOpenInButton(),
             @"Open in... button did not show up.");
  GREYAssertEqual(
      0, [DownloadAppInterface scheduledAutoDeletionFileCount],
      @"Declining the promo should not schedule the downloaded file.");
}

// Tests that the Auto-deletion promo is not shown again when the feature is
// disabled and the promo has already been shown.
- (void)testPromoNotShownWhenAlreadyShown {
  [ChromeEarlGrey setBoolValue:YES
             forLocalStatePref:prefs::kDownloadAutoDeletionIPHShown];
  [self loadAndStartDownloadInIncognito];

  GREYAssert(download::WaitForOpenInButton(),
             @"Open in... button did not show up.");
  [[EarlGrey selectElementWithMatcher:PromoTitleMatcher()]
      assertWithMatcher:grey_nil()];
  [[EarlGrey selectElementWithMatcher:ActionSheetPrimaryButton()]
      assertWithMatcher:grey_nil()];
  GREYAssertFalse(
      [ChromeEarlGrey
          localStateBooleanPref:prefs::kDownloadAutoDeletionEnabled],
      @"Auto-deletion should remain disabled.");
  GREYAssertEqual(0, [DownloadAppInterface scheduledAutoDeletionFileCount],
                  @"No file should be scheduled when auto-deletion is off.");
}

// Tests that accepting the Auto-deletion promo in Incognito enables the feature
// pref, dismisses the promo, and presents the enrollment action sheet.
- (void)testAcceptPromoInIncognitoEnablesAndPresentsActionSheet {
  [self loadAndStartDownloadInIncognito];

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:PromoTitleMatcher()];
  GREYAssertTrue(
      [ChromeEarlGrey
          localStateBooleanPref:prefs::kDownloadAutoDeletionIPHShown],
      @"Auto-deletion promo shown pref should be set.");

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:PromoPrimaryButton()];
  [[EarlGrey selectElementWithMatcher:PromoPrimaryButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:PromoTitleMatcher()];

  GREYAssertTrue([ChromeEarlGrey
                     localStateBooleanPref:prefs::kDownloadAutoDeletionEnabled],
                 @"Accepting the promo should enable auto-deletion.");
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:ActionSheetPrimaryButton()];

  // Dismiss rather than confirm here: DownloadManagerTabHelper skips
  // SetDownloadTask() when the task is created while the pref is disabled, so
  // enrolling the promo-triggering download requires registering the task on
  // promo acceptance (crbug.com/513018954).
  DismissActionSheet();

  GREYAssert(download::WaitForOpenInButton(),
             @"Open in... button did not show up.");
  GREYAssertEqual(
      0, [DownloadAppInterface scheduledAutoDeletionFileCount],
      @"Dismissing the action sheet should not schedule the downloaded file.");
}

// Tests that confirming the Auto-deletion action sheet when the feature is
// enabled completes the download and schedules the file for deletion.
- (void)testEnrollDownloadViaActionSheetSchedulesFile {
  [ChromeEarlGrey setBoolValue:YES
             forLocalStatePref:prefs::kDownloadAutoDeletionEnabled];
  [self loadAndStartDownloadInIncognito];

  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:ActionSheetPrimaryButton()];
  [[EarlGrey selectElementWithMatcher:ActionSheetPrimaryButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:ActionSheetPrimaryButton()];

  GREYAssert(download::WaitForOpenInButton(),
             @"Open in... button did not show up.");
  GREYAssertTrue(WaitForScheduledFileCount(1),
                 @"Downloaded file was not scheduled for auto-deletion.");
}

// Tests that dismissing the Auto-deletion action sheet when the feature is
// enabled completes the download without scheduling the file for deletion.
- (void)testCancelActionSheetDoesNotScheduleFile {
  [ChromeEarlGrey setBoolValue:YES
             forLocalStatePref:prefs::kDownloadAutoDeletionEnabled];
  [self loadAndStartDownloadInIncognito];

  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:ActionSheetPrimaryButton()];
  DismissActionSheet();

  GREYAssert(download::WaitForOpenInButton(),
             @"Open in... button did not show up.");
  GREYAssertEqual(
      0, [DownloadAppInterface scheduledAutoDeletionFileCount],
      @"Cancelled download should not be scheduled for auto-deletion.");
}

// Tests that two sequential downloads are both scheduled for auto-deletion when
// the first download banner is closed before starting the second download.
- (void)testSequentialDownloadsAfterClosingBannerBothSchedule {
  [ChromeEarlGrey setBoolValue:YES
             forLocalStatePref:prefs::kDownloadAutoDeletionEnabled];
  [self loadAndStartDownloadInIncognito];

  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:ActionSheetPrimaryButton()];
  [[EarlGrey selectElementWithMatcher:ActionSheetPrimaryButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:ActionSheetPrimaryButton()];
  GREYAssert(download::WaitForOpenInButton(),
             @"Open in... button did not show up for first download.");
  GREYAssertTrue(WaitForScheduledFileCount(1),
                 @"First download was not scheduled for auto-deletion.");

  CloseDownloadBanner();

  [self startDownloadFromLoadedPage];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:ActionSheetPrimaryButton()];
  [[EarlGrey selectElementWithMatcher:ActionSheetPrimaryButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:ActionSheetPrimaryButton()];
  GREYAssert(download::WaitForOpenInButton(),
             @"Open in... button did not show up for second download.");
  GREYAssertTrue(WaitForScheduledFileCount(2),
                 @"Second download was not scheduled for auto-deletion.");
}

@end
