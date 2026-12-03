// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_coordinator.h"

#import <Availability.h>

#import "base/check.h"
#import "components/search_engines/template_url_service.h"
#import "ios/chrome/browser/aim/model/ios_chrome_aim_eligibility_service_factory.h"
#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_mediator.h"
#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_view_controller.h"
#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_view_controller_delegate.h"
#import "ios/chrome/browser/browser_content/ui_bundled/browser_edit_menu_handler.h"
#import "ios/chrome/browser/browser_content/ui_bundled/edit_menu_alert_delegate.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_browser_agent.h"
#import "ios/chrome/browser/composebox/model/ios_contextual_search_service_factory.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_edit_menu_builder.h"
#import "ios/chrome/browser/enterprise/data_protection/public/features.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller.h"
#import "ios/chrome/browser/intelligence/explain_with_gemini/coordinator/explain_with_gemini_mediator.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/link_to_text/model/link_to_text_payload.h"
#import "ios/chrome/browser/link_to_text/ui_bundled/link_to_text_mediator.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter.h"
#import "ios/chrome/browser/overlays/ui_bundled/overlay_container_coordinator.h"
#import "ios/chrome/browser/partial_translate/ui_bundled/partial_translate_mediator.h"
#import "ios/chrome/browser/reader_mode/coordinator/reader_mode_blur_overlay_coordinator.h"
#import "ios/chrome/browser/reader_mode/coordinator/reader_mode_coordinator.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent_delegate.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/search_with/ui_bundled/search_with_mediator.h"
#import "ios/chrome/browser/shared/coordinator/alert/alert_coordinator.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/activity_service_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/web/common/features.h"
#import "url/gurl.h"

@interface BrowserContentCoordinator () <BrowserContentViewControllerDelegate,
                                         EditMenuAlertDelegate,
                                         ReaderModeBrowserAgentDelegate,
                                         ReaderModeCoordinatorDelegate>

// Redefine property as readwrite.
@property(nonatomic, strong, readwrite)
    BrowserContentViewController* viewController;

@end

@implementation BrowserContentCoordinator {
  // Whether the coordinator is started.
  BOOL _started;
  // Coordinator used to present alerts to the user.
  AlertCoordinator* _alertCoordinator;
  // The mediator used for the Search With feature.
  SearchWithMediator* _searchWithMediator;
  // The overlay container coordinator for OverlayModality::kWebContentArea.
  OverlayContainerCoordinator* _webContentAreaOverlayContainerCoordinator;
  // The overlay container coordinator for OverlayModality::kWatermark.
  OverlayContainerCoordinator* _watermarkOverlayContainerCoordinator;
  // The mediator used for the Partial Translate feature.
  PartialTranslateMediator* _partialTranslateMediator;
  // The mediator used to configure the BrowserContentConsumer.
  BrowserContentMediator* _mediator;
  // The mediator used for the Link to Text feature.
  LinkToTextMediator* _linkToTextMediator;
  // The mediator used for the Explain With Gemini feature.
  ExplainWithGeminiMediator* _explainWithGeminiMediator;
  // The builder for updating the edit menu according to enterprise Data
  // Controls.
  DataControlsEditMenuBuilder* _dataControlsEditMenuBuilder;
  // The handler for the edit menu.
  BrowserEditMenuHandler* _browserEditMenuHandler;
  // Coordinator to display a web page in Reader Mode UI.
  ReaderModeCoordinator* _readerModeCoordinator;
  // Coordinator for the Reader Mode blur overlay.
  ReaderModeBlurOverlayCoordinator* _readerModeBlurOverlayCoordinator;
}

#pragma mark - ChromeCoordinator

- (void)start {
  if (_started) {
    return;
  }
  _started = YES;
  DCHECK(self.browser);
  DCHECK(!_viewController);
  Browser* browser = self.browser;
  WebStateList* webStateList = browser->GetWebStateList();
  ProfileIOS* profile = browser->GetProfile();
  BOOL incognito = profile->IsOffTheRecord();
  self.viewController = [[BrowserContentViewController alloc] init];
  self.viewController.delegate = self;

  _webContentAreaOverlayContainerCoordinator =
      [[OverlayContainerCoordinator alloc]
          initWithBaseViewController:self.viewController
                             browser:browser
                            modality:OverlayModality::kWebContentArea];

  _linkToTextMediator = [[LinkToTextMediator alloc] init];
  _linkToTextMediator.alertDelegate = self;
  _linkToTextMediator.activityServiceHandler = HandlerForProtocol(
      browser->GetCommandDispatcher(), ActivityServiceCommands);

  _browserEditMenuHandler = [[BrowserEditMenuHandler alloc] init];
  _browserEditMenuHandler.linkToTextDelegate = _linkToTextMediator;

  PrefService* prefService = profile->GetOriginalProfile()->GetPrefs();
  FullscreenController* fullscreenController =
      FullscreenController::FromBrowser(self.browser);

  _partialTranslateMediator = [[PartialTranslateMediator alloc]
      initWithBaseViewController:self.viewController
                     prefService:prefService
            fullscreenController:fullscreenController
                       incognito:incognito];
  _partialTranslateMediator.alertDelegate = self;
  CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
  id<BrowserCoordinatorCommands> browserCommandsHandler =
      HandlerForProtocol(dispatcher, BrowserCoordinatorCommands);
  _partialTranslateMediator.browserHandler = browserCommandsHandler;
  _browserEditMenuHandler.partialTranslateDelegate = _partialTranslateMediator;

  TemplateURLService* templateURLService =
      ios::TemplateURLServiceFactory::GetForProfile(profile);
  AimEligibilityService* aimEligibilityService =
      IOSChromeAimEligibilityServiceFactory::GetForProfile(profile);
  CobrowseBrowserAgent* cobrowseBrowserAgent =
      CobrowseBrowserAgent::FromBrowser(browser);
  contextual_search::ContextualSearchService* contextualSearchService =
      ContextualSearchServiceFactory::GetForProfile(profile);
  _searchWithMediator = [[SearchWithMediator alloc]
      initWithTemplateURLService:templateURLService
           aimEligibilityService:aimEligibilityService
            cobrowseBrowserAgent:cobrowseBrowserAgent
         contextualSearchService:contextualSearchService
                     prefService:profile->GetPrefs()
                       incognito:incognito];

  id<SceneCommands> sceneHandler =
      HandlerForProtocol(dispatcher, SceneCommands);

  _searchWithMediator.sceneHandler = sceneHandler;
  _browserEditMenuHandler.searchWithDelegate = _searchWithMediator;

  _dataControlsEditMenuBuilder = [[DataControlsEditMenuBuilder alloc] init];
  _browserEditMenuHandler.dataControlsDelegate = _dataControlsEditMenuBuilder;

  // Only add Explain with Gemini if Gemini for this user is enabled.
  if (IsPageActionMenuEnabled() &&
      ExplainGeminiEditMenuPosition() !=
          PositionForExplainGeminiEditMenu::kDisabled &&
      !incognito) {
    _explainWithGeminiMediator = [[ExplainWithGeminiMediator alloc]
        initWithIdentityManager:IdentityManagerFactory::GetForProfile(profile)
                    authService:AuthenticationServiceFactory::GetForProfile(
                                    profile)];

    _explainWithGeminiMediator.sceneHandler = sceneHandler;
    _explainWithGeminiMediator.geminiHandler =
        HandlerForProtocol(dispatcher, GeminiCommands);
    _explainWithGeminiMediator.baseViewController = _viewController;
    _browserEditMenuHandler.explainWithGeminiDelegate =
        _explainWithGeminiMediator;
  }

  // TODO(crbug.com/558675744): Add an observer to observe the enterprise policy
  // and only initiate the `watermarkOverlayContainerCoordinator` if the policy
  // is enabled.
  if (IsEnableEnterpriseWatermarkingIOS()) {
    _watermarkOverlayContainerCoordinator = [[OverlayContainerCoordinator alloc]
        initWithBaseViewController:self.viewController
                           browser:browser
                          modality:OverlayModality::kWatermark];
    [_watermarkOverlayContainerCoordinator start];
  }

  [_webContentAreaOverlayContainerCoordinator start];
  self.viewController.webContentsOverlayContainerViewController =
      _webContentAreaOverlayContainerCoordinator.viewController;
  OverlayPresenter* overlayPresenter =
      OverlayPresenter::FromBrowser(browser, OverlayModality::kWebContentArea);
  _mediator =
      [[BrowserContentMediator alloc] initWithWebStateList:webStateList
                            webContentAreaOverlayPresenter:overlayPresenter];
  _mediator.consumer = self.viewController;

  ReaderModeBrowserAgent* readerModeBrowserAgent =
      ReaderModeBrowserAgent::FromBrowser(browser);
  if (readerModeBrowserAgent) {
    readerModeBrowserAgent->SetDelegate(self);
  }

  [super start];
}

- (void)stop {
  if (!_started) {
    return;
  }
  [self dismissAlertCoordinator];
  _started = NO;
  ReaderModeBrowserAgent* readerModeBrowserAgent =
      ReaderModeBrowserAgent::FromBrowser(self.browser);
  if (readerModeBrowserAgent) {
    readerModeBrowserAgent->SetDelegate(nil);
  }
  [self hideReaderModeBlurOverlay];
  self.viewController.readerModeViewController = nil;
  [_readerModeCoordinator stop];
  _readerModeCoordinator = nil;
  [_webContentAreaOverlayContainerCoordinator stop];
  [_watermarkOverlayContainerCoordinator stop];
  [_partialTranslateMediator shutdown];
  [_searchWithMediator shutdown];
  self.viewController = nil;
  _mediator = nil;
  _linkToTextMediator = nil;
  _partialTranslateMediator = nil;
  _searchWithMediator = nil;
  [super stop];
}

#pragma mark - Public

- (id<EditMenuBuilder>)editMenuBuilder {
  return _browserEditMenuHandler;
}

- (void)showReaderModeBlurOverlay:(ProceduralBlock)completion {
  if (_readerModeBlurOverlayCoordinator) {
    if (completion) {
      completion();
    }
    return;
  }
  _readerModeBlurOverlayCoordinator = [[ReaderModeBlurOverlayCoordinator alloc]
      initWithBaseViewController:nil
                         browser:self.browser];
  [_readerModeBlurOverlayCoordinator start];
  self.viewController.readerModeBlurOverlayViewController =
      _readerModeBlurOverlayCoordinator.viewController;
  [_readerModeBlurOverlayCoordinator animateInWithCompletion:completion];
}

- (void)hideReaderModeBlurOverlay {
  self.viewController.readerModeBlurOverlayViewController = nil;
  [_readerModeBlurOverlayCoordinator stop];
  _readerModeBlurOverlayCoordinator = nil;
}

#pragma mark - ReaderModeBrowserAgentDelegate

- (void)readerModeBrowserAgent:(ReaderModeBrowserAgent*)browserAgent
           showContentAnimated:(BOOL)animated {
  if (_readerModeCoordinator) {
    return;
  }
  _readerModeCoordinator =
      [[ReaderModeCoordinator alloc] initWithBaseViewController:nil
                                                        browser:self.browser];
  _readerModeCoordinator.delegate = self;
  _readerModeCoordinator.overscrollDelegate = self.overscrollDelegate;
  [_readerModeCoordinator start];
  self.viewController.readerModeViewController =
      _readerModeCoordinator.viewController;
  if (animated) {
    [_readerModeCoordinator animateIn];
  }
}

- (void)readerModeBrowserAgent:(ReaderModeBrowserAgent*)browserAgent
           hideContentAnimated:(BOOL)animated {
  if (!_readerModeCoordinator) {
    return;
  }
  __weak __typeof(self) weakSelf = self;
  __weak UIViewController* weakViewController =
      _readerModeCoordinator.viewController;
  [_readerModeCoordinator
      stopAnimated:animated
        completion:^{
          [weakSelf detachReaderModeViewController:weakViewController];
        }];
  _readerModeCoordinator = nil;
}

#pragma mark - ReaderModeCoordinatorDelegate

- (void)readerModeCoordinatorAnimationDidComplete:
    (ReaderModeCoordinator*)coordinator {
  [self hideReaderModeBlurOverlay];
}

#pragma mark - EditMenuAlertDelegate

- (void)showAlertWithTitle:(NSString*)title
                   message:(NSString*)message
                   actions:(NSArray<EditMenuAlertDelegateAction*>*)actions {
  _alertCoordinator =
      [[AlertCoordinator alloc] initWithBaseViewController:self.viewController
                                                   browser:self.browser
                                                     title:title
                                                   message:message];
  __weak BrowserContentCoordinator* weakSelf = self;
  for (EditMenuAlertDelegateAction* action in actions) {
    [_alertCoordinator addItemWithTitle:action.title
                                 action:^{
                                   action.action();
                                   [weakSelf dismissAlertCoordinator];
                                 }
                                  style:action.style
                              preferred:action.preferred
                                enabled:YES];
  }
  [_alertCoordinator start];
}

#pragma mark - BrowserContentViewControllerDelegate

- (void)browserContentViewController:(BrowserContentViewController*)controller
       didTriggerEditMenuWithBuilder:(id<UIMenuBuilder>)builder {
  CHECK(base::FeatureList::IsEnabled(
      web::features::kRestoreWKWebViewEditMenuHandler));
  web::WebState* webState =
      self.browser->GetWebStateList()->GetActiveWebState();
  if (!webState) {
    return;
  }
  // Check if there is an alternate webState.
  ReaderModeTabHelper* readerModeTabHelper =
      ReaderModeTabHelper::FromWebState(webState);
  if (readerModeTabHelper) {
    webState = readerModeTabHelper->GetReaderModeWebState() ?: webState;
  }
  [_browserEditMenuHandler buildEditMenuWithBuilder:builder
                                         inWebState:webState];
}

#pragma mark - Private methods

- (void)dismissAlertCoordinator {
  [_alertCoordinator stop];
  _alertCoordinator = nil;
}

// Clears `viewController` from `BrowserContentViewController` if it is still
// the active Reader Mode view controller.
- (void)detachReaderModeViewController:(UIViewController*)viewController {
  if (self.viewController.readerModeViewController == viewController) {
    self.viewController.readerModeViewController = nil;
  }
}

@end
