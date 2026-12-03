// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reader_mode/coordinator/reader_mode_coordinator.h"

#import "components/web_distiller/core/distilled_page_prefs.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/reader_mode/coordinator/reader_mode_mediator.h"
#import "ios/chrome/browser/reader_mode/coordinator/reader_mode_options_coordinator.h"
#import "ios/chrome/browser/reader_mode/ui/reader_mode_view_controller.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/page_action_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_commands.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_options_commands.h"
#import "ios/chrome/browser/web_distiller/model/distiller_service.h"
#import "ios/chrome/browser/web_distiller/model/distiller_service_factory.h"

@interface ReaderModeCoordinator () <ReaderModeOptionsCommands>
@end

@implementation ReaderModeCoordinator {
  ReaderModeViewController* _viewController;
  ReaderModeMediator* _mediator;
  ReaderModeOptionsCoordinator* _optionsCoordinator;
}

#pragma mark - Public

- (UIViewController*)viewController {
  return _viewController;
}

- (void)animateIn {
  [_viewController animateIn];
}

- (void)stopAnimated:(BOOL)animated completion:(ProceduralBlock)completion {
  [self.browser->GetCommandDispatcher() stopDispatchingToTarget:self];
  [self hideReaderModeOptions];

  // Disconnect mediator from model layer.
  [_mediator disconnect];
  _mediator = nil;
  [_viewController invalidateOverscrollActions];
  ReaderModeViewController* viewController = _viewController;
  _viewController = nil;

  if (animated && viewController) {
    [viewController animateOutWithCompletion:completion];
  } else if (completion) {
    completion();
  }
}

#pragma mark - ChromeCoordinator

- (void)start {
  _viewController = [[ReaderModeViewController alloc] init];
  _viewController.overscrollDelegate = self.overscrollDelegate;
  _viewController.readerModeHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), ReaderModeCommands);
  _viewController.delegate = self;
  ProfileIOS* profile = self.browser->GetProfile();
  GeminiService* geminiService = GeminiServiceFactory::GetForProfile(profile);
  DistillerService* distiller_service =
      DistillerServiceFactory::GetForProfile(self.browser->GetProfile());
  web_distiller::DistilledPagePrefs* distilledPagePrefs =
      distiller_service ? distiller_service->GetDistilledPagePrefs() : nullptr;
  _mediator = [[ReaderModeMediator alloc]
      initWithWebStateList:self.browser->GetWebStateList()
             geminiService:geminiService
        distilledPagePrefs:distilledPagePrefs];
  _mediator.consumer = _viewController;
  _viewController.mutator = _mediator;
  // Start handling Reader mode options commands.
  [self.browser->GetCommandDispatcher()
      startDispatchingToTarget:self
                   forProtocol:@protocol(ReaderModeOptionsCommands)];
}

- (void)stop {
  [self stopAnimated:NO completion:nil];
}

#pragma mark - ReaderModeViewControllerDelegate

- (void)readerModeViewControllerAnimationDidComplete:
    (ReaderModeViewController*)controller {
  [self.delegate readerModeCoordinatorAnimationDidComplete:self];
}

#pragma mark - ReaderModeOptionsCommands

- (void)showReaderModeOptions {
  if (_optionsCoordinator) {
    // If the Reader mode options UI is already presented then there is nothing
    // to do.
    return;
  }
  _optionsCoordinator = [[ReaderModeOptionsCoordinator alloc]
      initWithBaseViewController:_viewController
                         browser:self.browser];
  [_optionsCoordinator start];
}

- (void)hideReaderModeOptions {
  if (!_optionsCoordinator) {
    // If the Reader mode options UI is already dismissed then there is nothing
    // to do.
    return;
  }
  [_optionsCoordinator stop];
  _optionsCoordinator = nil;
}

@end
