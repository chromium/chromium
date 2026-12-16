// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/coordinator/composebox_coordinator.h"

#import "base/ios/ios_util.h"
#import "components/open_from_clipboard/clipboard_recent_content.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_input_plate_coordinator.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_navigation_mediator.h"
#import "ios/chrome/browser/composebox/debugger/composebox_debugger_coordinator.h"
#import "ios/chrome/browser/composebox/public/composebox_animation_base.h"
#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "ios/chrome/browser/composebox/public/composebox_focus_params.h"
#import "ios/chrome/browser/composebox/public/composebox_input_plate_position.h"
#import "ios/chrome/browser/composebox/public/composebox_theme.h"
#import "ios/chrome/browser/composebox/ui/composebox_animation_context.h"
#import "ios/chrome/browser/composebox/ui/composebox_dismiss_animator.h"
#import "ios/chrome/browser/composebox/ui/composebox_input_plate_view_controller.h"
#import "ios/chrome/browser/composebox/ui/composebox_present_animator.h"
#import "ios/chrome/browser/composebox/ui/composebox_view_controller.h"
#import "ios/chrome/browser/composebox/ui/presentation/composebox_ipad_animator.h"
#import "ios/chrome/browser/composebox/ui/presentation/composebox_ipad_presentation_controller.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_entrypoint.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_util.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/lens_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_lens_input_selection_command.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ios/web/public/web_state.h"

@interface ComposeboxCoordinator () <ComposeboxAnimationContext,
                                     ComposeboxDebuggerCoordinatorDelegate,
                                     ComposeboxiPadAnimatorDelegate,
                                     ComposeboxViewControllerDelegate,
                                     UIViewControllerTransitioningDelegate>

@end

@implementation ComposeboxCoordinator {
  // The coordinator for the composebox.
  ComposeboxInputPlateCoordinator* _aimComposeboxCoordinator;
  // The mediator for the web navigation. Created once in `-start` and kept
  // across iPad size class re-presentations, so `javascript:` URLs keep
  // targeting the page shown when the composebox was opened.
  ComposeboxNavigationMediator* _navigationMediator;
  // The entrypoint that triggered the composebox.
  ComposeboxEntrypoint _entrypoint;
  // The container view controller.
  ComposeboxViewController* _viewController;
  // The base of the composebox animations.
  __weak id<ComposeboxAnimationBase> _animationBase;
  // Coordinator for the debugging UI of the composebox.
  ComposeboxDebuggerCoordinator* _debuggerCoordinator;
  // Parameters used to focus and initialize the composebox.
  ComposeboxFocusParams* _focusParams;
  // Completion blocks waiting for `-stopAnimatedWithCompletion:` to finish.
  NSMutableArray<ProceduralBlock>* _stopCompletions;
  // YES while an animated stop dismissal is in progress or deferred until
  // presentation finishes.
  BOOL _stopping;
  // YES after `-start` until `-cleanup` runs.
  BOOL _started;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                               focusParams:(ComposeboxFocusParams*)focusParams
                   composeboxAnimationBase:
                       (id<ComposeboxAnimationBase>)animationBase {
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _entrypoint = focusParams.entrypoint;
    _animationBase = animationBase;
    _focusParams = focusParams;
    _stopCompletions = [[NSMutableArray alloc] init];
  }
  return self;
}

#pragma mark - Lifecycle

- (void)start {
  _started = YES;
  ComposeboxTheme* theme = [self createTheme];
  _viewController = [[ComposeboxViewController alloc] initWithTheme:theme];
  _viewController.modalPresentationStyle =
      [self shouldUseIpadPresentationController]
          ? UIModalPresentationCustom
          : UIModalPresentationOverFullScreen;
  _viewController.transitioningDelegate = self;
  if (self.isOffTheRecord) {
    _viewController.view.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  }
  _viewController.delegate = self;

  if ([self.baseViewController
          conformsToProtocol:@protocol(OmniboxPopupPresenterDelegate)]) {
    _viewController.proxiedPresenterDelegate =
        static_cast<id<OmniboxPopupPresenterDelegate>>(self.baseViewController);
  }

  UrlLoadingBrowserAgent* urlLoadingBrowserAgent =
      UrlLoadingBrowserAgent::FromBrowser(self.browser);
  id<BrowserCoordinatorCommands> browserCoordinatorHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), BrowserCoordinatorCommands);
  _navigationMediator = [[ComposeboxNavigationMediator alloc]
      initWithUrlLoadingBrowserAgent:urlLoadingBrowserAgent
           browserCoordinatorHandler:browserCoordinatorHandler];

  if (experimental_flags::IsOmniboxDebuggingEnabled()) {
    _debuggerCoordinator = [[ComposeboxDebuggerCoordinator alloc]
        initWithBaseViewController:_viewController
                           browser:self.browser];
    _debuggerCoordinator.delegate = self;
    [_debuggerCoordinator start];
  }

  _aimComposeboxCoordinator = [[ComposeboxInputPlateCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                     focusParams:_focusParams
                       URLLoader:_navigationMediator
                           theme:[self createTheme]];
  _aimComposeboxCoordinator.omniboxPopupPresenterDelegate = _viewController;
  _aimComposeboxCoordinator.debugLogger = _debuggerCoordinator;
  [_aimComposeboxCoordinator start];

  [_viewController
      addInputViewController:_aimComposeboxCoordinator.inputViewController];

  if (theme.useIncognitoViewFallback) {
    [self checkClipboardContent];
  }

  [_debuggerCoordinator
      logEvent:[ComposeboxDebuggerEvent
                   composeboxGeneralEvent:composebox_debugger::event::
                                              Composebox::kOpened]];
  __weak __typeof(self) weakSelf = self;
  [self.baseViewController presentViewController:_viewController
                                        animated:YES
                                      completion:^{
                                        [weakSelf presentationDidFinish];
                                      }];
}

- (void)stopAnimatedWithCompletion:(ProceduralBlock)completion {
  if (completion) {
    [_stopCompletions addObject:completion];
  }
  if (_stopping) {
    return;
  }

  UIViewController* presentingViewController =
      _viewController.presentingViewController;
  if (!presentingViewController) {
    [self completeStop];
    return;
  }

  if (_viewController.isBeingPresented) {
    _stopping = YES;
    return;
  }

  __weak __typeof(self) weakSelf = self;
  if (_viewController.isBeingDismissed) {
    id<UIViewControllerTransitionCoordinator> transitionCoordinator =
        _viewController.transitionCoordinator;
    if (!transitionCoordinator) {
      [self completeStop];
      return;
    }
    _stopping = YES;
    [transitionCoordinator
        animateAlongsideTransition:nil
                        completion:^(
                            id<UIViewControllerTransitionCoordinatorContext>
                                context) {
                          [weakSelf completeStop];
                        }];
    return;
  }

  _stopping = YES;
  [_viewController.view endEditing:YES];
  [presentingViewController dismissViewControllerAnimated:YES
                                               completion:^{
                                                 [weakSelf completeStop];
                                               }];
}

- (void)stop {
  UIViewController* presentingViewController =
      _viewController.presentingViewController;
  if (presentingViewController && !_viewController.isBeingDismissed) {
    [_viewController.view endEditing:YES];
    [presentingViewController dismissViewControllerAnimated:NO completion:nil];
  }
  [self completeStop];
}

// Starts a deferred animated dismissal if `-stopAnimatedWithCompletion:` was
// called while `_viewController` was still presenting.
- (void)presentationDidFinish {
  if (!_stopping || !_started) {
    return;
  }
  _stopping = NO;
  [self stopAnimatedWithCompletion:nil];
}

// Drains queued stop completions and cleans up coordinator state before
// invoking the completion blocks so re-entrant stop calls do not double-run
// completions.
- (void)completeStop {
  NSArray<ProceduralBlock>* completions = [_stopCompletions copy];
  [_stopCompletions removeAllObjects];
  [self cleanup];
  for (ProceduralBlock completion in completions) {
    completion();
  }
}

- (void)cleanup {
  _stopping = NO;
  if (!_started) {
    return;
  }
  _started = NO;
  _viewController = nil;

  [_debuggerCoordinator
      logEvent:[ComposeboxDebuggerEvent
                   composeboxGeneralEvent:composebox_debugger::event::
                                              Composebox::kClosed]];
  [_debuggerCoordinator stop];

  [_aimComposeboxCoordinator stop];
  _aimComposeboxCoordinator = nil;

  if (experimental_flags::IsOmniboxDebuggingEnabled()) {
    [_debuggerCoordinator stop];
    _debuggerCoordinator = nil;
  }

  [_navigationMediator disconnect];
  _navigationMediator = nil;
}

#pragma mark - Public

- (void)hideComposeboxMenu {
  [_aimComposeboxCoordinator hideComposeboxMenu];
}

- (BOOL)isPresented {
  return _viewController.presentingViewController != nil;
}

#pragma mark - UIViewControllerTransitioningDelegate

- (id<UIViewControllerAnimatedTransitioning>)
    animationControllerForPresentedController:(UIViewController*)presented
                         presentingController:(UIViewController*)presenting
                             sourceController:(UIViewController*)source {
  if ([self shouldUseIpadPresentationController]) {
    ComposeboxiPadAnimator* animator = [[ComposeboxiPadAnimator alloc] init];
    animator.layoutGuideCenter = LayoutGuideCenterForBrowser(self.browser);
    animator.presenting = YES;
    animator.showAIMode = _entrypoint == ComposeboxEntrypoint::kNTPAIMButton;
    animator.delegate = self;
    return animator;
  }
  ComposeboxPresentAnimator* animator =
      [[ComposeboxPresentAnimator alloc] initWithContext:self
                                           animationBase:_animationBase];
  animator.toggleOnAIM = _entrypoint == ComposeboxEntrypoint::kNTPAIMButton;
  return animator;
}

- (id<UIViewControllerAnimatedTransitioning>)
    animationControllerForDismissedController:(UIViewController*)dismissed {
  if ([self shouldUseIpadPresentationController]) {
    ComposeboxiPadAnimator* animator = [[ComposeboxiPadAnimator alloc] init];
    animator.layoutGuideCenter = LayoutGuideCenterForBrowser(self.browser);
    animator.presenting = NO;
    return animator;
  }
  return [[ComposeboxDismissAnimator alloc]
      initWithContextProvider:self
                animationBase:_animationBase];
}

- (UIPresentationController*)
    presentationControllerForPresentedViewController:
        (UIViewController*)presented
                            presentingViewController:
                                (UIViewController*)presenting
                                sourceViewController:(UIViewController*)source {
  if ([self shouldUseIpadPresentationController]) {
    ComposeboxiPadPresentationController* controller =
        [[ComposeboxiPadPresentationController alloc]
            initWithPresentedViewController:presented
                   presentingViewController:presenting];
    controller.layoutGuideCenter = LayoutGuideCenterForBrowser(self.browser);
    controller.browserCoordinatorHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), BrowserCoordinatorCommands);
    controller.delegate = _viewController;
    return controller;
  }
  return nil;
}

#pragma mark - ComposeboxViewControllerDelegate

- (void)composeboxViewControllerDidTapCloseButton:
    (ComposeboxInputPlateViewController*)viewController {
  [self dismissComposebox];
}

- (void)composeboxViewControllerDidCloseTab:
    (ComposeboxViewController*)viewController {
  id<BrowserCoordinatorCommands> browserCoordinatorHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), BrowserCoordinatorCommands);
  [browserCoordinatorHandler hideComposeboxWithCompletion:^{
    [browserCoordinatorHandler closeCurrentTab];
  }];
}

- (void)composeboxHorizontalSizeClassDidChange {
  if (_stopping || !_started) {
    return;
  }
  _viewController.view.hidden = YES;
  __weak __typeof(self) weakSelf = self;
  [self.baseViewController
      dismissViewControllerAnimated:NO
                         completion:^{
                           [weakSelf representViewController];
                         }];
}

#pragma mark - OmniboxStateProvider

- (BOOL)isOmniboxFocused {
  // The omnibox is always considered focused while the composebox coordinator
  // is started, which can be proxied by the presence of the input plate
  // coordinator.
  return _aimComposeboxCoordinator != nil;
}

#pragma mark - Private

// Sends the command to get the composebox dismissed. If not `immediately`,
// stop the prototoype on the next run loop as this might be called while the
// prototype's omnibox is loading a query.
- (void)dismissComposebox {
  id<BrowserCoordinatorCommands> browserCoordinatorHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), BrowserCoordinatorCommands);
  [browserCoordinatorHandler hideComposebox];
}

- (ComposeboxTheme*)createTheme {
  BOOL isNTP = NO;
  web::WebState* activeWebState =
      self.browser->GetWebStateList()->GetActiveWebState();
  if (activeWebState && IsVisibleURLNewTabPage(activeWebState)) {
    isNTP = YES;
  }

  return [[ComposeboxTheme alloc]
      initWithInputPlatePosition:[self inputPlatePositionPreference]
                       incognito:self.isOffTheRecord
                           isNTP:isNTP];
}

- (ComposeboxInputPlatePosition)inputPlatePositionPreference {
  if (ShouldApplyOmniboxPopoutLayout(self.baseViewController)) {
    return ComposeboxInputPlatePosition::kiPad;
  }

  return ComposeboxInputPlatePosition::kTop;
}

// Returns YES if the iPad popover presentation controller should be used.
- (BOOL)shouldUseIpadPresentationController {
  return ShouldApplyOmniboxPopoutLayout(self.baseViewController);
}

// Represents the coordinator's view controller with no animation.
- (void)representViewController {
  if (_stopping || !_started) {
    return;
  }
  ComposeboxTheme* theme = [self createTheme];
  _viewController.view.hidden = NO;
  _viewController.modalPresentationStyle =
      [self shouldUseIpadPresentationController]
          ? UIModalPresentationCustom
          : UIModalPresentationOverFullScreen;
  [_viewController updateTheme:theme];
  [_aimComposeboxCoordinator updateTheme:theme];
  __weak __typeof(self) weakSelf = self;
  [self.baseViewController presentViewController:_viewController
                                        animated:NO
                                      completion:^{
                                        [weakSelf presentationDidFinish];
                                      }];
}

#pragma mark - Clipboard checks

- (void)checkClipboardContent {
  ClipboardRecentContent* clipboardRecentContent =
      ClipboardRecentContent::GetInstance();
  if (!clipboardRecentContent) {
    [self onClipboardMatchedTypesReceived:{}];
    return;
  }

  ClipboardContentTypeSet desired_types = ClipboardContentTypeSet::All();
  __weak __typeof(self) weakSelf = self;
  clipboardRecentContent->HasRecentContentFromClipboard(
      desired_types, base::BindOnce(^(ClipboardContentTypeSet matched_types) {
        [weakSelf onClipboardMatchedTypesReceived:matched_types];
      }));
}

- (void)onClipboardMatchedTypesReceived:(ClipboardContentTypeSet)matchedTypes {
  BOOL hasClipboardContent = !matchedTypes.empty();
  [_viewController setExpectsClipboardSuggestion:hasClipboardContent];
}

#pragma mark - ComposeboxAnimationContext

- (UIView*)inputPlateViewForAnimation {
  return [_aimComposeboxCoordinator
              .inputViewController inputPlateViewForAnimation];
}

- (UIView*)closeButtonForAnimation {
  return _viewController.visibleCloseButton;
}

- (UIView*)popupViewForAnimation {
  return _viewController.omniboxPopupContainer;
}

- (UIView*)incognitoViewForAnimation {
  return _viewController.incognitoView;
}

- (void)setComposeboxToolMode:(omnibox::ToolMode)toolMode {
  [_aimComposeboxCoordinator setToolMode:toolMode];
}

- (void)expandInputPlateForDismissalToFrame:(CGRect)targetFrame {
  [_viewController expandInputPlateForDismissalToFrame:targetFrame];
}

- (BOOL)inputPlateIsCompact {
  return _aimComposeboxCoordinator.inputViewController.compact;
}

#pragma mark - ComposeboxDebuggerCoordinatorDelegate

- (void)composeboxDebuggerDidRequestOmniboxDebugging {
  [_aimComposeboxCoordinator showOmniboxDebugUI];
}

@end
