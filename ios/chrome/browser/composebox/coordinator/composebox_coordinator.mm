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
#import "ios/chrome/browser/url_loading/model/url_loading_util.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_id.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

// Returns the main frame of `web_state` in the page content world, if any.
web::WebFrame* GetMainWebFrame(web::WebState* web_state) {
  web::WebFramesManager* web_frames_manager =
      web_state->GetPageWorldWebFramesManager();
  return web_frames_manager ? web_frames_manager->GetMainWebFrame() : nullptr;
}

}  // namespace

@interface ComposeboxCoordinator () <ComposeboxAnimationContext,
                                     ComposeboxDebuggerCoordinatorDelegate,
                                     ComposeboxiPadAnimatorDelegate,
                                     ComposeboxNavigationMediatorDelegate,
                                     ComposeboxViewControllerDelegate,
                                     UIViewControllerTransitioningDelegate>

@end

@implementation ComposeboxCoordinator {
  // The coordinator for the composebox.
  ComposeboxInputPlateCoordinator* _aimComposeboxCoordinator;
  // The mediator for the web navigation.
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
  // The active WebState, its last committed URL and the origin of its main
  // frame when the composebox was started, i.e. the initial page. `javascript:`
  // URLs only run if the active tab is still on the initial page, so that a
  // navigation behind the composebox can't make them run on another page. They
  // are captured once in `-start`, so iPad size class re-presentations don't
  // refresh them. Without a main frame, none are captured and `javascript:`
  // URLs don't run.
  web::WebStateID _initialWebStateID;
  GURL _initialLastCommittedURL;
  url::Origin _initialOrigin;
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
  }
  return self;
}

- (void)start {
  if (web::WebState* activeWebState =
          self.browser->GetWebStateList()->GetActiveWebState()) {
    if (web::WebFrame* mainFrame = GetMainWebFrame(activeWebState)) {
      _initialWebStateID = activeWebState->GetUniqueIdentifier();
      _initialLastCommittedURL = activeWebState->GetLastCommittedURL();
      _initialOrigin = mainFrame->GetSecurityOrigin();
    }
  }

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
  _navigationMediator = [[ComposeboxNavigationMediator alloc]
      initWithUrlLoadingBrowserAgent:urlLoadingBrowserAgent];
  _navigationMediator.delegate = self;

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
  [self.baseViewController presentViewController:_viewController
                                        animated:YES
                                      completion:nil];
}

- (void)stopAnimatedWithCompletion:(ProceduralBlock)completion {
  __weak __typeof(self) weakSelf = self;
  auto dismissComplete = ^{
    [weakSelf cleanup];
    if (completion) {
      completion();
    }
  };

  if (!_viewController.presentingViewController) {
    dismissComplete();
    return;
  }

  [_viewController.view endEditing:YES];
  [_viewController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:dismissComplete];
}

- (void)hideComposeboxMenu {
  [_aimComposeboxCoordinator hideComposeboxMenu];
}

- (void)stop {
  if (!_viewController.isBeingDismissed) {
    [_viewController.view endEditing:YES];
    [_viewController.presentingViewController
        dismissViewControllerAnimated:NO
                           completion:nil];
  }
  [self cleanup];
}

- (void)cleanup {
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
  _viewController.view.hidden = YES;
  __weak __typeof(self) weakSelf = self;
  [self.baseViewController
      dismissViewControllerAnimated:NO
                         completion:^{
                           [weakSelf representViewController];
                         }];
}

#pragma mark - ComposeboxNavigationMediatorDelegate

- (void)navigationMediatorDidFinish:
    (ComposeboxNavigationMediator*)navigationMediator {
  [self dismissComposebox];
}

- (void)navigationMediator:(ComposeboxNavigationMediator*)navigationMediator
    wantsToLoadJavaScriptURL:(const GURL&)URL {
  web::WebState* activeWebState =
      self.browser->GetWebStateList()->GetActiveWebState();
  if (![self isOnInitialPage:activeWebState]) {
    return;
  }
  LoadJavaScriptURL(URL, self.browser, activeWebState);
}

#pragma mark - OmniboxStateProvider

- (BOOL)isOmniboxFocused {
  // The omnibox is always considered focused while the composebox coordinator
  // is started, which can be proxied by the presence of the input plate
  // coordinator.
  return _aimComposeboxCoordinator != nil;
}

#pragma mark - Private

// Returns whether `webState` is the WebState that was active when the
// composebox was started, and is still on the initial page.
- (BOOL)isOnInitialPage:(web::WebState*)webState {
  if (!webState || !_initialWebStateID.valid() ||
      webState->GetUniqueIdentifier() != _initialWebStateID) {
    return NO;
  }
  // The script runs in the last committed page.
  if (webState->GetLastCommittedURL() != _initialLastCommittedURL) {
    return NO;
  }
  // Pages with the same URL can have different origins, so also check the
  // origin of the main frame, where the script runs.
  web::WebFrame* mainFrame = GetMainWebFrame(webState);
  if (!mainFrame ||
      !mainFrame->GetSecurityOrigin().IsSameOriginWith(_initialOrigin)) {
    return NO;
  }
  // A pending navigation could commit before the script runs.
  const web::NavigationManager* navigationManager =
      webState->GetNavigationManager();
  return navigationManager && !navigationManager->GetPendingItem();
}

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
  ComposeboxTheme* theme = [self createTheme];
  _viewController.view.hidden = NO;
  _viewController.modalPresentationStyle =
      [self shouldUseIpadPresentationController]
          ? UIModalPresentationCustom
          : UIModalPresentationOverFullScreen;
  [_viewController updateTheme:theme];
  [_aimComposeboxCoordinator updateTheme:theme];
  [self.baseViewController presentViewController:_viewController
                                        animated:NO
                                      completion:nil];
}

#pragma mark - Clipboard checks

- (void)checkClipboardContent {
  ClipboardRecentContent* clipboardRecentContent =
      ClipboardRecentContent::GetInstance();
  if (!clipboardRecentContent) {
    [self onClipboardMatchedTypesReceived:{}];
    return;
  }

  std::set<ClipboardContentType> desired_types = {ClipboardContentType::URL,
                                                  ClipboardContentType::Text,
                                                  ClipboardContentType::Image};
  __weak __typeof(self) weakSelf = self;
  clipboardRecentContent->HasRecentContentFromClipboard(
      desired_types,
      base::BindOnce(^(std::set<ClipboardContentType> matched_types) {
        [weakSelf onClipboardMatchedTypesReceived:matched_types];
      }));
}

- (void)onClipboardMatchedTypesReceived:
    (std::set<ClipboardContentType>)matchedTypes {
  BOOL hasClipboardContent = !matchedTypes.empty();
  [_viewController setExpectsClipboardSuggestion:hasClipboardContent];
}

#pragma mark - ComposeboxAnimationContext

- (UIView*)inputPlateViewForAnimation {
  return [_aimComposeboxCoordinator
              .inputViewController inputPlateViewForAnimation];
}

- (UIView*)closeButtonForAnimation {
  return _viewController.closeButton;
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
