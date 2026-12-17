// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_auto_browse_coordinator.h"

#import "base/check_op.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_settings_mediator.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/ui/gemini_auto_browse_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/utils/gemini_settings_metrics.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_utils.h"

@interface GeminiAutoBrowseCoordinator () <
    GeminiAutoBrowseViewControllerPresentationDelegate>
@end

@implementation GeminiAutoBrowseCoordinator {
  // View controller presented by this coordinator.
  GeminiAutoBrowseViewController* _viewController;
  // Mediator used by this coordinator.
  GeminiSettingsMediator* _mediator;
  // Surface from which the Gemini Auto Browse settings page was opened.
  IOSGeminiAutoBrowseSettingsEntryPoint _entryPoint;
}

@synthesize baseNavigationController = _baseNavigationController;

- (instancetype)
    initWithBaseNavigationController:
        (UINavigationController*)navigationController
                             browser:(Browser*)browser
                          entryPoint:(IOSGeminiAutoBrowseSettingsEntryPoint)
                                         entryPoint {
  self = [super initWithBaseViewController:navigationController
                                   browser:browser];
  if (self) {
    _baseNavigationController = navigationController;
    _entryPoint = entryPoint;
  }
  return self;
}

#pragma mark - ChromeCoordinator

- (void)start {
  RecordGeminiAutoBrowseSettingsOpened(_entryPoint);
  CommandDispatcher* commandDispatcher = self.browser->GetCommandDispatcher();
  _mediator = [[GeminiSettingsMediator alloc]
      initWithPrefService:self.profile->GetPrefs()];
  _mediator.sceneHandler = HandlerForProtocol(commandDispatcher, SceneCommands);

  _viewController = [[GeminiAutoBrowseViewController alloc]
      initWithStyle:ChromeTableViewStyle()];
  _viewController.mutator = _mediator;
  _viewController.presentationDelegate = self;
  _mediator.autoBrowseConsumer = _viewController;

  [self.baseNavigationController pushViewController:_viewController
                                           animated:YES];
}

- (void)stop {
  _mediator.autoBrowseConsumer = nil;
  [_mediator disconnect];
  _mediator = nil;
  _viewController.mutator = nil;
  _viewController.presentationDelegate = nil;
  _viewController = nil;
}

#pragma mark - GeminiAutoBrowseViewControllerPresentationDelegate

- (void)geminiAutoBrowseViewControllerWasRemoved:
    (GeminiAutoBrowseViewController*)controller {
  CHECK_EQ(_viewController, controller);
  [self.delegate geminiAutoBrowseCoordinatorViewControllerWasRemoved:self];
}

@end
