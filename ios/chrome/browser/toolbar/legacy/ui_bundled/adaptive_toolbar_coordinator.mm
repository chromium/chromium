// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/legacy/ui_bundled/adaptive_toolbar_coordinator.h"

#import "base/apple/foundation_util.h"
#import "components/saved_tab_groups/public/tab_group_sync_service.h"
#import "components/saved_tab_groups/public/versioning_message_controller.h"
#import "components/strings/grit/components_strings.h"
#import "components/ukm/ios/ukm_url_recorder.h"
#import "ios/chrome/browser/bubble/model/tab_based_iph_browser_agent.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_util.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_view_controller_presenter.h"
#import "ios/chrome/browser/collaboration/model/messaging/messaging_backend_service_factory.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_ui_updater.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_web_state_utils.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/activity_service_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/popup_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/adaptive_toolbar_coordinator+subclassing.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/adaptive_toolbar_mediator.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/adaptive_toolbar_view_controller.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/adaptive_toolbar_view_controller_delegate.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/legacy_toolbar_button.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/legacy_toolbar_button_factory.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/toolbar_button_actions_handler.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/toolbar_button_visibility_configuration.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "services/metrics/public/cpp/ukm_builders.h"
#import "ui/base/l10n/l10n_util.h"

using tab_groups::TabGroupSyncServiceFactory;
using tab_groups::VersioningMessageController;

@interface AdaptiveToolbarCoordinator () <AdaptiveToolbarViewControllerDelegate>

// Whether this coordinator has been started.
@property(nonatomic, assign) BOOL started;
// Mediator for updating the toolbar when the WebState changes.
@property(nonatomic, strong) AdaptiveToolbarMediator* mediator;
// Actions handler for the toolbar buttons.
@property(nonatomic, strong) ToolbarButtonActionsHandler* actionHandler;

@end

@implementation AdaptiveToolbarCoordinator {
  // Observer that updates `toolbarViewController` for fullscreen events.
  std::unique_ptr<FullscreenUIUpdater> _fullscreenUIUpdater;
  // Bridge to observe the FullscreenBrowserAgent.
  std::unique_ptr<FullscreenBrowserAgentObserverBridge>
      _fullscreenBrowserAgentObserverBridge;
}

@synthesize baseViewController = _baseViewController;

#pragma mark - ChromeCoordinator

- (instancetype)initWithBrowser:(Browser*)browser {
  DCHECK(browser);
  return [super initWithBaseViewController:nil browser:browser];
}

- (void)start {
  if (_started) {
    return;
  }
  Browser* browser = self.browser;

  _started = YES;

  self.viewController.overrideUserInterfaceStyle =
      browser->GetProfile()->IsOffTheRecord() ? UIUserInterfaceStyleDark
                                              : UIUserInterfaceStyleUnspecified;
  self.viewController.layoutGuideCenter = LayoutGuideCenterForBrowser(browser);
  self.viewController.adaptiveDelegate = self;

  self.mediator = [[AdaptiveToolbarMediator alloc]
      initWithMessagingService:collaboration::messaging::
                                   MessagingBackendServiceFactory::
                                       GetForProfile(browser->GetProfile())];
  self.mediator.incognito = browser->GetProfile()->IsOffTheRecord();
  self.mediator.consumer = self.viewController;
  self.mediator.navigationBrowserAgent =
      WebNavigationBrowserAgent::FromBrowser(browser);
  self.mediator.webStateList = browser->GetWebStateList();
  self.mediator.webContentAreaOverlayPresenter =
      OverlayPresenter::FromBrowser(browser, OverlayModality::kWebContentArea);
  self.mediator.templateURLService =
      ios::TemplateURLServiceFactory::GetForProfile(browser->GetProfile());
  self.mediator.actionFactory = [[BrowserActionFactory alloc]
      initWithBrowser:browser
             scenario:kMenuScenarioHistogramToolbarMenu];

  if (IsFullscreenRefactoringEnabled()) {
    _fullscreenBrowserAgentObserverBridge =
        std::make_unique<FullscreenBrowserAgentObserverBridge>(
            self.viewController, FullscreenBrowserAgent::FromBrowser(browser));
  } else {
    _fullscreenUIUpdater = std::make_unique<FullscreenUIUpdater>(
        FullscreenController::FromBrowser(browser), self.viewController);
  }

  self.viewController.menuProvider = self.mediator;

  if ([self hasTabGridButton]) {
    [self displayAppUpdatedIPHIfNeeded];
  }
}

- (void)stop {
  [super stop];
  [self.mediator disconnect];
  self.mediator = nil;
  [self.viewController disconnect];
  _fullscreenUIUpdater = nullptr;
  _fullscreenBrowserAgentObserverBridge = nullptr;
  self.actionHandler.browserCoordinatorHandler = nil;
  self.actionHandler = nil;
  _started = NO;
}

#pragma mark - Public

- (void)setLocationBarViewController:
    (UIViewController*)locationBarViewController {
  self.viewController.locationBarViewController = locationBarViewController;
}

- (void)updateToolbarForSideSwipeSnapshot:(web::WebState*)webState {
  BOOL isNonIncognitoNTP =
      !self.isOffTheRecord && IsVisibleURLNewTabPage(webState);

  [self.mediator updateConsumerForWebState:webState];
  [self.viewController updateForSideSwipeSnapshot:isNonIncognitoNTP];
}

- (void)resetToolbarAfterSideSwipeSnapshot {
  [self.mediator updateConsumerForWebState:self.browser->GetWebStateList()
                                               ->GetActiveWebState()];
  [self.viewController resetAfterSideSwipeSnapshot];
}

- (void)showPrerenderingAnimation {
  [self.viewController showPrerenderingAnimation];
}

- (void)setControlButtonsHiddenForVerticalSidebar:(BOOL)hidden {
  [self.viewController setControlButtonsHiddenForVerticalSidebar:hidden];
}

#pragma mark - AdaptiveToolbarViewControllerDelegate

- (void)exitFullscreen:
    (FullscreenModeTransitionTrigger)fullscreenTransitionTrigger {
  if (IsFullscreenRefactoringEnabled()) {
    id<FullscreenCommands> fullscreenHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), FullscreenCommands);
    [fullscreenHandler
        exitForceFullscreenWithTrigger:fullscreenTransitionTrigger];
    [fullscreenHandler exitFullscreenWithTrigger:fullscreenTransitionTrigger
                                        animated:YES];
  } else {
    FullscreenController* fullscreenController =
        FullscreenController::FromBrowser(self.browser);
    if (fullscreenController->IsForceFullscreenMode()) {
      fullscreenController->ExitForceFullscreenMode(
          fullscreenTransitionTrigger);
    } else {
      fullscreenController->ExitFullscreen(fullscreenTransitionTrigger);
    }
  }

  web::WebState* webState =
      self.browser->GetWebStateList()->GetActiveWebState();
  ukm::SourceId sourceID = ukm::GetSourceIdForWebStateDocument(webState);
  if (sourceID != ukm::kInvalidSourceId) {
    ukm::builders::IOS_FullscreenActions(sourceID)
        .SetHasExitedManually(true)
        .Record(ukm::UkmRecorder::Get());
  }
}

- (BOOL)isReaderModeActive {
  web::WebState* webState =
      self.browser->GetWebStateList()->GetActiveWebState();
  return IsReaderModeActiveInWebState(webState);
}

#pragma mark - NewTabPageControllerDelegate

- (void)setScrollProgressForTabletOmnibox:(CGFloat)progress {
  [self.viewController setScrollProgressForTabletOmnibox:progress];
}

- (UIResponder<UITextInput>*)fakeboxScribbleForwardingTarget {
  // Implemented in `ToolbarCoordinator`.
  return nil;
}


#pragma mark - ToolbarCommands

- (void)triggerToolbarSlideInAnimation {
  // Implemented in primary and secondary toolbars directly.
}

- (void)indicateLensOverlayVisible:(BOOL)lensOverlayVisible {
  // NO-OP
}

- (void)focusLocationBarForVoiceOver {
  // This is used in a refactoring where this class is not instantiated.
  NOTREACHED();
}

#pragma mark - ToolbarCoordinatee

- (id<PopupMenuUIUpdating>)popupMenuUIUpdater {
  return self.viewController;
}

#pragma mark - Protected

- (LegacyToolbarButtonFactory*)buttonFactoryWithType:(ToolbarType)type {
  BOOL isIncognito = self.isOffTheRecord;
  ToolbarStyle style =
      isIncognito ? ToolbarStyle::kIncognito : ToolbarStyle::kNormal;

  ToolbarButtonActionsHandler* actionHandler =
      [[ToolbarButtonActionsHandler alloc] init];

  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();

  actionHandler.sceneHandler = HandlerForProtocol(dispatcher, SceneCommands);
  actionHandler.activityHandler =
      HandlerForProtocol(dispatcher, ActivityServiceCommands);
  actionHandler.menuHandler = HandlerForProtocol(dispatcher, PopupMenuCommands);
  actionHandler.browserCoordinatorHandler =
      HandlerForProtocol(dispatcher, BrowserCoordinatorCommands);

  actionHandler.incognito = isIncognito;
  actionHandler.navigationAgent =
      WebNavigationBrowserAgent::FromBrowser(self.browser);
  actionHandler.tabBasedIPHAgent =
      TabBasedIPHBrowserAgent::FromBrowser(self.browser);

  self.actionHandler = actionHandler;

  LegacyToolbarButtonFactory* buttonFactory =
      [[LegacyToolbarButtonFactory alloc] initWithStyle:style];
  buttonFactory.actionHandler = actionHandler;
  if (IsPageActionMenuEnabled()) {
    buttonFactory.geminiHandler =
        HandlerForProtocol(dispatcher, GeminiCommands);
  }
  buttonFactory.visibilityConfiguration =
      [[ToolbarButtonVisibilityConfiguration alloc] initWithType:type];

  return buttonFactory;
}

- (BOOL)hasTabGridButton {
  // Implemented in primary and secondary toolbars directly.
  return NO;
}

#pragma mark - Private

// Returns the versioning message controller, if any.
- (VersioningMessageController*)versioningMessageController {
  CHECK(self.browser);
  auto* tabGroupSyncService =
      TabGroupSyncServiceFactory::GetForProfile(self.browser->GetProfile());
  if (!tabGroupSyncService) {
    return nullptr;
  }
  return tabGroupSyncService->GetVersioningMessageController();
}

// Called to check whether to show the app-updated IPH and show it if needed.
- (void)displayAppUpdatedIPHIfNeeded {
  CHECK([self hasTabGridButton]);

  auto* versioningMessageController = [self versioningMessageController];
  if (!versioningMessageController) {
    return;
  }

  __weak __typeof(self) weakSelf = self;
  versioningMessageController->ShouldShowMessageUiAsync(
      VersioningMessageController::MessageType::VERSION_UPDATED_MESSAGE,
      base::BindOnce(
          [](AdaptiveToolbarCoordinator* coordinator, bool shouldShow) {
            if (shouldShow) {
              [coordinator displayAppUpdatedIPH];
            }
          },
          weakSelf));
}

// Called when the app-updated IPH should actually be shown.
- (void)displayAppUpdatedIPH {
  CHECK([self hasTabGridButton]);

  // Anchor to the visible tab grid button, which owns the guide: this
  // toolbar's, or the vertical sidebar's (iPhone Duo folded) while it hides
  // this toolbar's. Point to it from the middle of the window.
  UIView* button = [self.viewController.layoutGuideCenter
                       referencedViewUnderName:kTabSwitcherGuide]
                       ?: [self.viewController tabGridButton];
  // This runs asynchronously, by when the button may have left the window
  // (e.g. the sidebar hid when unfolding) or be hidden. It may also not be laid
  // out yet. Showing the IPH anyway would use it up without pointing at the
  // button.
  UIWindow* window = button.window;
  if (!window || button.hidden) {
    return;
  }
  CGRect frameInWindow = [button convertRect:button.bounds toView:nil];
  if (CGRectIsEmpty(frameInWindow)) {
    return;
  }
  CGRect windowBounds = window.bounds;
  CGFloat windowWidth = CGRectGetWidth(windowBounds);
  CGFloat buttonMidX = CGRectGetMidX(frameInWindow);
  BOOL shouldPointArrowDown =
      CGRectGetMidY(frameInWindow) > CGRectGetMidY(windowBounds);
  // Extend the bubble away from the closer edge, so that it fits: the
  // sidebar's button can be on either edge (e.g. on the left in LTR).
  BubbleAlignment alignment =
      bubble_util::IsInLeadingHalf(buttonMidX, windowWidth)
          ? BubbleAlignmentTopOrLeading
          : BubbleAlignmentBottomOrTrailing;

  // Present the IPH.
  NSString* IPHTitle = l10n_util::GetNSString(
      IDS_COLLABORATION_SHARED_TAB_GROUPS_AVAILABLE_AGAIN_IPH_MESSAGE);
  BubbleViewControllerPresenter* presenter =
      [[BubbleViewControllerPresenter alloc]
               initWithText:IPHTitle
                      title:nil
             arrowDirection:shouldPointArrowDown ? BubbleArrowDirectionDown
                                                 : BubbleArrowDirectionUp
                  alignment:alignment
                 bubbleType:BubbleViewTypeDefault
            pageControlPage:BubblePageControlPageNone
          dismissalCallback:nil];
  presenter.voiceOverAnnouncement = IPHTitle;

  // Keep the anchor far enough from the screen's edges for the bubble to fit:
  // the sidebar's button is next to one.
  CGPoint anchorPoint = CGPointMake(
      bubble_util::AnchorXKeepingBubbleOnScreen(buttonMidX, windowWidth),
      shouldPointArrowDown ? CGRectGetMinY(frameInWindow)
                           : CGRectGetMaxY(frameInWindow));
  if (![presenter canPresentInView:self.baseViewController.view
                       anchorPoint:anchorPoint]) {
    return;
  }

  [presenter presentInViewController:self.baseViewController
                         anchorPoint:anchorPoint];

  // Notify that the message has been displayed.
  auto* versioningMessageController = [self versioningMessageController];
  CHECK(versioningMessageController);
  versioningMessageController->OnMessageUiShown(
      VersioningMessageController::MessageType::VERSION_UPDATED_MESSAGE);
}

@end
