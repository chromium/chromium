// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Photos/Photos.h>

#import "base/ios/block_types.h"
#import "base/ios/ios_util.h"
#import "base/path_service.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_constants.h"
#import "ios/chrome/browser/file_upload_panel/ui/constants.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/buildflags.h"
#import "ios/chrome/test/earl_grey/chrome_actions.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/web/public/test/element_selector.h"
#import "net/test/embedded_test_server/embedded_test_server.h"

namespace {

// Identifier of the file input element.
constexpr char kFileInputElementID[] = "fileInput";

#if BUILDFLAG(IOS_CHROME_ENABLE_PROFILE_ALTERING_TESTS)
// Timeout for adding or removing media in the photo library, including
// accepting the system permission dialog if shown.
constexpr base::TimeDelta kPhotoLibraryChangesTimeout = base::Seconds(30);
#endif

// Returns an HTML page with a file input element.
std::string GetTestPageHtml(const std::string& input_element_attributes,
                            const std::string& page_title) {
  std::string h1_html =
      page_title.empty()
          ? ""
          : base::StringPrintf("<h1>%s</h1>", page_title.c_str());

  return base::StringPrintf(R"(
<html>
  <body>
    %s
    <input type="file" id="fileInput" %s>
  </body>
</html>
      )",
                            h1_html.c_str(), input_element_attributes.c_str());
}

// Returns a test page response with a file upload element.
std::unique_ptr<net::test_server::HttpResponse> TestPageResponse(
    const net::test_server::HttpRequest& request) {
  std::string page_content;
  if (request.relative_url == "/capture_user") {
    page_content =
        GetTestPageHtml("capture=\"user\"", "File input with capture");
  } else if (request.relative_url == "/accept_image") {
    page_content = GetTestPageHtml("accept=\"image/*\"", "");
  } else if (request.relative_url == "/accept_video") {
    page_content = GetTestPageHtml("accept=\"video/*\"", "");
  } else if (request.relative_url == "/directory") {
    page_content = GetTestPageHtml("webkitdirectory", "");
  } else {
    page_content = GetTestPageHtml("multiple", "File input");
  }

  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_code(net::HTTP_OK);
  http_response->set_content(page_content);
  return std::move(http_response);
}

}  // namespace

// Test case for the file upload panel UI.
@interface FileUploadPanelTestCase : ChromeTestCase

// Waits for the file input element to be present in the web view and taps it.
- (void)tapInputElement;

// Loads a test URL with the given `path`, waits for `text` to be visible in
// the web view, and then taps the file input element.
- (void)loadURLAndTapInputWithPath:(const std::string&)path
                       waitForText:(const std::string&)text;

// Dismisses the file upload panel context menu and waits for it to disappear.
- (void)dismissContextMenu;

// Waits for the SubmittedFileCount histogram to be recorded with the given
// `expectedCount`.
- (void)waitForSubmittedFileCount:(int)expectedCount;

// Returns the "Add" or "Done" button in `app`.
- (XCUIElement*)addOrDoneButtonInApp:(XCUIElement*)app;

@end

@implementation FileUploadPanelTestCase {
  BOOL _isCameraAvailable;
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  if ([self isRunningTest:@selector(testDriveInContextMenuWhenSignedOut)] ||
      [self isRunningTest:@selector(
                              testDriveNotInContextMenuWhenSigninDisabled)]) {
    config.features_enabled.push_back(kIOSChooseFromDriveSignedOut);
  } else if ([self isRunningTest:@selector(testFileUploadPanel)]) {
    config.features_disabled.push_back(kIOSChooseFromDriveSignedOut);
  }
  return config;
}

- (void)setUp {
  [super setUp];
  self.testServer->RegisterRequestHandler(
      base::BindRepeating(&TestPageResponse));
  GREYAssertTrue(self.testServer->Start(), @"Server did not start.");
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);
  _isCameraAvailable = [UIImagePickerController
      isSourceTypeAvailable:UIImagePickerControllerSourceTypeCamera];
  if (!_isCameraAvailable) {
    [self checkAndAcceptSystemDialog];
    _isCameraAvailable = [UIImagePickerController
        isSourceTypeAvailable:UIImagePickerControllerSourceTypeCamera];
  }
}

- (void)tearDownHelper {
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface releaseHistogramTester]);
  [super tearDownHelper];
}

- (void)checkAndAcceptSystemDialog {
  // Allow system permission if shown on Springboard without using eDO calls.
  XCUIApplication* springboardApp = [[XCUIApplication alloc]
      initWithBundleIdentifier:@"com.apple.springboard"];
  XCUIElement* alert = [[springboardApp
      descendantsMatchingType:XCUIElementTypeAlert] firstMatch];
  if ([alert waitForExistenceWithTimeout:1]) {
    // `'Allow'` and `'Allow Full Access'` accept photo library/camera
    // permission prompts; `'Delete'` confirms the system deletion prompt shown
    // by `[PHAssetChangeRequest deleteAssets:]` during teardown.
    NSPredicate* acceptPredicate = [NSPredicate
        predicateWithFormat:
            @"label == 'Allow' || label == 'Allow Full Access' || label == "
            @"'Delete'"];
    XCUIElement* allowButton =
        [[alert.buttons matchingPredicate:acceptPredicate] firstMatch];
    if (![allowButton exists]) {
      allowButton = [alert.buttons elementBoundByIndex:1];
    }
    if ([allowButton exists]) {
      [allowButton tap];
    }
  }
}

- (void)tapInputElement {
  ElementSelector* selector =
      [ElementSelector selectorWithElementID:kFileInputElementID];
  [ChromeEarlGrey waitForWebStateContainingElement:selector];
  NSError* tapError = nil;
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElement(selector)
              error:&tapError];
  if (tapError) {
    // If `WKContentView` or WebKit's `GPUProcess` was idle when the synthetic
    // tap arrived, the first tap only makes `WKContentView` first responder
    // without dispatching a DOM click event (`TapWebElement` fails element
    // verification without opening the file upload panel). Retry the tap once.
    [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
        performAction:chrome_test_util::TapWebElement(selector)];
  }
}

- (void)loadURLAndTapInputWithPath:(const std::string&)path
                       waitForText:(const std::string&)text {
  GURL url = path.empty() ? self.testServer->base_url()
                          : self.testServer->GetURL(path);
  [ChromeEarlGrey loadURL:url];
  [ChromeEarlGrey waitForWebStateContainingText:text];
  [self tapInputElement];
}

// Taps on `element` using coordinates to bypass "isHittable" check.
- (void)forceTap:(XCUIElement*)element {
  GREYAssertNotNil(element, @"Element cannot be nil.\n%@", element);
  XCUICoordinate* coordinate =
      [element coordinateWithNormalizedOffset:CGVectorMake(0.5, 0.5)];
  [coordinate tap];
}

- (void)dismissContextMenu {
  GREYAssertTrue([ChromeEarlGreyUI dismissContextMenuIfPresent],
                 @"Failed to dismiss file upload panel.");
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:
                      grey_kindOfClassName(@"_UIContextMenuContainerView")];
  // `waitForUIElementToDisappearWithMatcher:` polls without waiting for UIKit
  // animations to finish. Wait for idle so UIKit's dismissal completion block
  // records `IOS.FileUploadPanel.SubmittedFileCount` before asserting metrics.
  [ChromeEarlGreyUI waitForAppToIdle];
}

// Waits for the SubmittedFileCount histogram to be recorded with the given
// `expectedCount`.
- (void)waitForSubmittedFileCount:(int)expectedCount {
  __block NSError* error = nil;
  BOOL success = base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, ^{
        error = [MetricsAppInterface
             expectCount:1
               forBucket:expectedCount
            forHistogram:@"IOS.FileUploadPanel.SubmittedFileCount"];
        return error == nil;
      });
  GREYAssertTrue(
      success,
      @"Histogram IOS.FileUploadPanel.SubmittedFileCount not recorded "
      @"correctly with count %d: %@",
      expectedCount, error);
}

// Returns the "Add" or "Done" button in `app`.
- (XCUIElement*)addOrDoneButtonInApp:(XCUIElement*)app {
  NSPredicate* addOrDonePredicate =
      [NSPredicate predicateWithFormat:@"label == 'Add' || label == 'Done'"];
  return [[app.buttons matchingPredicate:addOrDonePredicate] firstMatch];
}

#if BUILDFLAG(IOS_CHROME_ENABLE_PROFILE_ALTERING_TESTS)

// Ensures that the test runner has read-write authorization for the shared
// photo library, accepting the system permission dialog on SpringBoard if
// needed.
- (void)ensurePhotoLibraryReadWriteAuthorization {
  __block PHAuthorizationStatus status =
      [PHPhotoLibrary authorizationStatusForAccessLevel:PHAccessLevelReadWrite];
  if (status != PHAuthorizationStatusNotDetermined) {
    GREYAssertEqual(status, PHAuthorizationStatusAuthorized,
                    @"Expected read-write photo library authorization.");
    return;
  }
  __block BOOL authCompleted = NO;
  [PHPhotoLibrary
      requestAuthorizationForAccessLevel:PHAccessLevelReadWrite
                                 handler:^(PHAuthorizationStatus newStatus) {
                                   // `requestAuthorizationForAccessLevel:`
                                   // invokes `handler` on an arbitrary
                                   // background queue; hop to the main queue
                                   // where `WaitUntilConditionOrTimeout` polls
                                   // `authCompleted`.
                                   dispatch_async(dispatch_get_main_queue(), ^{
                                     status = newStatus;
                                     authCompleted = YES;
                                   });
                                 }];
  BOOL waitSucceeded = base::test::ios::WaitUntilConditionOrTimeout(
      kPhotoLibraryChangesTimeout, ^{
        if (authCompleted) {
          return YES;
        }
        [self checkAndAcceptSystemDialog];
        return authCompleted;
      });
  GREYAssertTrue(waitSucceeded,
                 @"Timed out waiting for photo library authorization.");
  GREYAssertEqual(status, PHAuthorizationStatusAuthorized,
                  @"Expected read-write photo library authorization.");
}

// Performs `changes` on the shared photo library, accepting system dialogs on
// SpringBoard when `shouldCheckSystemDialog` is YES, and asserts that the
// operation succeeds.
- (void)performPhotoLibraryChanges:(ProceduralBlock)changes
           shouldCheckSystemDialog:(BOOL)shouldCheckSystemDialog {
  [self ensurePhotoLibraryReadWriteAuthorization];
  __block BOOL changesCompleted = NO;
  __block BOOL changesSucceeded = NO;
  __block NSError* error = nil;
  [[PHPhotoLibrary sharedPhotoLibrary]
         performChanges:changes
      completionHandler:^(BOOL success, NSError* errorOut) {
        // `performChanges:completionHandler:` invokes its completion handler
        // on an arbitrary background queue; hop to the main queue where
        // `WaitUntilConditionOrTimeout` polls `changesCompleted`.
        dispatch_async(dispatch_get_main_queue(), ^{
          changesSucceeded = success;
          error = errorOut;
          changesCompleted = YES;
        });
      }];

  // Wait for the alert to appear and accept it, or for the changes to complete.
  BOOL waitSucceeded = base::test::ios::WaitUntilConditionOrTimeout(
      kPhotoLibraryChangesTimeout, ^{
        if (changesCompleted) {
          return YES;
        }
        if (shouldCheckSystemDialog) {
          [self checkAndAcceptSystemDialog];
        }
        return changesCompleted;
      });

  GREYAssertTrue(waitSucceeded, @"Timed out performing photo library changes.");
  chrome_test_util::GREYAssertErrorNil(error);
  GREYAssertTrue(changesSucceeded, @"Failed to perform photo library changes.");
}

// Adds a video to the photo library and registers a teardown block to remove
// it when the test ends.
- (void)addVideoToPhotoLibrary {
  base::FilePath videoPath;
  base::PathService::Get(base::DIR_ASSETS, &videoPath);
  videoPath = videoPath.AppendASCII(
      "ios/testing/data/http_server_files/video_sample.mov");

  NSURL* videoURL =
      [NSURL fileURLWithPath:base::SysUTF8ToNSString(videoPath.value())];

  __block NSString* createdIdentifier = nil;
  [self
      performPhotoLibraryChanges:^{
        PHAssetChangeRequest* request = [PHAssetChangeRequest
            creationRequestForAssetFromVideoAtFileURL:videoURL];
        request.creationDate = [NSDate date];
        createdIdentifier =
            [request.placeholderForCreatedAsset.localIdentifier copy];
      }
         shouldCheckSystemDialog:NO];
  if (createdIdentifier) {
    NSArray<NSString*>* identifiersToDelete = @[ createdIdentifier ];
    __weak __typeof(self) weakSelf = self;
    [self addTeardownBlock:^{
      [weakSelf removeAssetsFromPhotoLibrary:identifiersToDelete];
    }];
  }
  GREYAssertNotNil(createdIdentifier, @"Failed to get created video ID.");
}

// Adds `count` images to the photo library and registers a teardown block to
// remove them when the test ends.
- (void)addImagesToPhotoLibrary:(int)count {
  base::FilePath imagePath;
  base::PathService::Get(base::DIR_ASSETS, &imagePath);
  imagePath = imagePath.AppendASCII(
      "ios/testing/data/http_server_files/chromium_logo.png");

  NSURL* imageURL =
      [NSURL fileURLWithPath:base::SysUTF8ToNSString(imagePath.value())];

  NSMutableArray<NSString*>* createdIdentifiers = [NSMutableArray array];
  [self
      performPhotoLibraryChanges:^{
        [createdIdentifiers removeAllObjects];
        for (int i = 0; i < count; ++i) {
          PHAssetChangeRequest* request = [PHAssetChangeRequest
              creationRequestForAssetFromImageAtFileURL:imageURL];
          request.creationDate = [NSDate date];
          NSString* identifier =
              request.placeholderForCreatedAsset.localIdentifier;
          if (identifier) {
            [createdIdentifiers addObject:identifier];
          }
        }
      }
         shouldCheckSystemDialog:NO];
  NSArray<NSString*>* identifiersToDelete = [createdIdentifiers copy];
  __weak __typeof(self) weakSelf = self;
  [self addTeardownBlock:^{
    [weakSelf removeAssetsFromPhotoLibrary:identifiersToDelete];
  }];
  GREYAssertEqual(createdIdentifiers.count, static_cast<NSUInteger>(count),
                  @"Failed to get all created image IDs.");
}

// Removes the assets with `identifiers` from the photo library.
- (void)removeAssetsFromPhotoLibrary:(NSArray<NSString*>*)identifiers {
  if (identifiers.count == 0) {
    return;
  }
  [self ensurePhotoLibraryReadWriteAuthorization];
  PHFetchResult<PHAsset*>* assets =
      [PHAsset fetchAssetsWithLocalIdentifiers:identifiers options:nil];
  GREYAssertEqual(assets.count, identifiers.count,
                  @"Expected to find all added assets to delete.");
  [self
      performPhotoLibraryChanges:^{
        [PHAssetChangeRequest deleteAssets:assets];
      }
         shouldCheckSystemDialog:YES];
}

#endif

// Tests that the file upload panel context menu appears and contains expected
// elements when a file input element is tapped.
- (void)testFileUploadPanel {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }
  [self loadURLAndTapInputWithPath:"" waitForText:"File input"];

  // Test entry point and context menu variant histograms.
  NSError* error = nil;
  error = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FileUploadPanelEntryPointVariant::kContextMenu)
      forHistogram:@"IOS.FileUploadPanel.EntryPointVariant"];
  chrome_test_util::GREYAssertErrorNil(error);

  const auto expectedContextMenuVariant =
      _isCameraAvailable
          ? FileUploadPanelContextMenuVariant::
                kPhotoPickerAndCameraAndFilePicker
          : FileUploadPanelContextMenuVariant::kPhotoPickerAndFilePicker;

  // Test that the file upload panel context menu is the first UI presented for
  // the file upload panel.
  error = [MetricsAppInterface
      expectTotalCount:1
          forHistogram:@"IOS.FileUploadPanel.ContextMenuVariant"];
  chrome_test_util::GREYAssertErrorNil(error);
  error = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(expectedContextMenuVariant)
      forHistogram:@"IOS.FileUploadPanel.ContextMenuVariant"];
  chrome_test_util::GREYAssertErrorNil(error);

  // Test camera action variant histogram.
  error = [MetricsAppInterface
       expectCount:_isCameraAvailable ? 1 : 0
         forBucket:static_cast<int>(
                       FileUploadPanelCameraActionVariant::kPhotoAndVideo)
      forHistogram:@"IOS.FileUploadPanel.CameraActionVariant"];
  chrome_test_util::GREYAssertErrorNil(error);

  // Test that expected elements are present.
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                          IDS_IOS_FILE_UPLOAD_PANEL_CHOOSE_FILES_ACTION_LABEL)];
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:
          chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
              IDS_IOS_FILE_UPLOAD_PANEL_PHOTO_LIBRARY_ACTION_LABEL)];
  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
              IDS_IOS_FILE_UPLOAD_PANEL_TAKE_PHOTO_OR_VIDEO_ACTION_LABEL)]
      assertWithMatcher:_isCameraAvailable ? grey_sufficientlyVisible()
                                           : grey_nil()];
}

// Tests that the file upload panel can be dismissed and shown again.
- (void)testDismissAndReshowPanel {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }
  [self loadURLAndTapInputWithPath:"" waitForText:"File input"];
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                          IDS_IOS_FILE_UPLOAD_PANEL_CHOOSE_FILES_ACTION_LABEL)];

  // Dismiss the panel.
  [self dismissContextMenu];

  NSError* error = nil;
  error = [MetricsAppInterface
       expectCount:1
         forBucket:0
      forHistogram:@"IOS.FileUploadPanel.SubmittedFileCount"];
  chrome_test_util::GREYAssertErrorNil(error);
  error = [MetricsAppInterface
      expectTotalCount:1
          forHistogram:@"IOS.FileUploadPanel.ContextMenuVariant"];
  chrome_test_util::GREYAssertErrorNil(error);

  // Tap the file input again to show the panel.
  [self tapInputElement];
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                          IDS_IOS_FILE_UPLOAD_PANEL_CHOOSE_FILES_ACTION_LABEL)];

  // Dismiss the panel.
  [self dismissContextMenu];

  // Check that the metric was recorded twice.
  error = [MetricsAppInterface
      expectTotalCount:2
          forHistogram:@"IOS.FileUploadPanel.ContextMenuVariant"];
  chrome_test_util::GREYAssertErrorNil(error);
  error = [MetricsAppInterface
       expectCount:2
         forBucket:0
      forHistogram:@"IOS.FileUploadPanel.SubmittedFileCount"];
  chrome_test_util::GREYAssertErrorNil(error);
}

// Tests that the camera is presented directly when the capture attribute is
// set.
- (void)testDirectCameraPresentation {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }
  if (!_isCameraAvailable) {
    EARL_GREY_TEST_SKIPPED(@"Camera not available on device, skipping.");
  }

  [self loadURLAndTapInputWithPath:"/capture_user"
                       waitForText:"File input with capture"];

  // Verify camera is shown by waiting for the camera view controller container.
  id<GREYMatcher> matcher =
      grey_kindOfClassName(@"CAMCameraViewControllerContainerView");
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:matcher];
  [self checkAndAcceptSystemDialog];

  // Verify that the context menu is not shown.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_FILE_UPLOAD_PANEL_CHOOSE_FILE_ACTION_LABEL)]
      assertWithMatcher:grey_nil()];

  // Test entry point histogram.
  NSError* error = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(FileUploadPanelEntryPointVariant::kCamera)
      forHistogram:@"IOS.FileUploadPanel.EntryPointVariant"];
  chrome_test_util::GREYAssertErrorNil(error);
}

// Tests that the camera action label is "Take Photo" when only images are
// accepted.
- (void)testCameraActionLabelTakePhoto {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }
  if (!_isCameraAvailable) {
    EARL_GREY_TEST_SKIPPED(@"Camera not available on device, skipping.");
  }

  [self loadURLAndTapInputWithPath:"/accept_image" waitForText:""];

  // Verify the label.
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                          IDS_IOS_FILE_UPLOAD_PANEL_TAKE_PHOTO_ACTION_LABEL)];
  // And verify the other labels are not present.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_FILE_UPLOAD_PANEL_TAKE_VIDEO_ACTION_LABEL)]
      assertWithMatcher:grey_nil()];
  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
              IDS_IOS_FILE_UPLOAD_PANEL_TAKE_PHOTO_OR_VIDEO_ACTION_LABEL)]
      assertWithMatcher:grey_nil()];

  // Test camera action variant histogram.
  NSError* error = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(FileUploadPanelCameraActionVariant::kPhoto)
      forHistogram:@"IOS.FileUploadPanel.CameraActionVariant"];
  chrome_test_util::GREYAssertErrorNil(error);
}

// Tests that the camera action label is "Take Video" when only videos are
// accepted.
- (void)testCameraActionLabelTakeVideo {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }
  if (!_isCameraAvailable) {
    EARL_GREY_TEST_SKIPPED(@"Camera not available on device, skipping.");
  }

  [self loadURLAndTapInputWithPath:"/accept_video" waitForText:""];

  // Verify the label.
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                          IDS_IOS_FILE_UPLOAD_PANEL_TAKE_VIDEO_ACTION_LABEL)];
  // And verify the other labels are not present.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_FILE_UPLOAD_PANEL_TAKE_PHOTO_ACTION_LABEL)]
      assertWithMatcher:grey_nil()];
  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
              IDS_IOS_FILE_UPLOAD_PANEL_TAKE_PHOTO_OR_VIDEO_ACTION_LABEL)]
      assertWithMatcher:grey_nil()];

  // Test camera action variant histogram.
  NSError* error = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(FileUploadPanelCameraActionVariant::kVideo)
      forHistogram:@"IOS.FileUploadPanel.CameraActionVariant"];
  chrome_test_util::GREYAssertErrorNil(error);
}

// Tests that the file picker is presented directly when the directory attribute
// is set.
- (void)testEntryPointFilePicker {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }

  [self loadURLAndTapInputWithPath:"/directory" waitForText:""];

  // Verify the out-of-process file picker launches.
  XCUIApplication* serviceApp = [[XCUIApplication alloc]
      initWithBundleIdentifier:@"com.apple.DocumentManagerUICore.Service"];
  GREYAssertTrue([serviceApp waitForState:XCUIApplicationStateRunningForeground
                                  timeout:30],
                 @"File picker did not launch");

  // Test entry point histogram.
  NSError* error = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FileUploadPanelEntryPointVariant::kFilePicker)
      forHistogram:@"IOS.FileUploadPanel.EntryPointVariant"];
  chrome_test_util::GREYAssertErrorNil(error);
}

// Tests that tapping the "Choose File" action logs the correct metric.
- (void)testContextMenuActionFilePicker {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }
  [self loadURLAndTapInputWithPath:"" waitForText:"File input"];

  // Tap the "Choose File" action.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_FILE_UPLOAD_PANEL_CHOOSE_FILES_ACTION_LABEL)]
      performAction:grey_tap()];

  // Test context menu action variant histogram.
  NSError* error = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FileUploadPanelContextMenuActionVariant::kFilePicker)
      forHistogram:@"IOS.FileUploadPanel.ContextMenuActionVariant"];
  chrome_test_util::GREYAssertErrorNil(error);
}

// Tests that tapping the "Photo Library" action logs the correct metric.
- (void)testContextMenuActionPhotoPicker {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }
  [self loadURLAndTapInputWithPath:"" waitForText:"File input"];

  // Tap the "Photo Library" action.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_FILE_UPLOAD_PANEL_PHOTO_LIBRARY_ACTION_LABEL)]
      performAction:grey_tap()];

  // Test context menu action variant histogram.
  NSError* error = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FileUploadPanelContextMenuActionVariant::kPhotoPicker)
      forHistogram:@"IOS.FileUploadPanel.ContextMenuActionVariant"];
  chrome_test_util::GREYAssertErrorNil(error);
}

// Tests that tapping "Google Drive" in the file upload context menu presents
// the Drive file picker.
- (void)testDriveFilePickerFromContextMenu {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }

  FakeSystemIdentity* fakeIdentity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey signinWithFakeIdentity:fakeIdentity];

  [self loadURLAndTapInputWithPath:"" waitForText:"File input"];

  // Verify "Google Drive" action is present.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_CHOOSE_FROM_DRIVE_ACTION_NAME)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Tap "Google Drive".
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_CHOOSE_FROM_DRIVE_ACTION_NAME)]
      performAction:grey_tap()];

  // Verify Drive File Picker is presented.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(kDriveFilePickerAccessibilityIdentifier)];
}

// Tests that "Google Drive" is present in the file upload context menu.
- (void)testDriveInContextMenuWhenSignedOut {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }

  [self loadURLAndTapInputWithPath:"" waitForText:"File input"];

  // Verify "Google Drive" action is present.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_CHOOSE_FROM_DRIVE_ACTION_NAME)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that "Google Drive" is not present in the file upload context menu when
// sign-in is disabled, even with `kIOSChooseFromDriveSignedOut` enabled.
- (void)testDriveNotInContextMenuWhenSigninDisabled {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }

  [ChromeEarlGrey setBoolValue:NO
             forLocalStatePref:prefs::kSigninAllowedOnDevice];
  [self addTeardownBlock:^{
    [ChromeEarlGrey resetDataForLocalStatePref:prefs::kSigninAllowedOnDevice];
  }];

  [self loadURLAndTapInputWithPath:"" waitForText:"File input"];

  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                          IDS_IOS_FILE_UPLOAD_PANEL_CHOOSE_FILES_ACTION_LABEL)];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_CHOOSE_FROM_DRIVE_ACTION_NAME)]
      assertWithMatcher:grey_nil()];
}

// Tests that tapping the camera action logs the correct metric.
- (void)testContextMenuActionCamera {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }
  if (!_isCameraAvailable) {
    EARL_GREY_TEST_SKIPPED(@"Camera not available on device, skipping.");
  }

  [self loadURLAndTapInputWithPath:"" waitForText:"File input"];

  // Tap the camera action.
  [[EarlGrey
      selectElementWithMatcher:
          chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
              IDS_IOS_FILE_UPLOAD_PANEL_TAKE_PHOTO_OR_VIDEO_ACTION_LABEL)]
      performAction:grey_tap()];

  // Test context menu action variant histogram.
  NSError* error = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FileUploadPanelContextMenuActionVariant::kCamera)
      forHistogram:@"IOS.FileUploadPanel.ContextMenuActionVariant"];
  chrome_test_util::GREYAssertErrorNil(error);

  // Verify camera is shown.
  id<GREYMatcher> matcher =
      grey_kindOfClassName(@"CAMCameraViewControllerContainerView");
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:matcher];
}

// Tests that cancelling the photo picker logs the correct metric.
- (void)testPhotoPickerCancel {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }

  [self loadURLAndTapInputWithPath:"" waitForText:"File input"];

  // Tap the "Photo Library" action.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_FILE_UPLOAD_PANEL_PHOTO_LIBRARY_ACTION_LABEL)]
      performAction:grey_tap()];

  // Test context menu action variant histogram.
  NSError* error = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FileUploadPanelContextMenuActionVariant::kPhotoPicker)
      forHistogram:@"IOS.FileUploadPanel.ContextMenuActionVariant"];
  chrome_test_util::GREYAssertErrorNil(error);

  // Interact with the out-of-process photo picker.
  XCUIApplication* serviceApp = [[XCUIApplication alloc]
      initWithBundleIdentifier:@"com.apple.mobileslideshow.photospicker"];
  GREYAssertTrue([serviceApp waitForState:XCUIApplicationStateRunningForeground
                                  timeout:30],
                 @"Photo picker did not launch");

  [self forceTap:serviceApp.buttons[@"Cancel"].firstMatch];

  // Check histograms.
  [self waitForSubmittedFileCount:0];

  error = [MetricsAppInterface
       expectCount:1
         forBucket:0  // 0 for false (cancelled)
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.Result"];
  chrome_test_util::GREYAssertErrorNil(error);

  // The file count histogram should not be recorded.
  error = [MetricsAppInterface
      expectTotalCount:0
          forHistogram:@"IOS.FileUploadPanel.PhotoPicker.FileCount"];
  chrome_test_util::GREYAssertErrorNil(error);
}

#if BUILDFLAG(IOS_CHROME_ENABLE_PROFILE_ALTERING_TESTS)

// Tests that picking a single photo from the photo picker logs the success
// metrics.
- (void)testPhotoPickerSingleSelection {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }

  [self addImagesToPhotoLibrary:1];
  [self loadURLAndTapInputWithPath:"" waitForText:"File input"];

  // Tap the "Photo Library" action.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_FILE_UPLOAD_PANEL_PHOTO_LIBRARY_ACTION_LABEL)]
      performAction:grey_tap()];

  XCUIApplication* photosPickerApp = [[XCUIApplication alloc]
      initWithBundleIdentifier:@"com.apple.mobileslideshow.photospicker"];
  GREYAssertTrue(
      [photosPickerApp waitForState:XCUIApplicationStateRunningForeground
                            timeout:30],
      @"Photo picker did not launch");

  // Select a photo.
  XCUIElement* photo = [[photosPickerApp.images
      matchingIdentifier:@"PXGGridLayout-Info"] elementBoundByIndex:0];
  GREYAssertTrue([photo waitForExistenceWithTimeout:10],
                 @"Photo button not hittable.");
  [self forceTap:photo];
  XCUIElement* addOrDoneButton = [self addOrDoneButtonInApp:photosPickerApp];
  GREYAssertTrue([addOrDoneButton waitForExistenceWithTimeout:10],
                 @"'Add' or 'Done' button not found.");
  [addOrDoneButton tap];

  // Check histograms.
  [self waitForSubmittedFileCount:1];

  NSError* error = nil;
  error = [MetricsAppInterface
       expectCount:1
         forBucket:1  // 1 for success
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.Result"];
  chrome_test_util::GREYAssertErrorNil(error);

  error = [MetricsAppInterface
       expectCount:1
         forBucket:1
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.FileCount"];
  chrome_test_util::GREYAssertErrorNil(error);

  error = [MetricsAppInterface
       expectCount:1
         forBucket:1  // 1 for success
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.ResultLoader.Result"];
  chrome_test_util::GREYAssertErrorNil(error);

  error = [MetricsAppInterface
       expectCount:1
         forBucket:1
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.ResultLoader.FileCount"];
  chrome_test_util::GREYAssertErrorNil(error);
}

// Tests that picking multiple photos from the photo picker logs the success
// metrics.
- (void)testPhotoPickerMultipleSelection {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }

  [self addImagesToPhotoLibrary:2];
  [self loadURLAndTapInputWithPath:"" waitForText:"File input"];

  // Tap the "Photo Library" action.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_FILE_UPLOAD_PANEL_PHOTO_LIBRARY_ACTION_LABEL)]
      performAction:grey_tap()];

  XCUIApplication* photosPickerApp = [[XCUIApplication alloc]
      initWithBundleIdentifier:@"com.apple.mobileslideshow.photospicker"];
  GREYAssertTrue(
      [photosPickerApp waitForState:XCUIApplicationStateRunningForeground
                            timeout:30],
      @"Photo picker did not launch");

  XCUIElementQuery* images =
      [photosPickerApp.images matchingIdentifier:@"PXGGridLayout-Info"];

  // Select multiple photos.
  XCUIElement* photo1 = [images elementBoundByIndex:0];
  XCUIElement* photo2 = [images elementBoundByIndex:1];
  GREYAssertTrue([photo1 waitForExistenceWithTimeout:10],
                 @"Photo 1 button not hittable.");
  [self forceTap:photo1];
  GREYAssertTrue([photo2 waitForExistenceWithTimeout:10],
                 @"Photo 2 button not hittable.");
  [self forceTap:photo2];
  XCUIElement* addOrDoneButton = [self addOrDoneButtonInApp:photosPickerApp];
  GREYAssertTrue([addOrDoneButton waitForExistenceWithTimeout:10],
                 @"'Add' or 'Done' button not found.");
  [addOrDoneButton tap];

  // Check histograms.
  [self waitForSubmittedFileCount:2];

  NSError* error = nil;
  error = [MetricsAppInterface
       expectCount:1
         forBucket:1  // 1 for success
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.Result"];
  chrome_test_util::GREYAssertErrorNil(error);

  error = [MetricsAppInterface
       expectCount:1
         forBucket:2
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.FileCount"];
  chrome_test_util::GREYAssertErrorNil(error);

  error = [MetricsAppInterface
       expectCount:1
         forBucket:1  // 1 for success
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.ResultLoader.Result"];
  chrome_test_util::GREYAssertErrorNil(error);

  error = [MetricsAppInterface
       expectCount:1
         forBucket:2
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.ResultLoader.FileCount"];
  chrome_test_util::GREYAssertErrorNil(error);
}

// Tests that picking a video from the photo picker logs the success metrics.
- (void)testPhotoPickerVideoSelection {
  // The file upload panel is only available on iOS 18.4+.
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    EARL_GREY_TEST_SKIPPED(@"Test is only available for iOS 18.4+, skipping.");
  }

  [self addVideoToPhotoLibrary];
  [self loadURLAndTapInputWithPath:"" waitForText:"File input"];

  // Tap the "Photo Library" action.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_FILE_UPLOAD_PANEL_PHOTO_LIBRARY_ACTION_LABEL)]
      performAction:grey_tap()];

  XCUIApplication* photosPickerApp = [[XCUIApplication alloc]
      initWithBundleIdentifier:@"com.apple.mobileslideshow.photospicker"];
  GREYAssertTrue(
      [photosPickerApp waitForState:XCUIApplicationStateRunningForeground
                            timeout:30],
      @"Photo picker did not launch");

  NSPredicate* videoPredicate =
      [NSPredicate predicateWithFormat:@"label BEGINSWITH 'Video'"];
  XCUIElementQuery* videos =
      [photosPickerApp.images matchingPredicate:videoPredicate];

  XCUIElement* video = [videos firstMatch];
  GREYAssertTrue([video waitForExistenceWithTimeout:10],
                 @"Video button not hittable.");
  [self forceTap:video];

  XCUIElement* addOrDoneButton = [self addOrDoneButtonInApp:photosPickerApp];
  GREYAssertTrue([addOrDoneButton waitForExistenceWithTimeout:10],
                 @"'Add' or 'Done' button not found.");
  [addOrDoneButton tap];

  // Check histograms.
  [self waitForSubmittedFileCount:1];

  NSError* error = nil;
  error = [MetricsAppInterface
       expectCount:1
         forBucket:1  // 1 for success
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.Result"];
  chrome_test_util::GREYAssertErrorNil(error);

  error = [MetricsAppInterface
       expectCount:1
         forBucket:1
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.FileCount"];
  chrome_test_util::GREYAssertErrorNil(error);

  error = [MetricsAppInterface
       expectCount:1
         forBucket:1  // 1 for success
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.ResultLoader.Result"];
  chrome_test_util::GREYAssertErrorNil(error);

  error = [MetricsAppInterface
       expectCount:1
         forBucket:1
      forHistogram:@"IOS.FileUploadPanel.PhotoPicker.ResultLoader.FileCount"];
  chrome_test_util::GREYAssertErrorNil(error);
}

#endif

@end
