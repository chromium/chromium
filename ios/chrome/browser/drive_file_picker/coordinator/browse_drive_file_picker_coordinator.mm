// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/drive_file_picker/coordinator/browse_drive_file_picker_coordinator.h"

#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "components/image_fetcher/core/image_data_fetcher.h"
#import "ios/chrome/browser/composebox/shared/ui/composebox_snackbar_presenter.h"
#import "ios/chrome/browser/drive/model/drive_list.h"
#import "ios/chrome/browser/drive/model/drive_service.h"
#import "ios/chrome/browser/drive/model/drive_service_factory.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/browse_drive_file_picker_coordinator_delegate.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_collection.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_mediator.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_mediator_delegate.h"
#import "ios/chrome/browser/drive_file_picker/coordinator/drive_file_picker_metrics_helper.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_navigation_controller.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_table_view_controller.h"
#import "ios/chrome/browser/drive_file_picker/ui/drive_file_picker_table_view_controller_delegate.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/drive_file_picker_commands.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_tab_helper.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"

@interface BrowseDriveFilePickerCoordinator () <
    BrowseDriveFilePickerCoordinatorDelegate,
    DriveFilePickerMediatorDelegate,
    DriveFilePickerTableViewControllerDelegate>

@end

@implementation BrowseDriveFilePickerCoordinator {
  DriveFilePickerMediator* _mediator;

  DriveFilePickerTableViewController* _viewController;

  // Parameters to initialize the mediator.
  base::WeakPtr<web::WebState> _webState;
  BrowseDriveFilePickerCoordinator* _childBrowseCoordinator;
  std::unique_ptr<DriveFilePickerCollection> _collection;
  DriveFilePickerOptions _options;
  raw_ptr<DriveFilePickerImageFetcher> _imageFetcher;
  __weak DriveFilePickerMetricsHelper* _metricsHelper;
}

@synthesize baseNavigationController = _baseNavigationController;

- (instancetype)
    initWithBaseNavigationViewController:
        (UINavigationController*)baseNavigationController
                                 browser:(Browser*)browser
                                webState:(base::WeakPtr<web::WebState>)webState
                              collection:
                                  (std::unique_ptr<DriveFilePickerCollection>)
                                      collection
                            imageFetcher:
                                (DriveFilePickerImageFetcher*)imageFetcher
                                 options:(DriveFilePickerOptions)options
                           metricsHelper:
                               (DriveFilePickerMetricsHelper*)metricsHelper {
  self = [super initWithBaseViewController:baseNavigationController
                                   browser:browser];
  if (self) {
    CHECK(browser);
    // We need the regular browser in order to get the services related to the
    // identities.
    CHECK_EQ(browser->type(), Browser::Type::kRegular);
    CHECK(webState);
    CHECK(collection);
    _baseNavigationController = baseNavigationController;
    _webState = webState;
    _collection = std::move(collection);
    _options = options;
    _imageFetcher = imageFetcher;
    _metricsHelper = metricsHelper;
  }
  return self;
}

- (void)dealloc {
  CHECK(!_mediator);
}

#pragma mark - ChromeCoordinator

- (void)start {
  _viewController = [[DriveFilePickerTableViewController alloc] init];
  ProfileIOS* profile = self.profile->GetOriginalProfile();
  _mediator = [[DriveFilePickerMediator alloc]
           initWithWebState:_webState.get()
                    options:_options
                     isRoot:NO
              forComposebox:self.forComposebox
            identityManager:IdentityManagerFactory::GetForProfile(profile)
      authenticationService:AuthenticationServiceFactory::GetForProfile(
                                profile)];

  _mediator.delegate = self;
  _mediator.driveFilePickerHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), DriveFilePickerCommands);
  _mediator.driveService = drive::DriveServiceFactory::GetForProfile(profile);
  _mediator.accountManagerService =
      ChromeAccountManagerServiceFactory::GetForProfile(profile);
  _mediator.imageFetcher = _imageFetcher;
  _mediator.maxAttachmentCount = self.maxAttachmentCount;

  _viewController.delegate = self;
  _viewController.driveFilePickerHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), DriveFilePickerCommands);
  [_baseNavigationController pushViewController:_viewController animated:YES];
  _viewController.mutator = _mediator;
  [_mediator setCollection:std::move(_collection)];
  _mediator.consumer = _viewController;

  // Since the Composebox flow bypasses local downloads completely and records
  // its own native metrics, the mediator does not need the metrics helper in
  // Composebox mode.
  if (!self.forComposebox) {
    _mediator.metricsHelper = _metricsHelper;
  }
}

- (void)stop {
  [self stopChildBrowseCoordinator];
  [_mediator disconnect];
  _mediator = nil;
  _imageFetcher = nullptr;
  DriveFilePickerTableViewController* viewController = _viewController;
  _viewController = nil;
  viewController.delegate = nil;
  viewController.driveFilePickerHandler = nil;
  viewController.mutator = nil;
  // Skip popping when UIKit is already removing this view controller or
  // dismissing its navigation controller as a whole.
  UINavigationController* navigationController =
      viewController.navigationController;
  if (![viewController isMovingFromParentViewController] &&
      !navigationController.isBeingDismissed &&
      navigationController.topViewController == viewController) {
    [navigationController popViewControllerAnimated:YES];
  }
}

#pragma mark - DriveFilePickerMediatorDelegate

- (void)browseDriveCollectionWithMediator:
            (DriveFilePickerMediator*)driveFilePickerMediator
                               collection:
                                   (std::unique_ptr<DriveFilePickerCollection>)
                                       collection
                                  options:(DriveFilePickerOptions)options {
  if (_childBrowseCoordinator) {
    // This can occurs if the user tap on the button before the previous child
    // is stoped.
    return;
  }
  [_mediator setActive:NO];
  _childBrowseCoordinator = [[BrowseDriveFilePickerCoordinator alloc]
      initWithBaseNavigationViewController:_baseNavigationController
                                   browser:self.browser
                                  webState:_webState
                                collection:std::move(collection)
                              imageFetcher:_imageFetcher
                                   options:options
                             metricsHelper:_metricsHelper];
  _childBrowseCoordinator.delegate = self;
  _childBrowseCoordinator.forComposebox = self.forComposebox;
  _childBrowseCoordinator.maxAttachmentCount = self.maxAttachmentCount;
  _childBrowseCoordinator.snackbarPresenter = self.snackbarPresenter;
  [_childBrowseCoordinator start];
}

- (void)mediatorDidStopFileSelection:(DriveFilePickerMediator*)mediator {
  __weak id<DriveFilePickerCommands> driveFilePickerHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(),
                         DriveFilePickerCommands);
  [self.baseNavigationController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:^{
                           [driveFilePickerHandler hideDriveFilePicker];
                         }];
}

- (void)browseToParentWithMediator:(DriveFilePickerMediator*)mediator {
  [self.delegate coordinatorShouldStop:self];
}

- (void)browseDriveCollectionWithMediator:
            (DriveFilePickerMediator*)driveFilePickerMediator
                         didUpdateOptions:(DriveFilePickerOptions)options {
  [self.delegate browseDriveFilePickerCoordinator:self
                                 didUpdateOptions:options];
}

- (void)mediatorDidTapAddAccount:(DriveFilePickerMediator*)mediator {
  [self.delegate coordinatorDidTapAddAccount:self];
}

- (void)mediator:(DriveFilePickerMediator*)mediator
    didAllowDismiss:(BOOL)allowDismiss {
  [self.delegate coordinator:self didAllowDismiss:allowDismiss];
}

- (void)mediator:(DriveFilePickerMediator*)mediator
    didPickDriveItems:(const std::vector<DriveItem>&)driveItems {
  CHECK(self.forComposebox);
  [self.delegate coordinator:self didPickDriveItems:driveItems];
}

- (void)mediatorDidReachAttachmentLimit:(DriveFilePickerMediator*)mediator {
  [self.snackbarPresenter
      showSnackbarForAttachmentLimit:self.maxAttachmentCount];
}

#pragma mark - DriveFilePickerTableViewControllerDelegate

- (void)driveFilePickerTableViewControllerDidMoveFromParent:
    (DriveFilePickerTableViewController*)viewController {
  CHECK_EQ(viewController, _viewController);
  [self.delegate coordinatorShouldStop:self];
}

#pragma mark - BrowseDriveFilePickerCoordinatorDelegate

- (void)coordinatorShouldStop:(ChromeCoordinator*)coordinator {
  CHECK(coordinator == _childBrowseCoordinator);
  [self stopChildBrowseCoordinator];
  // Only reactivate when back on top; during a multi-level pop, a child can
  // stop before this intermediate coordinator's own removal callback runs.
  if (self.baseNavigationController.topViewController == _viewController) {
    [_mediator setActive:YES];
  }
}

- (void)browseDriveFilePickerCoordinator:
            (BrowseDriveFilePickerCoordinator*)coordinator
                        didUpdateOptions:(DriveFilePickerOptions)options {
  [_mediator setPendingOptions:options];
  [self.delegate browseDriveFilePickerCoordinator:self
                                 didUpdateOptions:options];
}

- (void)coordinatorDidTapAddAccount:(ChromeCoordinator*)coordinator {
  [self.delegate coordinatorDidTapAddAccount:self];
}

- (void)coordinator:(ChromeCoordinator*)coordinator
    didAllowDismiss:(BOOL)allowDismiss {
  [self.delegate coordinator:self didAllowDismiss:allowDismiss];
}

- (void)coordinator:(ChromeCoordinator*)coordinator
    didPickDriveItems:(const std::vector<DriveItem>&)driveItems {
  CHECK(self.forComposebox);
  [self.delegate coordinator:self didPickDriveItems:driveItems];
}

#pragma mark - Private

- (void)stopChildBrowseCoordinator {
  BrowseDriveFilePickerCoordinator* childBrowseCoordinator =
      _childBrowseCoordinator;
  _childBrowseCoordinator = nil;
  childBrowseCoordinator.delegate = nil;
  [childBrowseCoordinator stop];
}

@end
