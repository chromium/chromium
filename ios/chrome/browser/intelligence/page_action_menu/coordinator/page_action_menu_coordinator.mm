// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/page_action_menu/coordinator/page_action_menu_coordinator.h"

#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_availability.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_entry_flow_result.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/page_action_menu/coordinator/page_action_menu_mediator.h"
#import "ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_content_entry_point.h"
#import "ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_view_controller.h"
#import "ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_view_controller_delegate.h"
#import "ios/chrome/browser/intelligence/page_action_menu/utils/ai_hub_constants.h"
#import "ios/chrome/browser/intelligence/page_action_menu/utils/ai_hub_metrics.h"
#import "ios/chrome/browser/reader_mode/coordinator/reader_mode_options_mediator.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper.h"
#import "ios/chrome/browser/reader_mode/ui/reader_mode_options_controls_view.h"
#import "ios/chrome/browser/reader_mode/ui/reader_mode_options_view_controller.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_action_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_commands.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_options_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/web_distiller/model/distiller_service_factory.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

@interface PageActionMenuCoordinator () <
    PageActionMenuViewControllerDelegate,
    ReaderModeOptionsCommands,
    UIAdaptivePresentationControllerDelegate,
    UINavigationControllerDelegate>
// The dispatcher for commands.
@property(nonatomic, weak, readonly) id<PageActionMenuCommands>
    pageActionMenuHandler;
@end

namespace {
// Interval for polling the workspace policy check status.
constexpr NSTimeInterval kEligibilityPollInterval = 0.3;
// Maximum time to wait for the workspace policy check before falling back
// to starting Gemini optimistically.
constexpr NSTimeInterval kEligibilityPollTimeout = 5.0;
}  // namespace

@implementation PageActionMenuCoordinator {
  UINavigationController* _navigationController;
  PageActionMenuViewController* _viewController;
  PageActionMenuMediator* _mediator;
  // Reader mode view controller and mediator.
  ReaderModeOptionsViewController* _readerModeOptionsViewController;
  ReaderModeOptionsMediator* _readerModeOptionsMediator;
  // Timer that polls for workspace policy check completion.
  NSTimer* _eligibilityPollTimer;
  // Whether the Gemini entry flow (sign-in, consent), owned by another
  // coordinator, was started from the menu and has not reported a result yet.
  // The flow may be presented over the menu or still running without UI.
  BOOL _geminiEntryFlowInProgress;
}

#pragma mark - ChromeCoordinator

- (void)start {
  raw_ptr<GeminiService> geminiService =
      GeminiServiceFactory::GetForProfile(self.profile);
  web::WebState* activeWebState =
      self.browser->GetWebStateList()->GetActiveWebState();

  _viewController = [[PageActionMenuViewController alloc] init];

  ReaderModeTabHelper* readerModeTabHelper =
      ReaderModeTabHelper::FromWebState(activeWebState);
  ReaderModeBrowserAgent* readerModeBrowserAgent =
      ReaderModeBrowserAgent::FromBrowser(self.browser);
  GeminiTabHelper* geminiTabHelper =
      GeminiTabHelper::FromWebState(activeWebState);

  HostContentSettingsMap* hostContentSettingsMap =
      ios::HostContentSettingsMapFactory::GetForProfile(self.profile).get();
  _mediator = [[PageActionMenuMediator alloc]
            initWithWebState:activeWebState
       authenticationService:AuthenticationServiceFactory::GetForProfile(
                                 self.profile)
          profilePrefService:self.profile->GetPrefs()
          templateURLService:ios::TemplateURLServiceFactory::GetForProfile(
                                 self.profile)
               geminiService:geminiService
             geminiTabHelper:geminiTabHelper
         readerModeTabHelper:readerModeTabHelper
      readerModeBrowserAgent:readerModeBrowserAgent
      hostContentSettingsMap:hostContentSettingsMap];

  id<PageActionMenuCommands> pageActionMenuHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), PageActionMenuCommands);
  _mediator.pageActionMenuHandler = pageActionMenuHandler;
  _mediator.consumer = _viewController;
  // Trigger the workspace policy check if it was skipped at init time.
  // This ensures eligibility data is available or loading by the time
  // the user interacts with Ask Gemini. The spinner handles the case
  // where the check is still in flight.
  if (geminiService) {
    geminiService->CheckGeminiEnterpriseEligibilityIfNeeded();
  }

  if (readerModeTabHelper) {
    DistillerService* distillerService =
        DistillerServiceFactory::GetForProfile(self.profile);
    _readerModeOptionsMediator = [[ReaderModeOptionsMediator alloc]
        initWithDistilledPagePrefs:distillerService->GetDistilledPagePrefs()];
  }

  _viewController.delegate = self;
  _viewController.mutator = _mediator;
  _viewController.readerModeOptionsHandler = self;

  _viewController.readerModeHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), ReaderModeCommands);
  _viewController.pageActionMenuHandler = pageActionMenuHandler;

  // If Lens is not available for the profile, then the handler has not been
  // configured.
  if ([_mediator isLensAvailableForProfile]) {
    _viewController.lensOverlayHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), LensOverlayCommands);
  }

  _navigationController = [[UINavigationController alloc]
      initWithRootViewController:_viewController];
  _navigationController.view.accessibilityIdentifier =
      kAIHubBottomSheetAccessibilityIdentifier;
  _navigationController.delegate = self;
  _navigationController.presentationController.delegate = self;
  _navigationController.modalPresentationStyle = UIModalPresentationPageSheet;

  // Configure presentation sheet.
  __weak __typeof(self) weakSelf = self;
  auto detentResolver = ^CGFloat(
      id<UISheetPresentationControllerDetentResolutionContext> context) {
    return [weakSelf resolveDetentValueForSheetPresentation:context];
  };
  UISheetPresentationControllerDetent* initialDetent =
      [UISheetPresentationControllerDetent
          customDetentWithIdentifier:kAIHubDetentIdentifier
                            resolver:detentResolver];
  _navigationController.sheetPresentationController.detents = @[
    initialDetent,
  ];
  _navigationController.sheetPresentationController.selectedDetentIdentifier =
      kAIHubDetentIdentifier;
  _navigationController.sheetPresentationController
      .prefersEdgeAttachedInCompactHeight = YES;
  _navigationController.sheetPresentationController.prefersGrabberVisible = NO;
  [self.baseViewController presentViewController:_navigationController
                                        animated:YES
                                      completion:nil];

  // For managed accounts, if the workspace policy check is still pending,
  // show a spinner on the Ask Gemini button until the check completes.
  if (IsPageActionMenuAuthFlowEnabled() &&
      [_mediator isGeminiEligibilityLoading] && [_mediator isManagedAccount]) {
    [_viewController updateGeminiLoadingState:YES];
    [self startManagedAccountEligibilityPolling];
  }

  [super start];
}

- (void)stop {
  [self stopWithCompletion:nil];
}

#pragma mark - Public

- (void)stopWithCompletion:(ProceduralBlock)completion {
  if (self.baseViewController.presentedViewController) {
    [self.baseViewController dismissViewControllerAnimated:YES
                                                completion:completion];
  }
  [self stopGeminiEntryFlowIfNeeded];
  _viewController = nil;
  [_mediator disconnect];
  _mediator = nil;
  _readerModeOptionsViewController = nil;
  [_readerModeOptionsMediator disconnect];
  _readerModeOptionsMediator = nil;
  [self stopEligibilityPolling];
  [super stop];
}

#pragma mark - PageActionMenuViewControllerDelegate

- (void)viewControllerDidTapTranslateOptionsButton:
    (PageActionMenuViewController*)viewController {
  __weak __typeof(self) weakSelf = self;
  [self.pageActionMenuHandler dismissPageActionMenuWithCompletion:^{
    __strong __typeof(weakSelf) strongSelf = weakSelf;
    if (!strongSelf) {
      return;
    }
    [strongSelf->_mediator openTranslateOptions];
  }];
}

- (void)viewControllerDidTapGemini:
    (PageActionMenuViewController*)viewController {
  [self startGeminiEntryFlowViaCommand];
}

// Starts the Gemini entry flow via the generalized GeminiCommands method.
- (void)startGeminiEntryFlowViaCommand {
  // Starting a new flow would cancel the current one, whose result would then
  // clear `_geminiEntryFlowInProgress` while the new flow runs.
  if (_geminiEntryFlowInProgress) {
    return;
  }

  __weak __typeof(self) weakSelf = self;

  id<GeminiCommands> geminiHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), GeminiCommands);

  _geminiEntryFlowInProgress = YES;
  [geminiHandler
      startGeminiEntryFlowWithStartupState:
          [[GeminiStartupState alloc]
              initWithEntryPoint:gemini::EntryPoint::AIHub]
                        baseViewController:_navigationController
                  showSnackbarOnCompletion:YES
                                completion:^(GeminiEntryFlowResult result) {
                                  [weakSelf handleEntryFlowResult:result];
                                }];
}

// Handles the result of the Gemini entry flow for the PAM context.
- (void)handleEntryFlowResult:(GeminiEntryFlowResult)result {
  _geminiEntryFlowInProgress = NO;
  switch (result) {
    case kGeminiEntryFlowResultSuccess:
      // Dismiss PAM. Gemini session is started by BrowserCoordinator
      // after this completion returns.
      [self.pageActionMenuHandler dismissPageActionMenuWithCompletion:nil];
      break;
    case kGeminiEntryFlowResultCancelled:
    case kGeminiEntryFlowResultNoConsent:
      // User cancelled sign-in/consent — PAM stays open.
      break;
    case kGeminiEntryFlowResultAccountIneligibleByGemini:
    case kGeminiEntryFlowResultAccountIneligibleByEnterprise:
    case kGeminiEntryFlowResultAccountCapabilityRestricted:
    case kGeminiEntryFlowResultPageIneligible:
    case kGeminiEntryFlowResultUnknown:
      // Ineligible — dismiss PAM. Snackbar handled by the command.
      [self.pageActionMenuHandler dismissPageActionMenuWithCompletion:nil];
      break;
    case kGeminiEntryFlowResultTimeout:
      // Currently unreachable.
      break;
  }
}
- (void)viewController:(PageActionMenuViewController*)viewController
    didTapFooterItemLink:(NSString*)actionIdentifier {
  if ([actionIdentifier
          isEqualToString:kSearchEngineSettingsActionIdentifier]) {
    // Capture the handler before dismissal tears down the coordinator.
    id<SettingsCommands> settingsHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), SettingsCommands);
    [self.pageActionMenuHandler dismissPageActionMenuWithCompletion:^{
      [settingsHandler showDefaultSearchEngineSettings];
    }];
  }
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  RecordAIHubAction(IOSAIHubAction::kDismiss);
  [self.pageActionMenuHandler dismissPageActionMenuWithCompletion:nil];
}

#pragma mark - UINavigationControllerDelegate

- (void)navigationController:(UINavigationController*)navigationController
      willShowViewController:(UIViewController*)viewController
                    animated:(BOOL)animated {
  if (viewController == _viewController) {
    // If `_viewController` will be shown then it means that is was just pushed
    // as the root view controller, or `_readerModeOptionsViewController` was
    // just popped. In any case, `_readerModeOptionsViewController` can be set
    // to nil so it can be freed.
    _readerModeOptionsViewController = nil;
    _readerModeOptionsMediator.consumer = _viewController;
  } else {
    _readerModeOptionsMediator.consumer =
        _readerModeOptionsViewController.controlsView;
  }
  // Invalidate detents.
  [navigationController.sheetPresentationController animateChanges:^{
    [navigationController.sheetPresentationController invalidateDetents];
  }];
}

#pragma mark - Private

- (id<PageActionMenuCommands>)pageActionMenuHandler {
  return HandlerForProtocol(self.browser->GetCommandDispatcher(),
                            PageActionMenuCommands);
}

// Returns the appropriate detent value for a sheet presentation in `context`.
- (CGFloat)resolveDetentValueForSheetPresentation:
    (id<UISheetPresentationControllerDetentResolutionContext>)context {
  // TODO(crbug.com/432213672): Add a protocol with
  // `resolveDetentValueForSheetPresentation:`.
  if (_readerModeOptionsViewController ==
      _navigationController.topViewController) {
    return [_readerModeOptionsViewController
        resolveDetentValueForSheetPresentation:context];
  }
  return [_viewController resolveDetentValueForSheetPresentation:context];
}

// Stops the eligibility poll timer.
- (void)stopEligibilityPolling {
  [_eligibilityPollTimer invalidate];
  _eligibilityPollTimer = nil;
}

// Stops the Gemini entry flow started from the menu, if it has not reported a
// result yet. The flow is owned by another coordinator and may be presented
// over the menu, or still running without UI (e.g. waiting for the workspace
// policy check). Once the menu is gone, the flow must neither present from it
// nor start a Gemini session for a page the menu no longer describes. Every
// exit of the flow reports a result, so `_geminiEntryFlowInProgress` is
// reliable and no unrelated Gemini UI is dismissed.
- (void)stopGeminiEntryFlowIfNeeded {
  if (!_geminiEntryFlowInProgress) {
    return;
  }
  _geminiEntryFlowInProgress = NO;
  id<GeminiCommands> geminiHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), GeminiCommands);
  [geminiHandler dismissGeminiFlowWithCompletion:nil];
}

// Polls until the workspace policy check resolves, then updates the
// Ask Gemini button state. Used only for managed accounts when the PAM
// opens and the check is still in flight.
- (void)startManagedAccountEligibilityPolling {
  __weak __typeof(self) weakSelf = self;
  NSDate* startTime = [NSDate date];
  _eligibilityPollTimer = [NSTimer
      scheduledTimerWithTimeInterval:kEligibilityPollInterval
                             repeats:YES
                               block:^(NSTimer* timer) {
                                 [weakSelf
                                     pollManagedAccountEligibilityWithStartTime:
                                         startTime];
                               }];
}

// Called by the managed account poll timer. Hides the spinner when
// the eligibility check resolves or times out.
- (void)pollManagedAccountEligibilityWithStartTime:(NSDate*)startTime {
  NSTimeInterval elapsed = -[startTime timeIntervalSinceNow];
  if (elapsed < kEligibilityPollTimeout &&
      [_mediator isGeminiEligibilityLoading]) {
    return;
  }

  [self stopEligibilityPolling];
  [_viewController updateGeminiLoadingState:NO];
}

#pragma mark - ReaderModeOptionsCommands

- (void)showReaderModeOptions {
  _readerModeOptionsViewController =
      [[ReaderModeOptionsViewController alloc] init];
  [_readerModeOptionsViewController updateHideReaderModeButtonVisibility:NO];
  _readerModeOptionsViewController.readerModeOptionsHandler = self;
  _readerModeOptionsViewController.mutator = _readerModeOptionsMediator;
  _readerModeOptionsViewController.controlsView.mutator =
      _readerModeOptionsMediator;
  [_navigationController pushViewController:_readerModeOptionsViewController
                                   animated:YES];
}

- (void)hideReaderModeOptions {
  [self.pageActionMenuHandler dismissPageActionMenuWithCompletion:nil];
}

@end
