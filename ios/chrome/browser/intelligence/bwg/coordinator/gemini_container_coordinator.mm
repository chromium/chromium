// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_coordinator.h"

#import <set>
#import <utility>
#import <vector>

#import "base/barrier_closure.h"
#import "base/cancelable_callback.h"
#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/weak_ptr.h"
#import "base/not_fatal_until.h"
#import "base/task/bind_post_task.h"
#import "ios/chrome/browser/assistant/coordinator/assistant_container_commands.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/intelligence/actor/coordinator/actuation_worklog_coordinator.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actuation_header_source.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_confirmation_card_view_provider.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_header_manager.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_mediator.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_mediator_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_snackbar_manager.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_inline_worklog_view_provider.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_web_modal_coordinator.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_session_metrics_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_browser_agent.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_custom_ui_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_gateway_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_page_state_change_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_session_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_startup_configuration.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_task_approval_handler.h"
#import "ios/chrome/browser/intelligence/bwg/ui/gemini_container_view_controller.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/zero_state_suggestions/ui/gemini_zero_state_view_controller.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"

@interface GeminiContainerCoordinator () <GeminiContainerMediatorDelegate,
                                          GeminiWebModalCoordinatorDelegate>
@end

@implementation GeminiContainerCoordinator {
  // The view controller displaying the Gemini content.
  GeminiContainerViewController* _viewController;
  // Command dispatcher handler to manage the assistant container.
  __weak id<AssistantContainerCommands> _containerHandler;
  // Mediator for the Gemini container.
  GeminiContainerMediator* _mediator;
  // Manager for the container's native header.
  GeminiContainerHeaderManager* _headerManager;
  // Header source for the active actuation task.
  GeminiActuationHeaderSource* _actuationHeaderSource;
  // Manager for Chrome-presented snackbars in the container flow.
  GeminiContainerSnackbarManager* _snackbarManager;
  // Manager for tracking and recording Gemini session metrics.
  GeminiSessionMetricsManager* _sessionMetricsManager;
  // The zero-state suggestions view controller.
  GeminiZeroStateViewController* _geminiZeroStateViewController;
  // Child coordinator managing the actuation worklog.
  ActuationWorklogCoordinator* _actuationWorklogCoordinator;
  // Renders the worklog of agent tasks inside Gemini responses.
  GeminiInlineWorklogViewProvider* _inlineWorklogViewProvider;
  // Renders the start-task confirmation cards inside Gemini responses.
  GeminiConfirmationCardViewProvider* _confirmationCardViewProvider;
  // Child coordinator presenting a URL in a web modal over the container.
  GeminiWebModalCoordinator* _webModalCoordinator;
  // Cancelable callback for starting the container once other windows dismiss
  // their Gemini sessions.
  base::CancelableOnceClosure _pendingStartContainer;
}

// Starts the Gemini session. When presenting a new container, the async
// presentation flow is:
// `start` -> `[_mediator prepareForPresentation]` (waits for page context when
// auto-submitting) -> `geminiContainerMediatorReadyForPresentation:` ->
// `dismissGeminiFromOtherWindowsWithCompletion:` -> `startContainer` ->
// `[_mediator didPresentContainer]`.
- (void)start {
  CHECK(_startupState, base::NotFatalUntil::M160);
  if (!_sessionMetricsManager) {
    _sessionMetricsManager = [[GeminiSessionMetricsManager alloc] init];
  }
  GeminiBrowserAgent* geminiBrowserAgent =
      GeminiBrowserAgent::FromBrowser(self.browser);
  // TODO(crbug.com/571095367): Move source of truth back to coordinator.
  if (geminiBrowserAgent && geminiBrowserAgent->is_floaty_invoked()) {
    CHECK(_mediator, base::NotFatalUntil::M160);
    [_mediator updateWithStartupState:_startupState];
    return;
  }

  [_sessionMetricsManager geminiWillStart];

  // `start` may be called again while a previous presentation is still pending
  // (in `prepareForPresentation` or waiting for other windows to dismiss). In
  // that case, cancel any pending container presentation, reuse `_mediator`,
  // update its `startupState`, and let `prepareForPresentation` cancel any
  // ongoing preparation.
  _pendingStartContainer.Cancel();
  if (!_mediator) {
    [self createMediator];
  }

  _mediator.startupState = _startupState;
  [_mediator prepareForPresentation];
}

- (void)dismissWithCompletion:(void (^)(void))completion {
  _pendingStartContainer.Cancel();
  [_containerHandler dismissAssistantContainerAnimated:YES
                                            completion:completion];
}

- (void)forceDismiss {
  // Stop before dismissing so teardown (including `ResetGemini()`) finishes
  // before any queued dismissal completion runs synchronously. Passing a nil
  // completion preserves any previously queued completion (e.g., cross-window
  // barriers).
  id<AssistantContainerCommands> containerHandler = _containerHandler;
  [self stop];
  [containerHandler dismissAssistantContainerAnimated:NO completion:nil];
}

- (void)minimize {
  [self dismissWebModal];
  [_containerHandler
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized];
}

- (void)stop {
  _pendingStartContainer.Cancel();
  if (self.browser) {
    if (GeminiBrowserAgent* geminiBrowserAgent =
            GeminiBrowserAgent::FromBrowser(self.browser)) {
      geminiBrowserAgent->SetContainerInvoked(false);
    }
  }
  // Disconnect before stopping `_actuationHeaderSource` so detaching from the
  // task does not push a fallback header to `_viewController` during teardown.
  [_headerManager disconnect];
  _headerManager = nil;
  if (IsGeminiActorEnabled()) {
    [_containerHandler setAssistantContainerMinimizedDetentHeight:
                           kAssistantContainerMinimizedDetentHeight];
    [_actuationHeaderSource stopObservingDataSource];
    _actuationHeaderSource = nil;
    [_actuationWorklogCoordinator stop];
    _actuationWorklogCoordinator = nil;
    // Nil if stopped before `-startContainer`. Removing a nil provider crashes.
    if (_inlineWorklogViewProvider) {
      // On close, the store manager disconnects its store without notifying
      // its observers, so the running task's view is unbound here.
      [_inlineWorklogViewProvider stopObservingDataSource];
      [_mediator.gatewayManager.customUIHandler
          removeViewProvider:_inlineWorklogViewProvider];
      _inlineWorklogViewProvider = nil;
    }
    if (_confirmationCardViewProvider) {
      _confirmationCardViewProvider.delegate = nil;
      [_mediator.gatewayManager.customUIHandler
          removeViewProvider:_confirmationCardViewProvider];
      _confirmationCardViewProvider = nil;
    }
  }
  [self dismissWebModal];
  [_mediator disconnect];
  _mediator = nil;
  [_snackbarManager disconnect];
  _snackbarManager = nil;
  _sessionMetricsManager = nil;
  _viewController = nil;
  _containerHandler = nil;
  _geminiZeroStateViewController = nil;
  _startupState = nil;
}

- (void)showWebModalForURL:(const GURL&)URL {
  if (_webModalCoordinator) {
    return;
  }
  _webModalCoordinator = [[GeminiWebModalCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                             URL:URL];
  _webModalCoordinator.delegate = self;
  [_webModalCoordinator start];
}

#pragma mark - GeminiWebModalCoordinatorDelegate

- (void)geminiWebModalCoordinatorDidDismiss:
    (GeminiWebModalCoordinator*)coordinator {
  CHECK_EQ(_webModalCoordinator, coordinator);
  [self dismissWebModal];
}

#pragma mark - GeminiContainerMediatorDelegate

- (void)geminiContainerMediatorReadyForPresentation:
    (GeminiContainerMediator*)mediator {
  __weak __typeof(self) weakSelf = self;
  _pendingStartContainer.Reset(base::BindOnce(
      [](__typeof(self) strongSelf) { [strongSelf startContainer]; },
      weakSelf));
  [self dismissGeminiFromOtherWindowsWithCompletion:_pendingStartContainer
                                                        .callback()];
}

- (void)geminiContainerMediator:(GeminiContainerMediator*)mediator
    didStartActuationTaskWithDataSource:(id<ActorTaskDataSource>)dataSource
                          actionHandler:
                              (id<ActorTaskActionHandler>)actionHandler {
  [_actuationHeaderSource startObservingDataSource:dataSource
                                     actionHandler:actionHandler];
  [_actuationWorklogCoordinator startObservingDataSource:dataSource
                                           actionHandler:actionHandler];
  [_inlineWorklogViewProvider startObservingDataSource:dataSource];
}

- (void)geminiContainerMediatorDidStopActuationTask:
    (GeminiContainerMediator*)mediator {
  [_actuationHeaderSource stopObservingDataSource];
  [_actuationWorklogCoordinator stopObservingDataSource];
  [_inlineWorklogViewProvider stopObservingDataSource];
}

#pragma mark - Private

// Creates and configures `_mediator`.
- (void)createMediator {
  actor::ActorService* actorService = nullptr;
  if (IsGeminiActorEnabled()) {
    actorService =
        actor::ActorServiceFactory::GetForProfile(self.browser->GetProfile());
    _actuationHeaderSource = [[GeminiActuationHeaderSource alloc] init];
  }
  _headerManager = [[GeminiContainerHeaderManager alloc]
      initWithActuationHeaderSource:_actuationHeaderSource];

  GeminiBrowserAgent* geminiBrowserAgent =
      GeminiBrowserAgent::FromBrowser(self.browser);
  AuthenticationService* authService =
      AuthenticationServiceFactory::GetForProfile(self.profile);
  _snackbarManager =
      [[GeminiContainerSnackbarManager alloc] initWithBrowser:self.browser
                                        authenticationService:authService];
  // TODO(crbug.com/535579970): After bottom sheet migration, the startup state
  // can be added to the init params.
  // TODO(crbug.com/571295640): Don't pass the browser instance to mediator.
  _mediator = [[GeminiContainerMediator alloc]
            initWithBrowser:self.browser
               actorService:actorService
      authenticationService:authService
               eventHandler:geminiBrowserAgent
          sharedTabsManager:geminiBrowserAgent
                                ? geminiBrowserAgent->GetSharedTabsManager()
                                : nullptr
      sessionMetricsManager:_sessionMetricsManager];
  _mediator.delegate = self;
  _mediator.headerManager = _headerManager;
  _mediator.snackbarManager = _snackbarManager;
  // TODO(crbug.com/537730178): Delegate the permission prompt request up to
  // a delegate protocol implemented by GeminiContainerCoordinator, which will
  // present the UIAlertController using its own baseViewController.
  [_mediator.gatewayManager.pageStateChangeHandler
      setBaseViewController:self.baseViewController];

  [self setSessionCommandHandlers];
}

// Starts and presents the Gemini container.
- (void)startContainer {
  ActuationWorklogViewController* worklogViewController = nil;
  ActuationInterventionViewController* interventionViewController = nil;
  if (IsGeminiActorEnabled()) {
    _actuationWorklogCoordinator = [[ActuationWorklogCoordinator alloc]
        initWithBaseViewController:self.baseViewController
                           browser:self.browser];
    [_actuationWorklogCoordinator start];
    worklogViewController = _actuationWorklogCoordinator.viewController;
    interventionViewController =
        _actuationWorklogCoordinator.interventionViewController;
    GeminiGatewayManager* gatewayManager = _mediator.gatewayManager;
    GeminiCustomUIHandler* customUIHandler = gatewayManager.customUIHandler;
    // The SDK decides whether Chrome renders a block when the block is first
    // shown, so the provider must be in place before the first response.
    _inlineWorklogViewProvider = [[GeminiInlineWorklogViewProvider alloc]
        initWithSuggestionsPresenter:_actuationWorklogCoordinator];
    [customUIHandler addViewProvider:_inlineWorklogViewProvider];
    _confirmationCardViewProvider =
        [[GeminiConfirmationCardViewProvider alloc] init];
    _confirmationCardViewProvider.delegate = gatewayManager.taskApprovalHandler;
    if (GeminiBrowserAgent* geminiBrowserAgent =
            GeminiBrowserAgent::FromBrowser(self.browser)) {
      _confirmationCardViewProvider.linkOpeningHandler =
          geminiBrowserAgent->GetLinkOpeningHandler();
    }
    [customUIHandler addViewProvider:_confirmationCardViewProvider];
  }

  _viewController = [[GeminiContainerViewController alloc]
      initWithWorklogViewController:worklogViewController
         interventionViewController:interventionViewController];
  _viewController.mutator = _mediator;
  _mediator.consumer = _viewController;
  _headerManager.consumer = _viewController;

  // Initialize and attach GeminiZeroStateViewController.
  _geminiZeroStateViewController = [[GeminiZeroStateViewController alloc] init];
  _geminiZeroStateViewController.mutator = _mediator;
  _viewController.zeroStateViewController = _geminiZeroStateViewController;
  _mediator.zeroStateConsumer = _geminiZeroStateViewController;

  [_containerHandler showAssistantContainerWithContent:_viewController
                                              delegate:_mediator];
  if (GeminiBrowserAgent* geminiBrowserAgent =
          GeminiBrowserAgent::FromBrowser(self.browser)) {
    geminiBrowserAgent->SetContainerInvoked(true);
  }

  // After container is presenting mediator will proceed to set properties such
  // as detent which only work after the assistant container is presenting.
  [_mediator didPresentContainer];
  [_sessionMetricsManager geminiStarted:_startupState.isFirstSession];
}

// Configures the command handlers on `_mediator` and its session handler.
- (void)setSessionCommandHandlers {
  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  _mediator.gatewayManager.sessionHandler.settingsHandler =
      HandlerForProtocol(dispatcher, SettingsCommands);
  id<GeminiCommands> geminiHandler =
      HandlerForProtocol(dispatcher, GeminiCommands);
  _mediator.gatewayManager.sessionHandler.geminiHandler = geminiHandler;
  _mediator.geminiHandler = geminiHandler;

  _containerHandler = HandlerForProtocol(self.browser->GetCommandDispatcher(),
                                         AssistantContainerCommands);
  _mediator.containerHandler = _containerHandler;
  _actuationHeaderSource.containerHandler = _containerHandler;

  _mediator.fullscreenHandler =
      HandlerForProtocol(dispatcher, FullscreenCommands);
  id<SnackbarCommands> snackbarHandler =
      HandlerForProtocol(dispatcher, SnackbarCommands);
  _mediator.gatewayManager.sessionHandler.snackbarHandler = snackbarHandler;
  _mediator.snackbarHandler = snackbarHandler;
  _snackbarManager.snackbarHandler = snackbarHandler;
}

// Dismisses Gemini from all other windows and executes `completion`.
- (void)dismissGeminiFromOtherWindowsWithCompletion:
    (base::OnceClosure)completion {
  // Collect all browsers (excluding the current one) for all profiles.
  std::vector<base::WeakPtr<Browser>> otherBrowsers;
  for (ProfileIOS* profile :
       GetApplicationContext()->GetProfileManager()->GetLoadedProfiles()) {
    BrowserList* browserList = BrowserListFactory::GetForProfile(profile);
    const std::set<Browser*>& browsers =
        browserList->BrowsersOfType(BrowserList::BrowserType::kRegular);
    for (Browser* browser : browsers) {
      if (browser == self.browser) {
        continue;
      }
      otherBrowsers.push_back(browser->AsWeakPtr());
    }
  }

  if (otherBrowsers.empty()) {
    std::move(completion).Run();
    return;
  }

  // Gate the completion behind this barrier closure which executes it when all
  // other browsers have dismissed their Gemini sessions. Post the completion so
  // that if a dismissal finishes synchronously inside an observer notification
  // (e.g., `IdentityManager`), remaining observers on this window can cancel
  // the pending presentation before it starts.
  base::RepeatingClosure barrier = base::BarrierClosure(
      otherBrowsers.size(),
      base::BindPostTaskToCurrentDefault(std::move(completion)));

  // Dismiss Gemini in all the other browsers for all profiles.
  for (base::WeakPtr<Browser> browser : otherBrowsers) {
    if (!browser) {
      barrier.Run();
      continue;
    }
    id<GeminiCommands> geminiHandler =
        HandlerForProtocol(browser->GetCommandDispatcher(), GeminiCommands);
    [geminiHandler
        dismissGeminiFlowWithCompletion:base::CallbackToBlock(barrier)];
  }
}

// Stops and releases the web modal coordinator, if any.
- (void)dismissWebModal {
  [_webModalCoordinator stop];
  _webModalCoordinator = nil;
}

@end
