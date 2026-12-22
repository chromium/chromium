// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/shared/coordinator/composebox_picker_presenter.h"

#import <AVFoundation/AVFoundation.h>
#import <PhotosUI/PhotosUI.h>

#import <memory>
#import <optional>
#import <utility>

#import "base/check.h"
#import "base/check_op.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/memory/weak_ptr.h"
#import "base/not_fatal_until.h"
#import "components/contextual_search/footprints/public/drive_disclaimer_controller.h"
#import "components/contextual_search/input_state_model.h"
#import "components/lens/lens_features.h"
#import "components/omnibox/common/omnibox_features.h"
#import "ios/chrome/browser/composebox/public/composebox_attachment_selection.h"
#import "ios/chrome/browser/composebox/public/composebox_input_item_source.h"
#import "ios/chrome/browser/composebox/shared/coordinator/composebox_attachment_diff.h"
#import "ios/chrome/browser/composebox/shared/coordinator/composebox_picker_image_result.h"
#import "ios/chrome/browser/composebox/shared/metrics/composebox_metrics_recorder.h"
#import "ios/chrome/browser/composebox/shared/ui/composebox_snackbar_presenter.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/drive_file_picker_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_picker_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/public/provider/chrome/browser/privacy_primitive/privacy_primitive_api.h"
#import "ios/public/provider/chrome/browser/privacy_primitive/privacy_primitive_configuration.h"
#import "net/base/apple/url_conversions.h"

namespace {
// The ConsentKit product ID for Chrome on iOS.
constexpr int kChromeIOSProductId = 71720513;
}  // namespace

@interface ComposeboxPickerPresenter () <DriveFilePickerResponseCommands,
                                         PHPickerViewControllerDelegate,
                                         UIDocumentPickerDelegate,
                                         UIImagePickerControllerDelegate,
                                         UINavigationControllerDelegate>

// The service managing the active privacy primitive (ConsentKit) flow.
@property(nonatomic, strong) id<PrivacyPrimitiveService>
    privacyPrimitiveService;

// The picker being presented.
@property(nonatomic, weak) UIViewController* picker;

@end

@implementation ComposeboxPickerPresenter {
  // The VC used as a base for presentations.
  __weak UIViewController* _baseViewController;

  base::WeakPtr<Browser> _browser;

  // Presents snackbars.
  ComposeboxSnackbarPresenter* _snackbarPresenter;

  // Controller for checking the Drive disclaimer status.
  std::unique_ptr<drive_picker::DriveDisclaimerController>
      _driveDisclaimerController;

  // Whether an asynchronous Drive disclaimer status check is currently in
  // flight.
  BOOL _isCheckingDriveDisclaimer;
}

- (instancetype)initWithBaseViewController:(UIViewController*)baseViewController
                                   browser:(Browser*)browser
                 driveDisclaimerController:
                     (std::unique_ptr<drive_picker::DriveDisclaimerController>)
                         driveDisclaimerController {
  self = [super init];
  if (self) {
    _baseViewController = baseViewController;
    _browser = browser->AsWeakPtr();
    _driveDisclaimerController = std::move(driveDisclaimerController);
  }

  return self;
}

- (void)presentCameraPicker {
  if (![UIImagePickerController
          isSourceTypeAvailable:UIImagePickerControllerSourceTypeCamera]) {
    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kLocalError
          forAttachmentType:MobileFuseboxPickerAttachmentType::kCamera];
    // TODO(crbug.com/40280872): Show an error to the user.
    return;
  }

  AVAuthorizationStatus status =
      [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo];
  if (status == AVAuthorizationStatusDenied ||
      status == AVAuthorizationStatusRestricted) {
    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kPermissionDenied
          forAttachmentType:MobileFuseboxPickerAttachmentType::kCamera];
    return;
  }

  UIImagePickerController* picker = [[UIImagePickerController alloc] init];
  picker.delegate = self;
  picker.sourceType = UIImagePickerControllerSourceTypeCamera;
  [self showPickerViewController:picker];
}

- (void)presentGalleryPickerWithLimit:(NSUInteger)limit {
  PHPickerConfiguration* config = [[PHPickerConfiguration alloc]
      initWithPhotoLibrary:PHPhotoLibrary.sharedPhotoLibrary];

  NSArray<NSString*>* preselectedAssetIDs =
      [self.dataSource attachedImageAssetIDsForPresenter:self];

  if (preselectedAssetIDs.count > 0) {
    config.preselectedAssetIdentifiers = preselectedAssetIDs;
    config.selectionLimit = limit + preselectedAssetIDs.count;
  } else {
    config.selectionLimit = limit;
  }

  config.filter = [PHPickerFilter imagesFilter];
  PHPickerViewController* picker =
      [[PHPickerViewController alloc] initWithConfiguration:config];
  picker.delegate = self;
  [self showPickerViewController:picker];
}

- (void)presentFilePicker {
  UIDocumentPickerViewController* picker;
  if (lens::features::IsLensSendRawFileMediaTypesEnabled()) {
    picker = [[UIDocumentPickerViewController alloc]
        initForOpeningContentTypes:@[ UTTypeData ]];
  } else {
    picker = [[UIDocumentPickerViewController alloc]
        initForOpeningContentTypes:@[ UTTypePDF ]];
  }

  picker.allowsMultipleSelection = NO;
  picker.delegate = self;
  [self showPickerViewController:picker];
}

- (void)presentTabPicker {
  if (!_browser) {
    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kLocalError
          forAttachmentType:MobileFuseboxPickerAttachmentType::kTabs];
    return;
  }

  [self createSnackbarPresenterIfNeeded];

  TabPickerParams* params =
      [[TabPickerParams alloc] initWithSnackbarPresenter:_snackbarPresenter];
  params.maxTabAttachmentCount =
      [self.dataSource maxTabAttachmentCountForPresenter:self];
  params.preselectedWebStateIDs =
      [self.dataSource attachedWebStateIDsInCurrentContextForPresenter:self];
  params.baseViewController = _baseViewController;

  __weak __typeof(self) weakSelf = self;
  TabPickerCompletionBlock completionBlock =
      ^(std::optional<TabPickerSelection> selection) {
        [weakSelf userDidPickTabs:std::move(selection)];
      };

  id<TabPickerCommands> tabPickerHandler =
      HandlerForProtocol(_browser->GetCommandDispatcher(), TabPickerCommands);
  [tabPickerHandler showTabPickerWithParams:params completion:completionBlock];
}

- (void)presentDriveFilePicker {
  // Ignore duplicate taps while a disclaimer check or ConsentKit flow is
  // already in progress.
  if (_isCheckingDriveDisclaimer || self.privacyPrimitiveService != nil) {
    return;
  }

  if (!_browser) {
    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kLocalError
          forAttachmentType:MobileFuseboxPickerAttachmentType::kDrive];
    return;
  }

  CHECK_EQ(_browser->type(), Browser::Type::kRegular);

  id<SystemIdentity> identity = [self driveFilePickerIdentity];
  CHECK(identity);

  if (!base::FeatureList::IsEnabled(
          omnibox::kComposeboxDriveContextMenuOptionDisclaimer)) {
    [self showDriveFilePickerInternal];
    return;
  }

  if (base::FeatureList::IsEnabled(omnibox::kForceDriveDisclaimerAccepted)) {
    [self onDriveDisclaimerChecked:drive_picker::DriveDisclaimerController::
                                       DisclaimerStatus::kAccepted];
    return;
  }

  if (!_driveDisclaimerController) {
    [self onDriveDisclaimerChecked:drive_picker::DriveDisclaimerController::
                                       DisclaimerStatus::kRestricted];
    return;
  }

  _isCheckingDriveDisclaimer = YES;
  __weak __typeof(self) weakSelf = self;
  _driveDisclaimerController->CheckDisclaimerStatusAsync(base::BindOnce(
      [](__typeof(self) strongSelf,
         drive_picker::DriveDisclaimerController::DisclaimerStatus status) {
        [strongSelf onDriveDisclaimerChecked:status];
      },
      weakSelf));
}

- (void)dismissPicker {
  [self dismissPickerWithCompletion:nil];
}

- (void)onDriveDisclaimerChecked:
    (drive_picker::DriveDisclaimerController::DisclaimerStatus)status {
  _isCheckingDriveDisclaimer = NO;

  // The browser may have been destroyed or the presenting UI dismissed while
  // the async disclaimer check was in flight.
  if (!_browser || !_baseViewController.view.window) {
    return;
  }

  switch (status) {
    case drive_picker::DriveDisclaimerController::DisclaimerStatus::kAccepted:
      [self showDriveFilePickerInternal];
      break;
    case drive_picker::DriveDisclaimerController::DisclaimerStatus::
        kNotAccepted:
      [self showDriveConsentFlow];
      break;
    case drive_picker::DriveDisclaimerController::DisclaimerStatus::kRestricted:
      [self.metricsRecorder
          recordPickerOutcome:MobileFuseboxPickerOutcome::kPermissionDenied
            forAttachmentType:MobileFuseboxPickerAttachmentType::kDrive];
      [self createSnackbarPresenterIfNeeded];
      [_snackbarPresenter showUnableToAddAttachmentSnackbarWithBottomOffset:0];
      break;
  }
}

- (void)showDriveConsentFlow {
  id<SystemIdentity> identity = [self driveFilePickerIdentity];
  // The primary identity may have signed out while the async disclaimer check
  // was in flight.
  if (!identity) {
    return;
  }

  PrivacyPrimitiveConfiguration* config =
      [[PrivacyPrimitiveConfiguration alloc] init];
  config.identity = identity;
  config.flowID = omnibox::kComposeboxDriveConsentFlowId.Get();
  config.productID = kChromeIOSProductId;
  config.productSurface = omnibox::kComposeboxDriveConsentProductSurface.Get();

  __weak __typeof(self) weakSelf = self;
  config.openURLCallback = ^(NSURL* URL) {
    [weakSelf privacyPrimitiveOpenURLInNewTab:URL];
  };

  self.privacyPrimitiveService =
      ios::provider::CreatePrivacyPrimitiveService(config);
  if (!self.privacyPrimitiveService) {
    [self showDriveFilePickerInternal];
    return;
  }

  [self.privacyPrimitiveService
      showFlowWithPresentingViewController:_baseViewController
                         completionHandler:^(BOOL success) {
                           [weakSelf privacyPrimitiveFlowCompletedWithSuccess:
                                         success];
                         }];
}

- (void)privacyPrimitiveFlowCompletedWithSuccess:(BOOL)success {
  if (!self.privacyPrimitiveService) {
    return;
  }
  self.privacyPrimitiveService = nil;
  if (!success || ![self canShowDriveFilePicker]) {
    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kPermissionDenied
          forAttachmentType:MobileFuseboxPickerAttachmentType::kDrive];
    return;
  }
  [self showDriveFilePickerInternal];
}

- (void)privacyPrimitiveOpenURLInNewTab:(NSURL*)URL {
  if (!_browser || !URL) {
    return;
  }
  const GURL targetURL = net::GURLWithNSURL(URL);
  if (!targetURL.is_valid() || !targetURL.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  self.privacyPrimitiveService = nil;
  [self.metricsRecorder
      recordPickerOutcome:MobileFuseboxPickerOutcome::kManualUserExit
        forAttachmentType:MobileFuseboxPickerAttachmentType::kDrive];

  // Dismiss any UI potentially presented by the privacy primitive flow before
  // hiding the composebox and opening the URL in a new tab.
  UIViewController* presentingVC = _baseViewController;
  UIViewController* modalVC = presentingVC.presentedViewController;
  if (!modalVC) {
    [self dismissComposeboxAndOpenURLInNewTab:targetURL];
    return;
  }

  __weak __typeof(self) weakSelf = self;
  [modalVC
      dismissViewControllerAnimated:YES
                         completion:^{
                           [weakSelf
                               dismissComposeboxAndOpenURLInNewTab:targetURL];
                         }];
}

- (void)dismissComposeboxAndOpenURLInNewTab:(const GURL&)URL {
  if (!_browser || !URL.is_valid()) {
    return;
  }
  id<BrowserCoordinatorCommands> browserCoordinatorHandler = HandlerForProtocol(
      _browser->GetCommandDispatcher(), BrowserCoordinatorCommands);
  [browserCoordinatorHandler hideComposebox];

  OpenNewTabCommand* command = [OpenNewTabCommand commandWithURLFromChrome:URL];
  id<SceneCommands> sceneHandler =
      HandlerForProtocol(_browser->GetCommandDispatcher(), SceneCommands);
  [sceneHandler openURLInNewTab:command];
}

- (void)showDriveFilePickerInternal {
  if (!_browser || ![self canShowDriveFilePicker]) {
    return;
  }
  [self createSnackbarPresenterIfNeeded];
  NSUInteger maxDriveAttachmentCount =
      [self.dataSource maxDriveAttachmentCountForPresenter:self];
  id<DriveFilePickerCommands> driveFilePickerCommands = HandlerForProtocol(
      _browser->GetCommandDispatcher(), DriveFilePickerCommands);
  [driveFilePickerCommands
      showDriveFilePickerWithResponseHandler:self
                          baseViewController:_baseViewController
                          maxAttachmentCount:maxDriveAttachmentCount
                           snackbarPresenter:_snackbarPresenter];
}

#pragma mark - DriveFilePickerResponseCommands

- (void)driveFilePickerDidPickItems:
    (NSArray<ComposeboxPickerDriveResult*>*)items {
  CHECK(items.count, base::NotFatalUntil::M157);
  [self.metricsRecorder
      recordPickerOutcome:MobileFuseboxPickerOutcome::kAttachmentAdded
        forAttachmentType:MobileFuseboxPickerAttachmentType::kDrive];
  if ([self.delegate respondsToSelector:@selector(composeboxPickerPresenter:
                                                  didPickDriveItems:)]) {
    [self.delegate composeboxPickerPresenter:self didPickDriveItems:items];
  }
}

- (void)driveFilePickerDidCancel {
  [self.metricsRecorder
      recordPickerOutcome:MobileFuseboxPickerOutcome::kManualUserExit
        forAttachmentType:MobileFuseboxPickerAttachmentType::kDrive];
  if ([self.delegate
          respondsToSelector:
              @selector(composeboxPickerPresenterDidCancelDrivePicker:)]) {
    [self.delegate composeboxPickerPresenterDidCancelDrivePicker:self];
  }
}

#pragma mark - UIImagePickerControllerDelegate

- (void)imagePickerController:(UIImagePickerController*)picker
    didFinishPickingMediaWithInfo:(NSDictionary<NSString*, id>*)info {
  if ([self.delegate
          respondsToSelector:@selector(
                                 composeboxPickerPresenterDidDismissCamera:)]) {
    __weak __typeof(self) weakSelf = self;
    [self dismissPickerWithCompletion:^{
      [weakSelf.delegate composeboxPickerPresenterDidDismissCamera:weakSelf];
    }];
  }

  UIImage* image = info[UIImagePickerControllerOriginalImage];
  if (!image) {
    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kLocalError
          forAttachmentType:MobileFuseboxPickerAttachmentType::kCamera];
    return;
  }

  [self.metricsRecorder
      recordPickerOutcome:MobileFuseboxPickerOutcome::kAttachmentAdded
        forAttachmentType:MobileFuseboxPickerAttachmentType::kCamera];

  NSItemProvider* provider = [[NSItemProvider alloc] initWithObject:image];
  if ([self.delegate
          respondsToSelector:@selector(
                                 composeboxPickerPresenter:didPickImages:)]) {
    [self.delegate
        composeboxPickerPresenter:self
                    didPickImages:@[
                      [[ComposeboxPickerImageResult alloc]
                          initWithImageProvider:provider
                                        assetID:nil
                                         source:ComposeboxInputItemSource::
                                                    kCameraPicker]
                    ]];
  }
}

- (void)imagePickerControllerDidCancel:(UIImagePickerController*)picker {
  [self.metricsRecorder
      recordPickerOutcome:MobileFuseboxPickerOutcome::kManualUserExit
        forAttachmentType:MobileFuseboxPickerAttachmentType::kCamera];

  if ([self.delegate
          respondsToSelector:@selector(
                                 composeboxPickerPresenterDidDismissCamera:)]) {
    __weak __typeof(self) weakSelf = self;
    [self dismissPickerWithCompletion:^{
      [weakSelf.delegate composeboxPickerPresenterDidDismissCamera:weakSelf];
    }];
  }
}

#pragma mark - PHPickerViewControllerDelegate

- (void)picker:(PHPickerViewController*)picker
    didFinishPicking:(NSArray<PHPickerResult*>*)results {
  if (results.count == 0) {
    // Only dismiss when the picking is NO-OP. Otherwise the dismissal is
    // handled by the embedder (to e.g.; coordinate multiple dismissals).
    [self dismissPicker];

    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kManualUserExit
          forAttachmentType:MobileFuseboxPickerAttachmentType::kGallery];
    return;
  }

  [self.metricsRecorder
      recordPickerOutcome:MobileFuseboxPickerOutcome::kAttachmentAdded
        forAttachmentType:MobileFuseboxPickerAttachmentType::kGallery];

  NSMutableArray<ComposeboxPickerImageResult*>* imageItems =
      [[NSMutableArray alloc] initWithCapacity:results.count];
  for (PHPickerResult* result in results) {
    [imageItems addObject:[[ComposeboxPickerImageResult alloc]
                              initWithImageProvider:result.itemProvider
                                            assetID:result.assetIdentifier
                                             source:ComposeboxInputItemSource::
                                                        kGalleryPicker]];
  }
  if ([self.delegate
          respondsToSelector:@selector(
                                 composeboxPickerPresenter:didPickImages:)]) {
    [self.delegate composeboxPickerPresenter:self didPickImages:imageItems];
  }
}

#pragma mark - UIDocumentPickerDelegate

- (void)documentPicker:(UIDocumentPickerViewController*)controller
    didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
  if (urls.count == 0) {
    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kManualUserExit
          forAttachmentType:MobileFuseboxPickerAttachmentType::kFile];
    return;
  }

  [self.metricsRecorder
      recordPickerOutcome:MobileFuseboxPickerOutcome::kAttachmentAdded
        forAttachmentType:MobileFuseboxPickerAttachmentType::kFile];
  if ([self.delegate respondsToSelector:@selector(composeboxPickerPresenter:
                                                  didPickFilesWithURLs:)]) {
    [self.delegate composeboxPickerPresenter:self didPickFilesWithURLs:urls];
  }
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)controller {
  [self.metricsRecorder
      recordPickerOutcome:MobileFuseboxPickerOutcome::kManualUserExit
        forAttachmentType:MobileFuseboxPickerAttachmentType::kFile];
}

#pragma mark - Private

/// Handles tab picker completion with `selection`.
- (void)userDidPickTabs:(std::optional<TabPickerSelection>)selection {
  if (!selection.has_value()) {
    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kManualUserExit
          forAttachmentType:MobileFuseboxPickerAttachmentType::kTabs];
    if ([self.delegate
            respondsToSelector:
                @selector(composeboxPickerPresenterDidCancelTabPicker:)]) {
      [self.delegate composeboxPickerPresenterDidCancelTabPicker:self];
    }
    return;
  }
  std::set<web::WebStateID> currentIDs =
      self.dataSource
          ? [self.dataSource
                attachedWebStateIDsInCurrentContextForPresenter:self]
          : std::set<web::WebStateID>{};
  composebox::TabDiff diff =
      composebox::ComputeTabDiff(currentIDs, selection->selected_ids);
  // Only record attachment added if new tabs were actually selected.
  // Note: If tabs were only unselected or unchanged, no outcome is recorded
  // because MobileFuseboxPickerOutcome currently has no dedicated bucket for
  // removals or no-op edits (tracked in crbug.com/558537506).
  if (!diff.added.empty()) {
    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kAttachmentAdded
          forAttachmentType:MobileFuseboxPickerAttachmentType::kTabs];
  }
  if ([self.delegate
          respondsToSelector:@selector(
                                 composeboxPickerPresenter:didPickTabs:)]) {
    ComposeboxTabSelection tabSelection{
        .selected_ids = std::move(selection->selected_ids),
        .cached_ids = std::move(selection->cached_ids),
    };
    [self.delegate composeboxPickerPresenter:self didPickTabs:tabSelection];
  }
}

/// Returns the primary identity if the browser is regular and the user is
/// signed in; otherwise returns nil.
- (id<SystemIdentity>)driveFilePickerIdentity {
  if (!_browser || _browser->type() != Browser::Type::kRegular) {
    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kLocalError
          forAttachmentType:MobileFuseboxPickerAttachmentType::kDrive];
    return nil;
  }
  AuthenticationService* authService =
      AuthenticationServiceFactory::GetForProfile(_browser->GetProfile());
  if (!authService || !authService->HasPrimaryIdentity()) {
    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kLocalError
          forAttachmentType:MobileFuseboxPickerAttachmentType::kDrive];
    return nil;
  }

  id<SystemIdentity> identity = authService->GetPrimaryIdentity();
  if (identity == nil) {
    [self.metricsRecorder
        recordPickerOutcome:MobileFuseboxPickerOutcome::kLocalError
          forAttachmentType:MobileFuseboxPickerAttachmentType::kDrive];
  }

  return identity;
}

/// Returns whether the Drive file picker can be presented.
- (BOOL)canShowDriveFilePicker {
  return [self driveFilePickerIdentity] != nil;
}

- (void)createSnackbarPresenterIfNeeded {
  if (_snackbarPresenter || !_browser) {
    return;
  }
  _snackbarPresenter =
      [[ComposeboxSnackbarPresenter alloc] initWithBrowser:_browser.get()];
}

- (void)showPickerViewController:(UIViewController*)picker {
  _picker = picker;
  [_baseViewController presentViewController:picker
                                    animated:YES
                                  completion:nil];
}

- (void)dismissPickerWithCompletion:(ProceduralBlock)completion {
  UIViewController* presentingVC = _picker.presentingViewController;
  if (!presentingVC) {
    if (_browser) {
      CommandDispatcher* dispatcher = _browser->GetCommandDispatcher();
      id<TabPickerCommands> tabPickerHandler =
          HandlerForProtocol(dispatcher, TabPickerCommands);
      [tabPickerHandler hideTabPicker];

      id<DriveFilePickerCommands> drivePickerHandler =
          HandlerForProtocol(dispatcher, DriveFilePickerCommands);
      [drivePickerHandler hideDriveFilePickerAnimated:NO];
    }

    if (completion) {
      completion();
    }
    return;
  }

  __weak __typeof(self) weakSelf = self;
  [_picker dismissViewControllerAnimated:YES
                              completion:^{
                                [weakSelf didDismissPicker];
                                if (completion) {
                                  completion();
                                }
                              }];
}

- (void)didDismissPicker {
  _picker = nil;
}

@end
