// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/cobrowse/coordinator/assistant_aim_coordinator.h"

#import <memory>
#import <vector>

#import "base/check.h"
#import "base/ios/block_types.h"
#import "base/not_fatal_until.h"
#import "components/contextual_search/contextual_search_session_handle.h"
#import "components/prefs/pref_service.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/assistant/coordinator/assistant_container_commands.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_delegate.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_layout_utils.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_presentation_context.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_view_controller.h"
#import "ios/chrome/browser/cobrowse/coordinator/assistant_aim_mediator.h"
#import "ios/chrome/browser/cobrowse/debugger/aim_srp_debugger_breadcrumbs_view_controller.h"
#import "ios/chrome/browser/cobrowse/debugger/aim_srp_debugger_url_view_controller.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_browser_agent.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_context.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_util.h"
#import "ios/chrome/browser/cobrowse/model/ios_contextual_tasks_service_factory.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_constants.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_recorder.h"
#import "ios/chrome/browser/cobrowse/ui/assistant_aim_ui_constants.h"
#import "ios/chrome/browser/cobrowse/ui/assistant_aim_view_controller.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_input_plate_coordinator.h"
#import "ios/chrome/browser/composebox/debugger/composebox_debugger_coordinator.h"
#import "ios/chrome/browser/composebox/debugger/composebox_debugger_event.h"
#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "ios/chrome/browser/composebox/public/composebox_focus_params.h"
#import "ios/chrome/browser/composebox/public/composebox_theme.h"
#import "ios/chrome/browser/composebox/public/features.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/metrics/model/activity_reporter.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/shared/coordinator/alert/alert_coordinator.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message_action.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/ssl/model/captive_portal_tab_helper.h"
#import "ios/chrome/browser/tab_insertion/model/tab_insertion_browser_agent.h"
#import "ios/chrome/browser/tabs/model/tab_helper_filter.h"
#import "ios/chrome/browser/tabs/model/tab_helper_util.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/web/model/web_state_delegate_browser_agent.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/web_state.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"

@interface AssistantAIMCoordinator () <AIMSRPDebuggerURLViewControllerDelegate,
                                       AssistantAIMMediatorDelegate,
                                       AssistantAIMViewControllerDelegate,
                                       AssistantContainerDelegate>

// Block to execute when the 'Undo' snackbar dismisses.
@property(nonatomic, strong) ProceduralBlock undoSnackbarDismissCompletion;

// Returns whether the tab grid is currently visible.
- (BOOL)isTabGridVisible;

@end

namespace {

// Default percentage for the Assistant AIM medium detent height.
constexpr NSInteger kAssistantAIMMediumDetentPercentage = 60;

class AssistantAIMUIStateProvider
    : public CobrowseBrowserAgent::UIStateProvider {
 public:
  explicit AssistantAIMUIStateProvider(AssistantAIMCoordinator* coordinator)
      : coordinator_(coordinator) {}

  bool IsAssistantHiddenByUIState(web::WebState* web_state) override {
    if ([coordinator_ isTabGridVisible]) {
      return true;
    }
    if (!web_state) {
      return true;
    }
    NewTabPageTabHelper* ntp_helper =
        NewTabPageTabHelper::FromWebState(web_state);
    return ntp_helper && ntp_helper->ShouldShowStartSurface();
  }

 private:
  __weak AssistantAIMCoordinator* coordinator_;
};

}  // namespace

@implementation AssistantAIMCoordinator {
  AssistantAIMViewController* _viewController;
  AssistantAIMMediator* _mediator;
  ComposeboxInputPlateCoordinator* _inputPlateCoordinator;
  ComposeboxDebuggerCoordinator* _debuggerCoordinator;
  AlertCoordinator* _tabSharingConsentAlertCoordinator;
  std::unique_ptr<AssistantAIMUIStateProvider> _uiStateProvider;
  AssistantContainerDetent _currentDetent;
  AssistantPresentationContext _presentationContext;
  BOOL _isHiding;

  // Whether the coordinator is currently in the middle of stopping.
  BOOL _isStopping;

  // Handler for container related interactions.
  __weak id<AssistantContainerCommands> _containerHandler;
  ActivityReporter* _activityReporter;
  AssistantAIMMetricsRecorder* _metricsRecorder;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser {
  CHECK(IsAimCobrowseEligible(browser->GetProfile()));
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _presentationContext = AssistantPresentationContext::kSheet;
    _activityReporter =
        [[ActivityReporter alloc] initWithDomain:ActivityReportDomainAssistant];
    _metricsRecorder = [[AssistantAIMMetricsRecorder alloc] init];
  }
  return self;
}

- (void)start {
  [self startInMinimizedState:NO];
}

- (void)startInMinimizedState:(BOOL)shouldStartInMinimized {
  Browser* browser = self.browser;
  ProfileIOS* profile = self.profile;
  if (profile->IsOffTheRecord()) {
    return;
  }
  [_activityReporter reportActive];

  CobrowseBrowserAgent* agent = CobrowseBrowserAgent::FromBrowser(browser);
  if (agent) {
    _uiStateProvider = std::make_unique<AssistantAIMUIStateProvider>(self);
    agent->SetUIStateProvider(_uiStateProvider.get());
  }

  _viewController = [[AssistantAIMViewController alloc] init];
  _viewController.delegate = self;
  _viewController.metricsRecorder = _metricsRecorder;

  _containerHandler = HandlerForProtocol(browser->GetCommandDispatcher(),
                                         AssistantContainerCommands);

  contextual_tasks::ContextualTasksService* contextualTasksService =
      IOSContextualTasksServiceFactory::GetForProfile(profile);

  std::unique_ptr<web::WebState> webState = [self createWebState];

  _mediator = [[AssistantAIMMediator alloc]
             initWithWebState:std::move(webState)
      browserWebStateDelegate:WebStateDelegateBrowserAgent::FromBrowser(browser)
         cobrowseBrowserAgent:agent
             containerHandler:_containerHandler
       contextualTasksService:contextualTasksService
                    URLLoader:UrlLoadingBrowserAgent::FromBrowser(browser)
        authenticationService:AuthenticationServiceFactory::GetForProfile(
                                  profile)
       hostContentSettingsMap:ios::HostContentSettingsMapFactory::GetForProfile(
                                  profile)
                                  .get()
              identityManager:IdentityManagerFactory::GetForProfile(profile)];

  _mediator.delegate = self;
  _mediator.metricsRecorder = _metricsRecorder;
  _mediator.consumer = _viewController;
  _viewController.mutator = _mediator;

  if (experimental_flags::IsOmniboxDebuggingEnabled()) {
    _debuggerCoordinator = [[ComposeboxDebuggerCoordinator alloc]
        initWithBaseViewController:_viewController
                           browser:browser];
    _debuggerCoordinator.hideOptionsButton = YES;
    [_debuggerCoordinator start];
    [_debuggerCoordinator
        logEvent:[ComposeboxDebuggerEvent
                     composeboxGeneralEvent:composebox_debugger::event::
                                                Composebox::kOpened]];
  }

  CobrowseContext* context = agent ? agent->GetCobrowseContext() : nil;
  ComposeboxTheme* theme = [[ComposeboxTheme alloc]
      initWithInputPlatePosition:ComposeboxInputPlatePosition::kBottomSheet
                       incognito:NO
                           isNTP:NO];
  ComposeboxFocusParams* focusParams = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kCobrowse];
  focusParams.assistantMetricsRecorder = _metricsRecorder;
  if (context.hasContextualSearchSession) {
    [focusParams
        setContextualSearchSession:[context takeContextualSearchSession]];
  }
  if (context.attachedTabItems.count > 0) {
    focusParams.attachedTabItems = [context takeAttachedTabItems];
  }
  _inputPlateCoordinator = [[ComposeboxInputPlateCoordinator alloc]
      initWithBaseViewController:_viewController
                         browser:browser
                     focusParams:focusParams
                       URLLoader:_mediator
                           theme:theme];
  _inputPlateCoordinator.debugLogger = _debuggerCoordinator;
  [_inputPlateCoordinator start];

  [_viewController
      addInputViewController:_inputPlateCoordinator.inputViewController];

  [self dismissSnackbars];

  // This must be called AFTER the view controller and its children (like the
  // input plate) are fully set up. This is because the initial layout and
  // percentage updates need to be applied to the fully constructed content.
  // Moving it earlier caused the minimized state to not be correctly applied to
  // the content, leading to wrong UI.
  [_containerHandler setAssistantContainerMediumDetentPercentage:
                         kAssistantAIMMediumDetentPercentage];
  [_containerHandler showAssistantContainerWithContent:_viewController
                                              delegate:self];

  BOOL showInMinimizedState =
      shouldStartInMinimized ||
      base::FeatureList::IsEnabled(kAssistantAimMinimizedState);
  AssistantContainerDetent targetDetent =
      showInMinimizedState ? AssistantContainerDetent::kMinimized
                           : [self defaultExpandedDetent];
  _currentDetent = targetDetent;

  [_containerHandler
      animateAssistantContainerToDetent:targetDetent
                               duration:0
                                  curve:UIViewAnimationCurveEaseInOut];

  AssistantAimEntrypoint entrypoint =
      context ? context.entrypoint : AssistantAimEntrypoint::kUnknown;
  [_metricsRecorder recordSessionStartedWithEntrypoint:entrypoint];
}

- (void)stop {
  [self stopWithDismissalReason:AssistantAimDismissalReason::kUnknown];
}

- (void)stopWithDismissalReason:(AssistantAimDismissalReason)reason {
  if (_isStopping) {
    return;
  }
  _isStopping = YES;
  [_metricsRecorder recordSessionEndedWithDismissalReason:reason
                                                   detent:_currentDetent
                                      presentationContext:_presentationContext];
  _metricsRecorder = nil;

  [self stopTabSharingConsentAlert];
  // Only dismiss when this coordinator's undo snackbar is still pending, so
  // unrelated snackbars (or a snackbar that triggered teardown and already
  // cleared the completion) are left alone.
  if (self.undoSnackbarDismissCompletion) {
    [self dismissSnackbars];
  }

  Browser* browser = self.browser;
  CobrowseBrowserAgent* agent =
      browser ? CobrowseBrowserAgent::FromBrowser(browser) : nullptr;
  if (agent) {
    agent->SetUIStateProvider(nullptr);
    if (!agent->IsSessionActive()) {
      agent->SetCobrowseContext(nil);
    }
  }
  _uiStateProvider.reset();

  [_mediator disconnect];
  _mediator = nil;

  [_debuggerCoordinator
      logEvent:[ComposeboxDebuggerEvent
                   composeboxGeneralEvent:composebox_debugger::event::
                                              Composebox::kClosed]];
  [_debuggerCoordinator stop];
  _debuggerCoordinator = nil;

  [_inputPlateCoordinator stop];
  _inputPlateCoordinator = nil;

  if (_viewController) {
    _viewController = nil;
    [self dismissAssistantContainerAnimated:NO completion:nil];
  }
  [_activityReporter reportInactive];
  _activityReporter = nil;
  _isStopping = NO;
}

- (void)setVisible:(BOOL)visible {
  [self setVisible:visible inMinimizedState:NO];
}

- (void)setVisible:(BOOL)visible inMinimizedState:(BOOL)minimized {
  if (visible) {
    _isHiding = NO;
    [self dismissSnackbars];
    if (_viewController) {
      [_mediator updateContext];
      if (minimized) {
        _currentDetent = AssistantContainerDetent::kMinimized;
        [_metricsRecorder
            recordDetentChanged:AssistantContainerDetent::kMinimized];
      }

      AssistantContainerDetent targetDetent = _currentDetent;
      [_containerHandler setAssistantContainerMediumDetentPercentage:
                             kAssistantAIMMediumDetentPercentage];
      [_containerHandler showAssistantContainerWithContent:_viewController
                                                  delegate:self];
      // `kMedium` is not available in iPhone landscape, so fall back to the
      // default expanded detent to avoid `animateAssistantContainerToDetent:`
      // no-oping on an invalid detent.
      if (targetDetent == AssistantContainerDetent::kMedium &&
          IsIPhoneLandscapeLayout(_viewController.traitCollection)) {
        targetDetent = [self defaultExpandedDetent];
      }
      // Restore `_currentDetent` in case `showAssistantContainerWithContent:`
      // triggered intermediate layout passes that incorrectly reset it.
      _currentDetent = targetDetent;

      [_activityReporter reportActive];
      [_metricsRecorder recordVisibilityChanged:YES];

      [_containerHandler
          animateAssistantContainerToDetent:_currentDetent
                                   duration:kSheetDetentAnimationDuration
                                      curve:UIViewAnimationCurveEaseInOut];
    }
  } else {
    _isHiding = YES;
    [self stopTabSharingConsentAlert];
    [self dismissAssistantContainerAnimated:YES completion:nil];
    [_activityReporter reportInactive];
    [_metricsRecorder recordVisibilityChanged:NO];
  }
}

- (void)loadIfNecessary {
  [_mediator loadIfNecessary];
}

#pragma mark - CobrowseBrowserAgent::UIStateProvider

- (BOOL)isTabGridVisible {
  return self.browser->GetSceneState().tabGridState.tabGridVisible;
}

#pragma mark - AssistantAIMViewControllerDelegate

- (void)assistantAIMViewControllerDidTapClose:
    (AssistantAIMViewController*)viewController {
  [_mediator endSession];
  // Initially the assistant is only hidden, the actual closing happens after
  // the snackbar dismisses and the undo window elapses.
  _isHiding = YES;
  [_metricsRecorder recordVisibilityChanged:NO];
  __weak __typeof(self) weakSelf = self;
  [self dismissAssistantContainerAnimated:YES
                               completion:^{
                                 [weakSelf showUndoSnackbar];
                               }];
}

- (void)assistantAIMViewController:(AssistantAIMViewController*)viewController
      willShowKeyboardWithDuration:(NSTimeInterval)duration
                             curve:(UIViewAnimationCurve)curve {
  // Only expand the assistant sheet if the focused field (main responder) is
  // inside the main view.
  UIView* responder = GetFirstResponderView();
  if (!responder.window) {
    return;
  }

  UIView* containerView = _viewController.view;
  UIView* relevantView = responder;

  while (relevantView) {
    if ([relevantView isDescendantOfView:containerView]) {
      [_containerHandler
          animateAssistantContainerToDetent:AssistantContainerDetent::kLarge
                                   duration:duration
                                      curve:curve];
      return;
    }

    relevantView = relevantView.superview;
  }
}

- (void)assistantAIMViewControllerDidShowKeyboard:
    (AssistantAIMViewController*)viewController {
  if (!GetFirstResponderSubview(_viewController.view)) {
    return;
  }
  [self showTabSharingConsentAlertIfNeeded];
}

- (void)assistantAIMViewControllerDidHideKeyboard:
    (AssistantAIMViewController*)viewController {
}

- (void)assistantAIMViewControllerDidRequestEndEditing:
    (AssistantAIMViewController*)viewController {
  [self dismissKeyboard];
}

- (void)assistantAIMViewControllerDidChangeTraits:
    (AssistantAIMViewController*)viewController {
  // Only consider the dark mode when the tab grid is not visible, and when the
  // app is not backgrounded to avoid unnecessary updates.
  if (![self isTabGridVisible]) {
    UIApplicationState currentState =
        [[UIApplication sharedApplication] applicationState];
    if (currentState != UIApplicationStateBackground) {
      [_mediator updateDarkModeState:[self isDarkMode]];
    }
  }
  if (IsIPhoneLandscapeLayout(viewController.traitCollection)) {
    [_containerHandler
        setAssistantContainerDetents:{
                                         AssistantContainerDetent::kMinimized,
                                         AssistantContainerDetent::kLarge,
    }];
    if (_currentDetent == AssistantContainerDetent::kMedium) {
      _currentDetent = AssistantContainerDetent::kLarge;
      [_containerHandler
          animateAssistantContainerToDetent:AssistantContainerDetent::kLarge
                                   duration:0
                                      curve:UIViewAnimationCurveEaseInOut];
    }
    return;
  }
  [_containerHandler
      setAssistantContainerDetents:{
                                       AssistantContainerDetent::kMinimized,
                                       AssistantContainerDetent::kMedium,
                                       AssistantContainerDetent::kLarge,
  }];
}

#pragma mark - Private

// Returns the default expanded detent for `_viewController`'s current trait
// collection. `AssistantContainerDetent::kMedium` is not available in iPhone
// landscape.
- (AssistantContainerDetent)defaultExpandedDetent {
  if (IsAssistantAimLargeStateEnabled()) {
    return AssistantContainerDetent::kLarge;
  }
  if (IsIPhoneLandscapeLayout(_viewController.traitCollection)) {
    return AssistantContainerDetent::kLarge;
  }
  return AssistantContainerDetent::kMedium;
}

// Returns whether the tab sharing consent alert should be presented.
- (BOOL)shouldShowTabSharingConsentAlert {
  if (_tabSharingConsentAlertCoordinator || !self.browser) {
    return NO;
  }
  PrefService* prefs = self.browser->GetProfile()->GetPrefs();
  return prefs && !prefs->GetBoolean(prefs::kCobrowseTabSharingConsentAccepted);
}

// Presents the tab sharing consent alert if the user has not yet accepted it.
- (void)showTabSharingConsentAlertIfNeeded {
  if (![self shouldShowTabSharingConsentAlert]) {
    return;
  }
  NSString* title = l10n_util::GetNSString(
      IDS_CONTEXTUAL_TASKS_FIRST_RUN_EXPERIENCE_SHORT_TITLE);
  NSString* message = l10n_util::GetNSString(
      IDS_CONTEXTUAL_TASKS_FIRST_RUN_EXPERIENCE_DESCRIPTION);
  _tabSharingConsentAlertCoordinator =
      [[AlertCoordinator alloc] initWithBaseViewController:_viewController
                                                   browser:self.browser
                                                     title:title
                                                   message:message];

  __weak __typeof(self) weakSelf = self;
  [_tabSharingConsentAlertCoordinator
      addItemWithTitle:
          l10n_util::GetNSString(
              IDS_CONTEXTUAL_TASKS_FIRST_RUN_EXPERIENCE_ACCEPT_BUTTON)
                action:^{
                  [weakSelf didAcceptTabSharingConsent];
                }
                 style:UIAlertActionStyleDefault
             preferred:YES
               enabled:YES];
  [_tabSharingConsentAlertCoordinator
      addItemWithTitle:l10n_util::GetNSString(IDS_LEARN_MORE)
                action:^{
                  [weakSelf didTapTabSharingConsentLearnMore];
                }
                 style:UIAlertActionStyleDefault];
  [_tabSharingConsentAlertCoordinator start];
  [_metricsRecorder recordFRENoticeAction:AssistantAimFRENoticeAction::kShown];
}

// Stops and clears `_tabSharingConsentAlertCoordinator`.
- (void)stopTabSharingConsentAlert {
  [_tabSharingConsentAlertCoordinator stop];
  _tabSharingConsentAlertCoordinator = nil;
}

// Persists that the user accepted the tab sharing consent alert.
- (void)didAcceptTabSharingConsent {
  [_metricsRecorder
      recordFRENoticeAction:AssistantAimFRENoticeAction::kAccepted];
  if (self.browser) {
    PrefService* prefs = self.browser->GetProfile()->GetPrefs();
    if (prefs) {
      prefs->SetBoolean(prefs::kCobrowseTabSharingConsentAccepted, true);
    }
  }
  [self stopTabSharingConsentAlert];
}

// Handles the "Learn more" action from the tab sharing consent alert by
// opening the help page in a new tab and collapsing (or closing in ephemeral
// mode) the container.
- (void)didTapTabSharingConsentLearnMore {
  [_metricsRecorder
      recordFRENoticeAction:AssistantAimFRENoticeAction::kLearnMoreTapped];
  [self stopTabSharingConsentAlert];
  [self minimizeOrCloseAndOpenURL:GURL(kAssistantAIMHelpCenterURL)
                         inNewTab:YES
                  dismissalReason:AssistantAimDismissalReason::
                                      kSheetMenuLinkClick];
}

// Creates the WebState displayed in the sheet, with its tab helpers attached.
- (std::unique_ptr<web::WebState>)createWebState {
  web::WebState::CreateParams params(self.browser->GetProfile());
  std::unique_ptr<web::WebState> webState = web::WebState::Create(params);
  AttachTabHelpers(webState.get(), TabHelperFilter::kAssistantAim);
  // The WebState is not in the WebStateList, so the TabLifecycleMediator does
  // not install the dependencies of its tab helpers. Set the insertion agent
  // so that the captive portal login page opens in a new tab when the user
  // taps "Connect" on a captive portal interstitial displayed in the sheet.
  CaptivePortalTabHelper::FromWebState(webState.get())
      ->SetTabInsertionBrowserAgent(
          TabInsertionBrowserAgent::FromBrowser(self.browser));
  return webState;
}

// Opens `URL` (in a new tab when `inNewTab` is YES, or in the current tab
// otherwise) and minimizes the cobrowse container (or closes it with `reason`
// in ephemeral mode).
- (void)minimizeOrCloseAndOpenURL:(const GURL&)URL
                         inNewTab:(BOOL)inNewTab
                  dismissalReason:(AssistantAimDismissalReason)reason {
  Browser* browser = self.browser;
  if (!browser) {
    return;
  }
  // Capture `URLLoader` and build `params` locally before terminating or
  // minimizing so ephemeral dismissal is attributed to `reason` rather than a
  // tab change or webpage navigation, without reading `URL` or `self` after
  // synchronous coordinator teardown.
  UrlLoadingBrowserAgent* URLLoader =
      UrlLoadingBrowserAgent::FromBrowser(browser);
  UrlLoadParams params = inNewTab ? UrlLoadParams::InNewTab(URL)
                                  : UrlLoadParams::InCurrentTab(URL);
  if (IsEphemeralBottomSheetEnabled()) {
    if (CobrowseBrowserAgent* agent =
            CobrowseBrowserAgent::FromBrowser(browser)) {
      agent->TerminateSession(reason);
    }
  } else {
    [_containerHandler
        animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                                 duration:kSheetDetentAnimationDuration
                                    curve:UIViewAnimationCurveEaseInOut];
  }
  if (URLLoader) {
    URLLoader->Load(params);
  }
}

// Returns whether dark mode is currently active.
- (BOOL)isDarkMode {
  // Only check whether the scene state's window is in dark mode, the
  // `_viewController` is not reliable, when entering the tab grid its interface
  // style will be detected as dark mode.
  SceneState* scene_state = self.browser->GetSceneState();
  return scene_state.window.traitCollection.userInterfaceStyle ==
         UIUserInterfaceStyleDark;
}

- (void)dismissKeyboard {
  [_inputPlateCoordinator endEditing];
}

// Dismisses the assistant container safely.
- (void)dismissAssistantContainerAnimated:(BOOL)animated
                               completion:(ProceduralBlock)completion {
  if (!self.browser) {
    if (completion) {
      completion();
    }
    return;
  }

  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  if ([dispatcher
          dispatchingForProtocol:@protocol(AssistantContainerCommands)]) {
    id<AssistantContainerCommands> containerHandler =
        HandlerForProtocol(dispatcher, AssistantContainerCommands);
    [containerHandler dismissAssistantContainerAnimated:animated
                                             completion:completion];
  }
}

// Closes the assistant with `reason`.
- (void)closeAssistantWithReason:(AssistantAimDismissalReason)reason {
  Browser* browser = self.browser;
  if (!browser || _isStopping) {
    return;
  }
  id<SceneCommands> sceneHandler =
      HandlerForProtocol(browser->GetCommandDispatcher(), SceneCommands);
  [sceneHandler closeAssistantWithReason:reason];
}

// Reveals the assistant.
- (void)revealAssistant {
  if (!self.browser) {
    return;
  }
  id<SceneCommands> sceneHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
  [sceneHandler revealAssistant];
}

// Handles user tapping Undo on the close snackbar.
- (void)didUndoCloseAssistant {
  [_metricsRecorder recordClosedSnackbarResolvedWithUndo:YES];
  CobrowseBrowserAgent* agent = CobrowseBrowserAgent::FromBrowser(self.browser);
  if (agent) {
    agent->SetSessionActive(true);
  }
  [self revealAssistant];
}

// Handles the close snackbar dismissing without an Undo action.
- (void)didConfirmCloseAssistant {
  [_metricsRecorder recordClosedSnackbarResolvedWithUndo:NO];
  [self closeAssistantWithReason:AssistantAimDismissalReason::kCloseButton];
}

// Shows the undo snackbar with a confirmation message.
//
// While the snackbar is shown the assistant is hidden. If the user presses
// "undo" the assistant is revealed, otherwise it is permanently closed.
- (void)showUndoSnackbar {
  Browser* browser = self.browser;
  if (_isStopping || !_viewController || !browser) {
    return;
  }
  __weak __typeof(self) weakSelf = self;
  __block BOOL didUndo = NO;
  SnackbarMessage* message = [[SnackbarMessage alloc]
      initWithTitle:l10n_util::GetNSString(IDS_IOS_AIM_CLOSE_SNACKBAR_TITLE)];

  message.action = [[SnackbarMessageAction alloc] init];
  message.action.title =
      l10n_util::GetNSString(IDS_IOS_AIM_SNACKBAR_UNDO_BUTTON);
  // Use the helpers for revealing and closing instead of capturing the scene
  // handler explicitly.
  // During browser shutdown, the coordinator's stop sequence immediately
  // triggers all active snackbar completion handlers. Because the scene handler
  // is already deregistered from SceneCommands by this point, calling it
  // directly causes an unrecognized selector exception and a subsequent crash.
  // See crbug.com/525452659 for more details.
  message.action.handler = ^{
    didUndo = YES;
    [weakSelf didUndoCloseAssistant];
  };

  self.undoSnackbarDismissCompletion = ^{
    if (!didUndo) {
      [weakSelf didConfirmCloseAssistant];
    }
  };
  message.completionHandler = ^(BOOL success) {
    if (weakSelf.undoSnackbarDismissCompletion) {
      // Capture the block locally and set the property to nil before executing
      // it. This prevents the completion block from being recursively called or
      // executing after teardown if another snackbar forces dismissal.
      ProceduralBlock completion = weakSelf.undoSnackbarDismissCompletion;
      weakSelf.undoSnackbarDismissCompletion = nil;
      completion();
    }
  };

  [HandlerForProtocol(browser->GetCommandDispatcher(), SnackbarCommands)
      showSnackbarMessage:message];
}

// Dismisses the presented snackbars without triggering the elapsed time side
// effects.
- (void)dismissSnackbars {
  self.undoSnackbarDismissCompletion = nil;
  Browser* browser = self.browser;
  if (!browser) {
    return;
  }
  CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
  if ([dispatcher dispatchingForProtocol:@protocol(SnackbarCommands)]) {
    [HandlerForProtocol(dispatcher, SnackbarCommands) dismissAllSnackbars];
  }
}

#pragma mark - AssistantContainerDelegate

- (void)assistantContainer:(AssistantContainerViewController*)container
        willAppearAnimated:(BOOL)animated {
  CHECK(container, base::NotFatalUntil::M165);
  if (!container) {
    return;
  }
  _presentationContext = container.presentationContext;
}

- (void)assistantContainer:(AssistantContainerViewController*)container
          didChangeContext:(AssistantPresentationContext)newContext {
  _presentationContext = newContext;
}

- (void)assistantContainer:(AssistantContainerViewController*)container
      didDisappearAnimated:(BOOL)animated {
  if (_isHiding || _isStopping) {
    _isHiding = NO;
    return;
  }
  [_mediator endSession];
  [self closeAssistantWithReason:AssistantAimDismissalReason::
                                     kContainerDismissalRequest];
}

- (void)assistantContainer:(AssistantContainerViewController*)container
    didUpdateExpandPercentage:(CGFloat)percentage {
  [_viewController adjustForContainerOpenPercentage:percentage];
}

- (void)assistantContainer:(AssistantContainerViewController*)container
    animateAlongsideTransitionToPercentage:(CGFloat)percentage {
  // NOTE: This API is already called in a animation block so no need to
  // animate.
  [_viewController adjustForContainerOpenPercentage:percentage];
}

- (void)assistantContainer:(AssistantContainerViewController*)container
           didChangeDetent:(AssistantContainerDetent)newDetent {
  _currentDetent = newDetent;
  [_metricsRecorder recordDetentChanged:newDetent];
  // Attempt to dismiss the keyboard when the sheet is collapsing.
  if (newDetent == AssistantContainerDetent::kMedium ||
      newDetent == AssistantContainerDetent::kMinimized) {
    [self dismissKeyboard];
  }
}

- (void)assistantContainerDidRequestDismissal:
    (AssistantContainerViewController*)container {
  [_mediator endSession];
  [self dismissAssistantContainerAnimated:YES completion:nil];
}

#pragma mark - AssistantAIMMediatorDelegate

- (void)assistantAIMMediatorDidLoadQuery:(AssistantAIMMediator*)mediator {
  [self dismissKeyboard];
}

- (void)assistantAIMMediatorDidStartNewThread:(AssistantAIMMediator*)mediator {
  [self dismissKeyboard];
}

- (void)assistantAIMMediatorDidFocusFromMinimized:
    (AssistantAIMMediator*)mediator {
  [_inputPlateCoordinator focusComposebox];
}

- (void)assistantAIMMediator:(AssistantAIMMediator*)mediator
    didRequestCloseWithReason:(AssistantAimDismissalReason)reason {
  [_mediator endSession];
  [self closeAssistantWithReason:reason];
}

- (BOOL)assistantContainer:(AssistantContainerViewController*)container
     shouldPauseScrollView:(UIScrollView*)scrollView
                forGesture:(UIGestureRecognizer*)otherGesture {
  const std::vector<AssistantContainerDetent>& detents = container.detents;
  BOOL isInLargestDetent = (_currentDetent == detents.back());

  return [_viewController shouldPauseScrollView:scrollView
                                     forGesture:otherGesture
                              isInLargestDetent:isInLargestDetent];
}

- (BOOL)assistantContainer:(AssistantContainerViewController*)container
    shouldInterceptPanGesture:(UIPanGestureRecognizer*)gesture {
  return [_viewController shouldInterceptPanGesture:gesture];
}

#pragma mark - AssistantAIMViewControllerDelegate

- (void)assistantAIMViewControllerDidRequestSRPLogs:
    (AssistantAIMViewController*)viewController {
  NSArray<AimSRPDebuggerEvent*>* events = _mediator.debugEvents;
  AimSRPDebuggerBreadcrumbsViewController* logsVC =
      [[AimSRPDebuggerBreadcrumbsViewController alloc] initWithEvents:events];
  UINavigationController* navController =
      [[UINavigationController alloc] initWithRootViewController:logsVC];
  [_viewController presentViewController:navController
                                animated:YES
                              completion:nil];
}

- (void)assistantAIMViewControllerDidRequestLoadedURL:
    (AssistantAIMViewController*)viewController {
  AIMSRPDebuggerURLViewController* URLVC =
      [[AIMSRPDebuggerURLViewController alloc] initWithURL:_mediator.loadedURL];
  URLVC.delegate = self;
  UINavigationController* navController =
      [[UINavigationController alloc] initWithRootViewController:URLVC];
  [_viewController presentViewController:navController
                                animated:YES
                              completion:nil];
}

- (void)assistantAIMViewControllerDidRequestComposeboxLogs:
    (AssistantAIMViewController*)viewController {
  [_debuggerCoordinator showBreadcrumbsLogs];
}

- (void)assistantAIMViewControllerDidTapMyActivity:
    (AssistantAIMViewController*)viewController {
  [self minimizeOrCloseAndOpenURL:GURL(kMyActivityURL)
                         inNewTab:NO
                  dismissalReason:AssistantAimDismissalReason::
                                      kSheetMenuLinkClick];
}

- (void)assistantAIMViewControllerDidTapHelp:
    (AssistantAIMViewController*)viewController {
  [self minimizeOrCloseAndOpenURL:GURL(kAssistantAIMHelpCenterURL)
                         inNewTab:NO
                  dismissalReason:AssistantAimDismissalReason::
                                      kSheetMenuLinkClick];
}

#pragma mark - AIMSRPDebuggerURLViewControllerDelegate

- (void)debuggerURLViewController:
            (AIMSRPDebuggerURLViewController*)viewController
                     didUpdateURL:(const GURL&)URL {
  [_mediator loadDebugURL:URL];
}

@end
