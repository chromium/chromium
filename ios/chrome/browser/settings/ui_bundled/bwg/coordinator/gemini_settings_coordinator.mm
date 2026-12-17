// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_settings_coordinator.h"

#import "base/apple/foundation_util.h"
#import "base/check_op.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_auto_browse_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_settings_mediator.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_suggestions_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/ui/gemini_settings_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/utils/gemini_settings_metrics.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_navigation_controller.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_utils.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"

@interface GeminiSettingsCoordinator () <
    GeminiAutoBrowseCoordinatorDelegate,
    GeminiSettingsDismissalDelegate,
    GeminiSettingsViewControllerPresentationDelegate,
    GeminiSuggestionsCoordinatorDelegate>
@end

@implementation GeminiSettingsCoordinator {
  // View controller presented by this coordinator.
  GeminiSettingsViewController* _viewController;
  // Mediator used by this coordinator.
  GeminiSettingsMediator* _mediator;
  // Coordinator for the Gemini Suggestions settings page.
  GeminiSuggestionsCoordinator* _suggestionsCoordinator;
  // Coordinator for the Gemini Auto Browse settings page.
  GeminiAutoBrowseCoordinator* _autoBrowseCoordinator;
}

@synthesize baseNavigationController = _baseNavigationController;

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
  CommandDispatcher* commandDispatcher = self.browser->GetCommandDispatcher();
  _mediator = [[GeminiSettingsMediator alloc]
      initWithAuthService:AuthenticationServiceFactory::GetForProfile(
                              self.profile)
              prefService:self.profile->GetPrefs()
          identityManager:IdentityManagerFactory::GetForProfile(self.profile)];
  _mediator.sceneHandler = HandlerForProtocol(commandDispatcher, SceneCommands);

  _viewController = [[GeminiSettingsViewController alloc]
      initWithStyle:ChromeTableViewStyle()];
  _viewController.mutator = _mediator;
  _viewController.geminiSettingsDismissalDelegate = self;
  _viewController.presentationDelegate = self;
  _mediator.consumer = _viewController;

  [self.baseNavigationController pushViewController:_viewController
                                           animated:YES];
}

- (void)stop {
  [self stopAutoBrowseCoordinator];
  [_suggestionsCoordinator stop];
  _suggestionsCoordinator.delegate = nil;
  _suggestionsCoordinator = nil;
  _mediator.consumer = nil;
  [_mediator disconnect];
  _mediator = nil;
  _viewController.mutator = nil;
  _viewController.geminiSettingsDismissalDelegate = nil;
  _viewController.presentationDelegate = nil;
  _viewController = nil;
}

#pragma mark - GeminiSettingsViewControllerPresentationDelegate

- (void)geminiSettingsViewControllerWasRemoved:
    (GeminiSettingsViewController*)controller {
  CHECK_EQ(_viewController, controller);
  [self.delegate geminiSettingsCoordinatorViewControllerWasRemoved:self];
}

- (void)geminiSettingsViewControllerDidSelectSuggestions:
    (GeminiSettingsViewController*)controller {
  CHECK_EQ(_viewController, controller);
  [_suggestionsCoordinator stop];
  _suggestionsCoordinator = [[GeminiSuggestionsCoordinator alloc]
      initWithBaseNavigationController:self.baseNavigationController
                               browser:self.browser
                            entryPoint:IOSGeminiSuggestionsSettingsEntryPoint::
                                           kGeminiSettings];
  _suggestionsCoordinator.delegate = self;
  [_suggestionsCoordinator start];
}

- (void)geminiSettingsViewControllerDidSelectAutoBrowse:
    (GeminiSettingsViewController*)controller {
  CHECK_EQ(_viewController, controller);
  if (_autoBrowseCoordinator) {
    return;
  }
  _autoBrowseCoordinator = [[GeminiAutoBrowseCoordinator alloc]
      initWithBaseNavigationController:self.baseNavigationController
                               browser:self.browser
                            entryPoint:IOSGeminiAutoBrowseSettingsEntryPoint::
                                           kGeminiSettings];
  _autoBrowseCoordinator.delegate = self;
  [_autoBrowseCoordinator start];
}

#pragma mark - GeminiAutoBrowseCoordinatorDelegate

- (void)geminiAutoBrowseCoordinatorViewControllerWasRemoved:
    (GeminiAutoBrowseCoordinator*)coordinator {
  CHECK_EQ(_autoBrowseCoordinator, coordinator);
  [self stopAutoBrowseCoordinator];
}

#pragma mark - Private

// Stops and clears the Auto Browse child coordinator, if active.
- (void)stopAutoBrowseCoordinator {
  [_autoBrowseCoordinator stop];
  _autoBrowseCoordinator.delegate = nil;
  _autoBrowseCoordinator = nil;
}

#pragma mark - GeminiSuggestionsCoordinatorDelegate

- (void)geminiSuggestionsCoordinatorViewControllerWasRemoved:
    (GeminiSuggestionsCoordinator*)coordinator {
  CHECK_EQ(_suggestionsCoordinator, coordinator);
  [_suggestionsCoordinator stop];
  _suggestionsCoordinator.delegate = nil;
  _suggestionsCoordinator = nil;
}

#pragma mark - GeminiSettingsDismissalDelegate

- (void)settingsViewControllerDidRequestDismissal:
    (UIViewController*)viewController {
  SettingsNavigationController* settingsNav =
      base::apple::ObjCCast<SettingsNavigationController>(
          self.baseNavigationController);
  [settingsNav closeSettings];
}

@end
