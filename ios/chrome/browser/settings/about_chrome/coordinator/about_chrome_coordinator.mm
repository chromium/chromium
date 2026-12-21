// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/about_chrome/coordinator/about_chrome_coordinator.h"

#import "base/check_op.h"
#import "ios/chrome/browser/settings/about_chrome/coordinator/about_chrome_coordinator_delegate.h"
#import "ios/chrome/browser/settings/about_chrome/coordinator/about_chrome_mediator.h"
#import "ios/chrome/browser/settings/about_chrome/ui/about_chrome_table_view_controller.h"
#import "ios/chrome/browser/settings/about_chrome/ui/about_chrome_table_view_controller_presentation_delegate.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service_factory.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"

@interface AboutChromeCoordinator () <
    AboutChromeTableViewControllerPresentationDelegate>
@end

@implementation AboutChromeCoordinator {
  AboutChromeTableViewController* _viewController;
  AboutChromeMediator* _mediator;
}

@synthesize baseNavigationController = _baseNavigationController;

#pragma mark - Public

- (instancetype)initWithBaseNavigationController:
                    (UINavigationController*)navigationController
                                         browser:(Browser*)browser {
  self = [super initWithBaseViewController:navigationController
                                   browser:browser];
  if (self) {
    _baseNavigationController = navigationController;
  }
  return self;
}

#pragma mark - ChromeCoordinator

- (void)start {
  PasteboardService* pasteboardService =
      PasteboardServiceFactory::GetForProfile(self.profile);
  _mediator =
      [[AboutChromeMediator alloc] initWithPasteboardService:pasteboardService];

  _viewController = [[AboutChromeTableViewController alloc] init];
  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  _viewController.sceneHandler = HandlerForProtocol(dispatcher, SceneCommands);
  _viewController.snackbarHandler =
      HandlerForProtocol(dispatcher, SnackbarCommands);
  _viewController.mutator = _mediator;
  _viewController.presentationDelegate = self;

  [self.baseNavigationController pushViewController:_viewController
                                           animated:YES];
}

- (void)stop {
  _viewController.mutator = nil;
  _viewController.presentationDelegate = nil;
  _viewController = nil;

  [_mediator disconnect];
  _mediator = nil;
}

#pragma mark - AboutChromeTableViewControllerPresentationDelegate

- (void)aboutChromeTableViewControllerWasRemoved:
    (AboutChromeTableViewController*)controller {
  CHECK_EQ(_viewController, controller);
  [self.delegate aboutChromeCoordinatorViewControllerWasRemoved:self];
}

@end
