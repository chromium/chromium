// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/coordinator/ar_quick_look_coordinator.h"

#import <ARKit/ARKit.h>
#import <QuickLook/QuickLook.h>

#import <memory>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/metrics/histogram_functions.h"
#import "base/scoped_observation.h"
#import "ios/chrome/browser/download/coordinator/ar_quick_look_mediator.h"
#import "ios/chrome/browser/download/coordinator/ar_quick_look_mediator_delegate.h"
#import "ios/chrome/browser/download/model/ar_quick_look_tab_helper.h"
#import "ios/chrome/browser/download/model/ar_quick_look_tab_helper_delegate.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/tabs/model/tabs_dependency_installer_bridge.h"

const char kIOSPresentQLPreviewControllerHistogram[] =
    "Download.IOSPresentQLPreviewControllerResult";

@interface ARQuickLookCoordinator () <ARQuickLookMediatorDelegate,
                                      ARQuickLookTabHelperDelegate,
                                      TabsDependencyInstalling>

// Notifies `_delegate` if `previewController` is still active, or dismisses it
// if it was invalidated mid-presentation.
- (void)previewPresented:(QLPreviewController*)previewController;

@end

namespace {

// Returns an enum for Download.IOSPresentQLPreviewControllerResult.
PresentQLPreviewController GetHistogramEnum(
    UIViewController* base_view_controller,
    bool is_file_valid) {
  if (!is_file_valid) {
    return PresentQLPreviewController::kInvalidFile;
  }

  if (!base_view_controller.presentedViewController) {
    return PresentQLPreviewController::kSuccessful;
  }

  if ([base_view_controller.presentedViewController
          isKindOfClass:[QLPreviewController class]]) {
    return PresentQLPreviewController::kAnotherQLPreviewControllerIsPresented;
  }

  return PresentQLPreviewController::kAnotherViewControllerIsPresented;
}

// Completes presentation or dismisses `preview_controller` if `coordinator` was
// deallocated mid-presentation.
void DidFinishPresentingPreview(QLPreviewController* preview_controller,
                                ARQuickLookCoordinator* coordinator) {
  if (!preview_controller) {
    return;
  }
  if (!coordinator) {
    [preview_controller.presentingViewController
        dismissViewControllerAnimated:NO
                           completion:nil];
    return;
  }
  [coordinator previewPresented:preview_controller];
}

}  // namespace

// Helper class that acts as delegate and data source for the presented
// QLPreviewController. It informs the WebState of its visibility changes
// (as the USDZ preview will cover the WebState).
@interface ARQuickLookPreviewControllerDelegate
    : NSObject <QLPreviewControllerDataSource, QLPreviewControllerDelegate>

- (instancetype)initWithWebState:(web::WebState*)webState
                       sourceURL:(NSURL*)sourceURL
                    canonicalURL:(NSURL*)canonicalURL
                    allowScaling:(BOOL)allowScaling
                    dismissBlock:(ProceduralBlock)dismissBlock
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

- (void)viewPresented;

@end

@implementation ARQuickLookPreviewControllerDelegate {
  base::WeakPtr<web::WebState> _weakWebState;
  NSURL* _sourceURL;
  NSURL* _canonicalURL;
  BOOL _allowScaling;
  ProceduralBlock _dismissBlock;
}

- (instancetype)initWithWebState:(web::WebState*)webState
                       sourceURL:(NSURL*)sourceURL
                    canonicalURL:(NSURL*)canonicalURL
                    allowScaling:(BOOL)allowScaling
                    dismissBlock:(ProceduralBlock)dismissBlock {
  if ((self = [super init])) {
    DCHECK(webState);
    DCHECK(sourceURL);
    _weakWebState = webState->GetWeakPtr();
    _sourceURL = sourceURL;
    _canonicalURL = canonicalURL;
    _allowScaling = allowScaling;
    _dismissBlock = dismissBlock;
  }
  return self;
}

- (void)viewPresented {
  web::WebState* webState = _weakWebState.get();
  if (webState) {
    webState->DidCoverWebContent();
  }
}

#pragma mark - QLPreviewControllerDataSource

- (NSInteger)numberOfPreviewItemsInPreviewController:
    (QLPreviewController*)controller {
  return 1;
}

- (id<QLPreviewItem>)previewController:(QLPreviewController*)controller
                    previewItemAtIndex:(NSInteger)index {
  ARQuickLookPreviewItem* item =
      [[ARQuickLookPreviewItem alloc] initWithFileAtURL:_sourceURL];
  item.allowsContentScaling = _allowScaling;
  item.canonicalWebPageURL = _canonicalURL;
  return item;
}

#pragma mark - QLPreviewControllerDelegate

- (void)previewControllerDidDismiss:(QLPreviewController*)controller {
  web::WebState* webState = _weakWebState.get();
  if (webState) {
    webState->DidRevealWebContent();
  }

  if (_dismissBlock) {
    _dismissBlock();
  }
}

@end

@implementation ARQuickLookCoordinator {
  // Bridge which observes WebStateList and alerts this coordinator when this
  // needs to register the Mediator with a new WebState.
  TabsDependencyInstallerBridge _dependencyInstallerBridge;
  // Mediator that monitors the active WebState and triggers preview dismissal.
  ARQuickLookMediator* _mediator;
  // The preview controller currently presented.
  QLPreviewController* _previewController;
  // The delegate passed to the QLPreviewController. It informs the WebState
  // that it may be hidden (during the presentation of the USDZ file) and it
  // serves as a data source for the preview controller.
  ARQuickLookPreviewControllerDelegate* _delegate;
}

- (instancetype)initWithBaseViewController:(UIViewController*)baseViewController
                                   browser:(Browser*)browser {
  if ((self = [super initWithBaseViewController:baseViewController
                                        browser:browser])) {
    _mediator = [[ARQuickLookMediator alloc]
        initWithWebStateList:browser->GetWebStateList()];
    _mediator.delegate = self;
    _dependencyInstallerBridge.StartObserving(self, browser);
  }
  return self;
}

- (void)stop {
  // Stop observing the WebStateList before destroying the bridge object.
  _dependencyInstallerBridge.StopObserving();
  [_mediator disconnect];
  _mediator = nil;
  [self dismissUSDZPreview];
}

#pragma mark - TabsDependencyInstalling methods

- (void)webStateInserted:(web::WebState*)webState {
  ARQuickLookTabHelper::FromWebState(webState)->set_delegate(self);
}

- (void)webStateRemoved:(web::WebState*)webState {
  ARQuickLookTabHelper::FromWebState(webState)->set_delegate(nil);
}

- (void)webStateDeleted:(web::WebState*)webState {
  // Nothing to do.
}

- (void)newWebStateActivated:(web::WebState*)newActive
           oldActiveWebState:(web::WebState*)oldActive {
  // Nothing to do.
}

#pragma mark - ARQuickLookTabHelperDelegate

- (void)presentUSDZFileWithURL:(NSURL*)fileURL
                  canonicalURL:(NSURL*)canonicalURL
                      webState:(web::WebState*)webState
           allowContentScaling:(BOOL)allowContentScaling {
  base::UmaHistogramEnumeration(
      kIOSPresentQLPreviewControllerHistogram,
      GetHistogramEnum(self.baseViewController, fileURL));

  // Do not present if the URL is invalid or if another modal or preview is
  // already presented.
  if (!fileURL || _delegate ||
      self.baseViewController.presentedViewController) {
    return;
  }

  __weak ARQuickLookCoordinator* weakSelf = self;
  _delegate = [[ARQuickLookPreviewControllerDelegate alloc]
      initWithWebState:webState
             sourceURL:fileURL
          canonicalURL:canonicalURL
          allowScaling:allowContentScaling
          dismissBlock:^{
            [weakSelf previewDismissed];
          }];

  QLPreviewController* previewController = [[QLPreviewController alloc] init];
  previewController.dataSource = _delegate;
  previewController.delegate = _delegate;
  _previewController = previewController;

  __weak QLPreviewController* weakPreviewController = previewController;
  [self.baseViewController
      presentViewController:previewController
                   animated:YES
                 completion:base::CallbackToBlock(base::BindOnce(
                                &DidFinishPresentingPreview,
                                weakPreviewController, weakSelf))];
}

#pragma mark - ARQuickLookMediatorDelegate

- (void)dismissUSDZPreview {
  QLPreviewController* previewController = _previewController;
  _previewController = nil;
  _delegate = nil;
  if (!previewController.beingPresented) {
    [previewController.presentingViewController
        dismissViewControllerAnimated:YES
                           completion:nil];
  }
}

#pragma mark - Private

// Notifies `_delegate` if `previewController` is still active, or dismisses it
// if it was invalidated mid-presentation.
- (void)previewPresented:(QLPreviewController*)previewController {
  if (previewController != _previewController) {
    [previewController.presentingViewController
        dismissViewControllerAnimated:NO
                           completion:nil];
    return;
  }
  [_delegate viewPresented];
}

- (void)previewDismissed {
  _previewController = nil;
  _delegate = nil;
}

@end
