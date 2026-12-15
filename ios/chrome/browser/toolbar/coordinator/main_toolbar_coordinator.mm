// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/coordinator/main_toolbar_coordinator.h"

#import "base/apple/foundation_util.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "components/omnibox/browser/omnibox_pref_names.h"
#import "components/omnibox/common/omnibox_features.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/banner_promo/model/default_browser_banner_promo_app_agent.h"
#import "ios/chrome/browser/bubble/model/tab_based_iph_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_ui_updater.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_browser_agent.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/location_bar/ui_bundled/location_bar_coordinator.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/orchestrator/ui_bundled/omnibox_focus_orchestrator.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presentation_context.h"
#import "ios/chrome/browser/prerender/model/prerender_browser_agent.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/browser_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/url/url_util.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/activity_service_commands.h"
#import "ios/chrome/browser/shared/public/commands/actor_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/contextual_panel_entrypoint_commands.h"
#import "ios/chrome/browser/shared/public/commands/custom_leading_view_type.h"
#import "ios/chrome/browser/shared/public/commands/find_in_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/guided_tour_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/location_bar_badge_commands.h"
#import "ios/chrome/browser/shared/public/commands/new_tab_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_action_menu_entry_point_commands.h"
#import "ios/chrome/browser/shared/public/commands/popup_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_chip_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/commands/text_zoom_commands.h"
#import "ios/chrome/browser/shared/public/commands/toolbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_view.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/toolbar/coordinator/buttons/toolbar_buttons_mediator.h"
#import "ios/chrome/browser/toolbar/coordinator/main_toolbar_mediator.h"
#import "ios/chrome/browser/toolbar/coordinator/toolbar_mediator.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/adaptive_toolbar_view_controller.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/legacy_toolbar_mediator.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/primary_toolbar_coordinator.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/primary_toolbar_view_controller_delegate.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_constants.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_omnibox_consumer.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_type.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_utils.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/secondary_toolbar_coordinator.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/toolbar_coordinatee.h"
#import "ios/chrome/browser/toolbar/tab_group/coordinator/tab_group_indicator_coordinator.h"
#import "ios/chrome/browser/toolbar/tab_group/ui/tab_group_indicator_constants.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_actions.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_factory.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_utils.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_view_controller.h"
#import "ios/chrome/browser/toolbar/ui/vertical_sidebar_view_controller.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/components/webui/web_ui_url_constants.h"
#import "ios/web/public/web_state.h"
#import "ui/base/l10n/l10n_util.h"

namespace layout_state {
class MainToolbarCoordinatorPassKeyFactory {
 public:
  static base::PassKey<MainToolbarCoordinatorPassKeyFactory> CreateKey() {
    return base::PassKey<MainToolbarCoordinatorPassKeyFactory>();
  }
};
}  // namespace layout_state

namespace {
// Extra vertical spacing when the banner promo is active on split mode.
constexpr CGFloat kBannerPromoVerticalSpacing = 8;

// Helper function to extract a slice from `cgImage` at `pixelRect`
// and stretch it to fill `drawRect` in the current graphics context.
void StretchImageEdge(CGImageRef cgImage,
                      CGRect pixelRect,
                      CGRect drawRect,
                      CGFloat scale) {
  CGImageRef slice = CGImageCreateWithImageInRect(cgImage, pixelRect);
  if (slice) {
    // Orientation is generally Up for view snapshots; scale ensures correct
    // point sizing.
    UIImage* edgeImage = [UIImage imageWithCGImage:slice
                                             scale:scale
                                       orientation:UIImageOrientationUp];
    [edgeImage drawInRect:drawRect];
    CGImageRelease(slice);
  }
}

// Returns a new image created by stretching the left and right edges of the
// provided `snapshot` to fill `targetWidth`. The original `snapshot` is drawn
// at the given `xOffset`.
UIImage* PadImageWithEdgeStretching(UIImage* snapshot,
                                    CGFloat xOffset,
                                    CGFloat targetWidth) {
  CGFloat height = snapshot.size.height;
  if (height <= 0 || targetWidth <= snapshot.size.width) {
    return snapshot;
  }

  UIGraphicsImageRendererFormat* format =
      [UIGraphicsImageRendererFormat defaultFormat];
  format.scale = snapshot.scale;
  format.opaque = NO;

  UIGraphicsImageRenderer* renderer = [[UIGraphicsImageRenderer alloc]
      initWithSize:CGSizeMake(targetWidth, height)
            format:format];

  return [renderer imageWithActions:^(
                       UIGraphicsImageRendererContext* UIContext) {
    [snapshot drawAtPoint:CGPointMake(xOffset, 0)];

    CGImageRef cgImage = snapshot.CGImage;
    if (!cgImage || CGImageGetWidth(cgImage) == 0) {
      return;
    }
    size_t pixelWidth = CGImageGetWidth(cgImage);
    size_t pixelHeight = CGImageGetHeight(cgImage);

    // Stretch left edge.
    if (xOffset > 0) {
      CGRect leftPixelRect = CGRectMake(0, 0, 1, pixelHeight);
      CGRect leftDrawRect = CGRectMake(0, 0, xOffset, height);
      StretchImageEdge(cgImage, leftPixelRect, leftDrawRect, snapshot.scale);
    }

    // Stretch right edge.
    CGFloat rightEdge = xOffset + snapshot.size.width;
    if (rightEdge < targetWidth) {
      CGRect rightPixelRect = CGRectMake(pixelWidth - 1, 0, 1, pixelHeight);
      CGRect rightDrawRect =
          CGRectMake(rightEdge, 0, targetWidth - rightEdge, height);
      StretchImageEdge(cgImage, rightPixelRect, rightDrawRect, snapshot.scale);
    }
  }];
}

// Helper function to return the domain passkey used to mutate the layout state.
inline LayoutStateToolbarPassKey PassKey() {
  return layout_state::MainToolbarCoordinatorPassKeyFactory::CreateKey();
}
}  // namespace

@interface MainToolbarCoordinator () <BrowserLayoutStateObserver,
                                      ContextualPanelEntrypointCommands,
                                      FullscreenBrowserAgentObserving,
                                      GuidedTourCommands,
                                      LocationBarBadgeCommands,
                                      PageActionMenuEntryPointCommands,
                                      PrimaryToolbarViewControllerDelegate,
                                      ReaderModeChipCommands,
                                      LegacyToolbarMediatorDelegate,
                                      ToolbarButtonsMediatorDelegate,
                                      ToolbarCommands,
                                      ToolbarMediatorDelegate>

/// Whether this coordinator has been started.
@property(nonatomic, assign) BOOL started;
/// Coordinator for the location bar containing the omnibox.
@property(nonatomic, strong) LocationBarCoordinator* locationBarCoordinator;
/// Coordinator for the primary toolbar at the top of the screen.
@property(nonatomic, strong)
    PrimaryToolbarCoordinator* primaryToolbarCoordinator;
/// Coordinator for the secondary toolbar at the bottom of the screen.
@property(nonatomic, strong)
    SecondaryToolbarCoordinator* secondaryToolbarCoordinator;

/// Mediator observing WebStateList for toolbars.
@property(nonatomic, strong) LegacyToolbarMediator* legacyToolbarMediator;
/// Orchestrator for the omnibox focus animation.
@property(nonatomic, strong) OmniboxFocusOrchestrator* orchestrator;
/// Whether the omnibox is currently focused.
@property(nonatomic, assign) BOOL locationBarFocused;

@end

@implementation MainToolbarCoordinator {
  // The mediator for this coordinator.
  MainToolbarMediator* _mainToolbarMediator;
  // The layout state for the browser.
  __weak BrowserLayoutState* _browserLayoutState;
  /// Type of toolbar containing the omnibox. Unlike
  /// `_steadyStateOmniboxPosition`, this tracks the omnibox position at all
  /// time.
  ToolbarType _omniboxPosition;
  /// Type of the toolbar that contains the omnibox when it's not focused. The
  /// animation of focusing/defocusing the omnibox changes depending on this
  /// position.
  ToolbarType _steadyStateOmniboxPosition;
  //// Indicates whether the focus came from a tap on the NTP's fakebox.
  BOOL _focusedFromFakebox;
  /// Indicates whether the fakebox was pinned on last signal to focus from
  /// the fakebox.
  BOOL _fakeboxPinned;
  /// Command handler for showing the IPH.
  id<HelpCommands> _helpHandler;
  /// Mediator for the state of the toolbars' control buttons, shared by the
  /// surfaces showing them. Only used by the vertical sidebar in the Legacy
  /// IA, so only created on iPhone Duo there.
  ToolbarButtonsMediator* _toolbarButtonsMediator;
  /// Actions of the toolbars' control buttons, shared by the surfaces showing
  /// them.
  ToolbarButtonActions* _toolbarButtonActions;
  /// Vertical sidebar showing the toolbars' control buttons in the system
  /// vertical bar column (iPhone Duo folded), or nil elsewhere.
  VerticalSidebarViewController* _verticalSidebarViewController;
  /// Top toolbar mediator.
  ToolbarMediator* _topToolbarMediator;
  /// Top toolbar view controller.
  ToolbarViewController* _topToolbarViewController;
  /// Fullscreen UI Updater for the top toolbar.
  std::unique_ptr<FullscreenUIUpdater> _topToolbarFullscreenUIUpdater;
  /// Top location bar coordinator.
  LocationBarCoordinator* _topLocationBarCoordinator;
  /// Top text-only location bar coordinator.
  LocationBarCoordinator* _topTextOnlyLocationBarCoordinator;
  /// Coordinator for the tab group indicator.
  TabGroupIndicatorCoordinator* _tabGroupIndicatorCoordinator;
  /// Bottom toolbar mediator.
  ToolbarMediator* _bottomToolbarMediator;
  /// Bottom toolbar view controller.
  ToolbarViewController* _bottomToolbarViewController;
  /// Observer for fullscreen layout calculations.
  std::unique_ptr<FullscreenBrowserAgentObserverBridge> _fullscreenObserver;
  std::unique_ptr<FullscreenUIUpdater> _bottomToolbarFullscreenUIUpdater;
  /// Bottom location bar coordinator.
  LocationBarCoordinator* _bottomLocationBarCoordinator;
  /// Bottom text-only location bar coordinator.
  LocationBarCoordinator* _bottomTextOnlyLocationBarCoordinator;
}

- (instancetype)initWithBrowser:(Browser*)browser {
  CHECK(browser);
  self = [super initWithBaseViewController:nil browser:browser];
  if (self) {
    // Initialize both coordinators here as they might be referenced before
    // `start`.
    _primaryToolbarCoordinator =
        [[PrimaryToolbarCoordinator alloc] initWithBrowser:browser];
    _secondaryToolbarCoordinator =
        [[SecondaryToolbarCoordinator alloc] initWithBrowser:browser];

    [self.browser->GetCommandDispatcher()
        startDispatchingToTarget:self
                     forProtocol:@protocol(ToolbarCommands)];

    _helpHandler =
        HandlerForProtocol(browser->GetCommandDispatcher(), HelpCommands);
  }
  return self;
}

- (void)start {
  if (self.started) {
    return;
  }
  // Set a default position, overridden by `setInitialOmniboxPosition` below.
  _omniboxPosition = ToolbarType::kPrimary;
  const bool nextIAEnabled = IsChromeNextIaEnabled();

  Browser* browser = self.browser;
  _browserLayoutState = browser->GetBrowserLayoutState();
  [_browserLayoutState addObserver:self];
  [browser->GetCommandDispatcher()
      startDispatchingToTarget:self
                   forProtocol:@protocol(FakeboxFocuser)];

  if (IsBestOfAppGuidedTourEnabled() && !nextIAEnabled) {
    [self.browser->GetCommandDispatcher()
        startDispatchingToTarget:self
                     forProtocol:@protocol(GuidedTourCommands)];
  }

  WebStateList* webStateList = browser->GetWebStateList();
  self.legacyToolbarMediator = [[LegacyToolbarMediator alloc]
      initWithWebStateList:webStateList
               isIncognito:browser->GetProfile()->IsOffTheRecord()];
  self.legacyToolbarMediator.delegate = self;

  _mainToolbarMediator = [[MainToolbarMediator alloc]
         initWithPrefService:GetApplicationContext()->GetLocalState()
          browserLayoutState:_browserLayoutState
                webStateList:webStateList
      readerModeBrowserAgent:ReaderModeBrowserAgent::FromBrowser(browser)];
  [browser->GetCommandDispatcher()
      startDispatchingToTarget:self
                   forProtocol:@protocol(ReaderModeChipCommands)];
  BOOL isToolbarAtBottom = [self isToolbarPositionBottom];
  const bool duoVerticalBarSupported = IsDuoVerticalBarSupported();

  // The Legacy toolbars have their own pipeline for their buttons, so only the
  // vertical sidebar needs this one in the Legacy IA.
  if (nextIAEnabled || duoVerticalBarSupported) {
    [self createToolbarButtonsMediatorAndActions];
  }
  // On iPhone Duo, the vertical sidebar shows the control buttons whenever the
  // device is folded, so it's part of the app for its whole lifetime.
  if (duoVerticalBarSupported) {
    _verticalSidebarViewController = [self createVerticalSidebarViewController];
  }

  if (nextIAEnabled) {
    _topLocationBarCoordinator =
        [self createLocationBarCoordinatorActive:!isToolbarAtBottom
                                     topPosition:YES
                                        textOnly:NO];
    if (IsGlassToolbarEnabled()) {
      _topTextOnlyLocationBarCoordinator =
          [self createLocationBarCoordinatorActive:!isToolbarAtBottom
                                       topPosition:YES
                                          textOnly:YES];
    }
    _topToolbarMediator = [self createToolbarMediatorTopPosition:YES];
    _topToolbarViewController =
        [self createToolbarViewControllerForMediator:_topToolbarMediator
                                         locationBar:_topLocationBarCoordinator
                                 textOnlyLocationBar:
                                     _topTextOnlyLocationBarCoordinator
                                         topPosition:YES];
    _tabGroupIndicatorCoordinator = [[TabGroupIndicatorCoordinator alloc]
        initWithBaseViewController:self.baseViewController
                           browser:browser];
    _tabGroupIndicatorCoordinator.toolbarHeightDelegate =
        self.toolbarHeightDelegate;
    [_tabGroupIndicatorCoordinator start];
    [_topToolbarMediator
        setUICurrentlySupportsPromo:!_tabGroupIndicatorCoordinator.viewVisible];
    [_topToolbarViewController
        setTabGroupIndicatorView:_tabGroupIndicatorCoordinator.view];

    if (!IsFullscreenRefactoringEnabled()) {
      _topToolbarFullscreenUIUpdater = std::make_unique<FullscreenUIUpdater>(
          FullscreenController::FromBrowser(browser),
          _topToolbarViewController);
    } else {
      _fullscreenObserver =
          std::make_unique<FullscreenBrowserAgentObserverBridge>(
              self, FullscreenBrowserAgent::FromBrowser(browser));
    }

    if (!IsLocationBarPerformanceImprovementsEnabled() ||
        IsBottomOmniboxAvailable()) {
      _bottomLocationBarCoordinator =
          [self createLocationBarCoordinatorActive:isToolbarAtBottom
                                       topPosition:NO
                                          textOnly:NO];
      if (IsGlassToolbarEnabled()) {
        _bottomTextOnlyLocationBarCoordinator =
            [self createLocationBarCoordinatorActive:isToolbarAtBottom
                                         topPosition:NO
                                            textOnly:YES];
      }
    }
    _bottomToolbarMediator = [self createToolbarMediatorTopPosition:NO];
    _bottomToolbarViewController = [self
        createToolbarViewControllerForMediator:_bottomToolbarMediator
                                   locationBar:_bottomLocationBarCoordinator
                           textOnlyLocationBar:
                               _bottomTextOnlyLocationBarCoordinator
                                   topPosition:NO];
    if (!IsFullscreenRefactoringEnabled()) {
      _bottomToolbarFullscreenUIUpdater = std::make_unique<FullscreenUIUpdater>(
          FullscreenController::FromBrowser(browser),
          _bottomToolbarViewController);
    }

    LayoutGuideCenter* layoutGuideCenter = LayoutGuideCenterForBrowser(browser);
    [layoutGuideCenter referenceView:_topToolbarViewController.view
                           underName:kPrimaryToolbarGuide];
    [layoutGuideCenter
        referenceView:_topLocationBarCoordinator.locationBarViewController.view
            underName:kTopOmniboxGuide];
    [layoutGuideCenter referenceView:_bottomToolbarViewController.view
                           underName:kSecondaryToolbarGuide];

    [self.browser->GetCommandDispatcher()
        startDispatchingToTarget:self
                     forProtocol:@protocol(ContextualPanelEntrypointCommands)];
    [self.browser->GetCommandDispatcher()
        startDispatchingToTarget:self
                     forProtocol:@protocol(LocationBarBadgeCommands)];
    if (IsPageActionMenuEnabled()) {
      [browser->GetCommandDispatcher()
          startDispatchingToTarget:self
                       forProtocol:@protocol(PageActionMenuEntryPointCommands)];
    }
    [self updateLayoutForToolbarPosition:_browserLayoutState.toolbarPosition];
    self.started = YES;
    return;
  }

  self.locationBarCoordinator =
      [[LocationBarCoordinator alloc] initWithBrowser:browser];
  self.locationBarCoordinator.delegate = self.omniboxFocusDelegate;
  self.locationBarCoordinator.popupPresenterDelegate =
      self.popupPresenterDelegate;
  [self.locationBarCoordinator start];

  self.primaryToolbarCoordinator.viewControllerDelegate = self;
  self.primaryToolbarCoordinator.toolbarHeightDelegate =
      self.toolbarHeightDelegate;
  [self.primaryToolbarCoordinator start];
  self.secondaryToolbarCoordinator.toolbarHeightDelegate =
      self.toolbarHeightDelegate;
  [self.secondaryToolbarCoordinator start];

  self.orchestrator = [[OmniboxFocusOrchestrator alloc] init];
  [self updateOrchestratorAnimatee];

  if (IsBottomOmniboxAvailable()) {
    [self.legacyToolbarMediator setInitialOmniboxPosition];
  } else {
    [self.primaryToolbarCoordinator
        setLocationBarViewController:self.locationBarCoordinator
                                         .locationBarViewController];
  }

  // Force the initial layout setup to ensure the view hierarchy is constructed
  // and the location bar view is loaded before setting up the command
  // dispatchers.
  [self updateLayoutForToolbarPosition:_browserLayoutState.toolbarPosition];

  if (IsPageActionMenuEnabled()) {
    [self.locationBarCoordinator setPageActionMenuEntryPointDispatcher];
  }

  [self updateToolbarsLayout];

  self.started = YES;
}

- (void)stop {
  if (!self.started) {
    return;
  }

  [_toolbarButtonsMediator disconnect];
  _toolbarButtonsMediator = nil;
  _toolbarButtonActions = nil;
  _verticalSidebarViewController = nil;

  if (IsChromeNextIaEnabled()) {
    [_topToolbarMediator disconnect];
    _topToolbarMediator = nil;
    [_topLocationBarCoordinator stop];
    _topLocationBarCoordinator = nil;
    [_topTextOnlyLocationBarCoordinator stop];
    _topTextOnlyLocationBarCoordinator = nil;
    _topToolbarViewController = nil;
    _fullscreenObserver = nullptr;
    _topToolbarFullscreenUIUpdater = nullptr;

    [_tabGroupIndicatorCoordinator stop];

    [_bottomToolbarMediator disconnect];
    _bottomToolbarMediator = nil;
    [_bottomLocationBarCoordinator stop];
    _bottomLocationBarCoordinator = nil;
    [_bottomTextOnlyLocationBarCoordinator stop];
    _bottomTextOnlyLocationBarCoordinator = nil;
    _bottomToolbarViewController = nil;
    _bottomToolbarFullscreenUIUpdater = nullptr;
  }

  self.orchestrator.editViewAnimatee = nil;
  self.orchestrator.locationBarAnimatee = nil;
  self.orchestrator = nil;

  [self.primaryToolbarCoordinator stop];
  self.primaryToolbarCoordinator.viewControllerDelegate = nil;
  self.primaryToolbarCoordinator = nil;

  [self.secondaryToolbarCoordinator stop];
  self.secondaryToolbarCoordinator = nil;

  [self.locationBarCoordinator stop];
  self.locationBarCoordinator.popupPresenterDelegate = nil;
  self.locationBarCoordinator = nil;

  [self.legacyToolbarMediator disconnect];
  self.legacyToolbarMediator.omniboxConsumer = nil;
  self.legacyToolbarMediator.delegate = nil;
  self.legacyToolbarMediator = nil;

  [_mainToolbarMediator disconnect];
  _mainToolbarMediator = nil;

  [_browserLayoutState removeObserver:self];
  _browserLayoutState = nil;
  [self.browser->GetCommandDispatcher() stopDispatchingToTarget:self];
  self.started = NO;
}

#pragma mark - Public

- (UIViewController*)baseViewController {
  return self.primaryToolbarCoordinator.baseViewController;
}

- (void)setBaseViewController:(UIViewController*)baseViewController {
  self.primaryToolbarCoordinator.baseViewController = baseViewController;
  self.secondaryToolbarCoordinator.baseViewController = baseViewController;
}

- (UIViewController*)verticalSidebarViewController {
  return _verticalSidebarViewController;
}

- (UIViewController*)primaryToolbarViewController {
  if (IsChromeNextIaEnabled()) {
    return _topToolbarViewController;
  }
  return self.primaryToolbarCoordinator.viewController;
}

- (UIViewController*)secondaryToolbarViewController {
  if (IsChromeNextIaEnabled()) {
    return _bottomToolbarViewController;
  }
  return self.secondaryToolbarCoordinator.viewController;
}

- (UIView*)shareButton {
  return self.primaryToolbarCoordinator.shareButton;
}

- (void)setVerticalSidebarActive:(BOOL)active {
  VerticalSidebarViewController* sidebar = _verticalSidebarViewController;
  CHECK(sidebar);
  if (sidebar.active == active) {
    return;
  }
  // Only one button owns each named layout guide: the toolbars release them by
  // hiding their buttons before the sidebar takes them, and the sidebar
  // releases them before the toolbars show their buttons again.
  if (active) {
    [self setToolbarControlButtonsHiddenForVerticalSidebar:YES];
    if (!IsChromeNextIaEnabled()) {
      // The Legacy toolbar's hidden share button may have released the share
      // guide, which the omnibox's share button, shown while folded, takes
      // back. The Next IA toolbar hides its share button whenever the omnibox
      // shows one, so the guide is never contested there.
      [self.locationBarCoordinator updateShareButtonGuide];
    }
    // Activating the sidebar loads its view, so it must happen before the
    // sidebar is synced as a consumer.
    sidebar.active = YES;
    [_toolbarButtonsMediator addConsumer:sidebar];
  } else {
    sidebar.active = NO;
    [self setToolbarControlButtonsHiddenForVerticalSidebar:NO];
    [_toolbarButtonsMediator removeConsumer:sidebar];
  }
}

- (void)setVerticalSidebarOuterEdge:(UIRectEdge)outerEdge {
  CHECK(_verticalSidebarViewController);
  _verticalSidebarViewController.view.outerEdge = outerEdge;
}

// Public and in `ToolbarMediatorDelegate`.
- (void)updateToolbar {
  web::WebState* webState =
      self.browser->GetWebStateList()->GetActiveWebState();
  if (!webState) {
    return;
  }

  // Please note, this notion of isLoading is slightly different from WebState's
  // IsLoading().
  BOOL isToolbarLoading =
      webState->IsLoading() &&
      !webState->GetLastCommittedURL().SchemeIs(kChromeUIScheme);

  if (self.isLoadingPrerenderer && isToolbarLoading) {
    for (id<ToolbarCoordinatee> coordinator in self.coordinators) {
      [coordinator showPrerenderingAnimation];
    }
  }

  id<FindInPageCommands> findInPageCommandsHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), FindInPageCommands);
  [findInPageCommandsHandler showFindUIIfActive];

  id<TextZoomCommands> textZoomCommandsHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), TextZoomCommands);
  [textZoomCommandsHandler showTextZoomUIIfActive];

  BOOL isNTP = IsVisibleURLNewTabPage(webState);
  BOOL isOffTheRecord = self.isOffTheRecord;
  BOOL canShowTabStrip = CanShowTabStrip(self.traitEnvironment);

  if (!IsChromeNextIaEnabled()) {
    // Hide the toolbar when displaying content suggestions without the tab
    // strip, without the focused omnibox, only when in split toolbar mode.
    BOOL hideToolbar = isNTP && !isOffTheRecord && ![self inEditState] &&
                       !canShowTabStrip &&
                       IsSplitToolbarMode(self.traitEnvironment);

    self.primaryToolbarViewController.view.hidden = hideToolbar;
  }
}

- (void)updateToolbarPositionForActiveBrowser {
  if (IsChromeNextIaEnabled()) {
    return;
  }
  [self.legacyToolbarMediator setInitialOmniboxPosition];
}

- (BOOL)isLoadingPrerenderer {
  if (!_started) {
    return NO;
  }

  PrerenderBrowserAgent* prerenderBrowserAgent =
      PrerenderBrowserAgent::FromBrowser(self.browser);
  return prerenderBrowserAgent && prerenderBrowserAgent->IsInsertingPrerender();
}

- (void)setToolbarHeightDelegate:(id<ToolbarHeightDelegate>)delegate {
  _toolbarHeightDelegate = delegate;
  _topToolbarViewController.toolbarHeightDelegate = delegate;
  _bottomToolbarViewController.toolbarHeightDelegate = delegate;
}

#pragma mark Omnibox and LocationBar

- (void)transitionToLocationBarFocusedState:(BOOL)focused
                                 completion:(ProceduralBlock)completion {
  CHECK(!IsChromeNextIaEnabled());
  // Disable infobarBanner overlays when focusing the omnibox as they overlap
  // with primary toolbar.
  OverlayPresentationContext* infobarBannerContext =
      OverlayPresentationContext::FromBrowser(self.browser,
                                              OverlayModality::kInfobarBanner);
  if (infobarBannerContext) {
    infobarBannerContext->SetUIDisabled(focused);
  }

  if (self.traitEnvironment.traitCollection.verticalSizeClass ==
      UIUserInterfaceSizeClassUnspecified) {
    return;
  }
  [self.legacyToolbarMediator locationBarFocusChangedTo:focused];

  BOOL animateTransition =
      (_steadyStateOmniboxPosition == ToolbarType::kPrimary);

  BOOL toolbarExpanded = focused && !CanShowTabStrip(self.traitEnvironment);
  [self.orchestrator transitionToStateOmniboxFocused:focused
                                     toolbarExpanded:toolbarExpanded
                                             trigger:[self omniboxFocusTrigger]
                                            animated:animateTransition
                                          completion:completion];

  [self.primaryToolbarCoordinator.viewController setLocationBarFocused:focused];
  [self.secondaryToolbarCoordinator.viewController
      setLocationBarFocused:focused];
  self.locationBarFocused = focused;
}

- (BOOL)isOmniboxFirstResponder {
  CHECK(!IsChromeNextIaEnabled());
  return [self.locationBarCoordinator isOmniboxFirstResponder];
}

- (BOOL)showingOmniboxPopup {
  CHECK(!IsChromeNextIaEnabled());
  return [self.locationBarCoordinator showingOmniboxPopup];
}

- (void)setBottomOmniboxOffsetForPopup:(CGFloat)bottomOffset {
  [self.legacyToolbarMediator setBottomOmniboxOffsetForPopup:bottomOffset];
}

#pragma mark ToolbarHeightProviding

- (CGFloat)collapsedPrimaryToolbarHeight {
  if (IsChromeNextIaEnabled()) {
    if ([self isToolbarHidden:_topToolbarViewController.view]) {
      // TODO(crbug.com/40279063): Find out why primary toolbar height cannot be
      // zero. This is a temporary fix for the pdf bug.
      return IsFullscreenRefactoringEnabled() ? 0.0 : 1.0;
    }
    if ([self isToolbarPositionBottom]) {
      // TODO(crbug.com/40279063): Find out why primary toolbar height cannot be
      // zero. This is a temporary fix for the pdf bug.
      return IsFullscreenRefactoringEnabled() ? 0 : 1;
    }
    if (CanShowTabStrip(self.traitEnvironment)) {
      return kTopToolbarIPadHeightFullscreen;
    }
    if (IsGlassToolbarEnabled()) {
      return kGlassCollapsedHeight + 2 * kGlassFullscreenMargin;
    }
    if (!IsSplitToolbarMode(self.traitEnvironment)) {
      return kToolbarHeightFullscreen;
    }
    return kTopToolbarIPhonePortraitHeightFullscreen;
  }
  if (_omniboxPosition == ToolbarType::kSecondary) {
    // TODO(crbug.com/40279063): Find out why primary toolbar height cannot be
    // zero. This is a temporary fix for the pdf bug.
    return IsFullscreenRefactoringEnabled() ? 0.0 : 1.0;
  }

  return ToolbarCollapsedHeight(
      self.traitEnvironment.traitCollection.preferredContentSizeCategory);
}

- (CGFloat)expandedPrimaryToolbarHeight {
  if (IsChromeNextIaEnabled()) {
    if ([self isToolbarHidden:_topToolbarViewController.view]) {
      // TODO(crbug.com/40279063): Find out why primary toolbar height cannot be
      // zero. This is a temporary fix for the pdf bug.
      return IsFullscreenRefactoringEnabled() ? 0.0 : 1.0;
    }
    BOOL isOmniboxInBottomPosition = [self isToolbarPositionBottom];
    CGFloat height = 0;
    if (_tabGroupIndicatorCoordinator.viewVisible) {
      height += kTabGroupIndicatorHeight;
      if (isOmniboxInBottomPosition) {
        height -= kTopToolbarUnsplitMargin;
      }
    }
    if (_topToolbarViewController.bannerPromoVisible) {
      height += kToolbarPromoBannerHeight;
      if (IsSplitToolbarMode(_topToolbarViewController) &&
          !isOmniboxInBottomPosition) {
        height += kBannerPromoVerticalSpacing;
      }
    }
    if (isOmniboxInBottomPosition) {
      // TODO(crbug.com/40279063): Find out why primary toolbar height cannot be
      // zero. This is a temporary fix for the pdf bug.
      if (IsFullscreenRefactoringEnabled()) {
        return height;
      } else {
        return height > 0 ? height : 1;
      }
    }
    if (IsGlassToolbarEnabled()) {
      return height + kGlassExpandedHeight + 2 * kGlassToolbarMargin;
    }
    if (ShouldHaveFullHeightTopToolbar(self.traitEnvironment)) {
      return height + kToolbarHeight;
    }
    return height + kTopToolbarIPhonePortraitHeight;
  }
  CGFloat height =
      self.primaryToolbarViewController.view.intrinsicContentSize.height;
  if (!IsSplitToolbarMode(self.traitEnvironment) ||
      CanShowTabStrip(self.traitEnvironment)) {
    // When the adaptive toolbar is unsplit or the tab strip is visible, add a
    // margin.
    height += kTopToolbarUnsplitMargin;
  }
  return height;
}

- (CGFloat)collapsedSecondaryToolbarHeight {
  if (IsChromeNextIaEnabled()) {
    if ([self isToolbarHidden:_bottomToolbarViewController.view]) {
      return 0.0;
    }
    if ([self isToolbarPositionBottom]) {
      if (self.browser->GetSceneState().layoutState.appBarPosition ==
          AppBarPosition::kBottom) {
        return ToolbarCollapsedHeight(
            self.traitEnvironment.traitCollection.preferredContentSizeCategory);
      }
      if (IsGlassToolbarEnabled()) {
        return kGlassCollapsedHeight + 2 * kGlassFullscreenMargin;
      }
      return kToolbarHeightFullscreen;
    }
    return 0.0;
  }
  if (_omniboxPosition == ToolbarType::kSecondary) {
    return ToolbarCollapsedHeight(
        self.traitEnvironment.traitCollection.preferredContentSizeCategory);
  }
  return 0.0;
}

- (CGFloat)expandedSecondaryToolbarHeight {
  if (IsChromeNextIaEnabled()) {
    if ([self isToolbarHidden:_bottomToolbarViewController.view]) {
      return 0.0;
    }
    if ([self isToolbarPositionBottom]) {
      if (IsGlassToolbarEnabled()) {
        return kGlassExpandedHeight + 2 * kGlassToolbarMargin;
      }
      return kToolbarHeight;
    }
    return 0.0;
  }
  if (!IsSplitToolbarMode(self.traitEnvironment)) {
    return 0.0;
  }
  CGFloat height =
      self.secondaryToolbarViewController.view.intrinsicContentSize.height;
  if (_omniboxPosition == ToolbarType::kSecondary) {
    height += ToolbarExpandedHeight(
        self.traitEnvironment.traitCollection.preferredContentSizeCategory);
  }
  return height;
}

#pragma mark - FakeboxFocuser

- (void)focusOmniboxFromFakebox:(BOOL)fromFakebox
                            pinned:(BOOL)pinned
    fakeboxButtonsSnapshotProvider:
        (id<FakeboxButtonsSnapshotProvider>)provider {
  CHECK(!IsChromeNextIaEnabled());
  _focusedFromFakebox = fromFakebox;
  _fakeboxPinned = pinned;
  [self.locationBarCoordinator setFakeboxButtonsSnapshotProvider:provider];
  [self.locationBarCoordinator focusOmniboxFromFakebox];
}

- (void)onFakeboxBlur {
  CHECK(!IsChromeNextIaEnabled());
  // Hide the toolbar if the NTP is currently displayed.
  web::WebState* webState =
      self.browser->GetWebStateList()->GetActiveWebState();
  if (webState && IsVisibleURLNewTabPage(webState)) {
    self.primaryToolbarViewController.view.hidden =
        IsSplitToolbarMode(self.traitEnvironment) &&
        !CanShowTabStrip(self.traitEnvironment);
  }
}

- (void)onFakeboxAnimationComplete {
  CHECK(!IsChromeNextIaEnabled());
  self.primaryToolbarViewController.view.hidden = NO;
}

#pragma mark - NewTabPageControllerDelegate

- (void)setScrollProgressForTabletOmnibox:(CGFloat)progress {
  if (IsChromeNextIaEnabled()) {
    [_topToolbarViewController setNTPScrollProgress:progress];
    [_bottomToolbarViewController setNTPScrollProgress:progress];
    return;
  }

  for (id<NewTabPageControllerDelegate> coordinator in self.coordinators) {
    [coordinator setScrollProgressForTabletOmnibox:progress];
  }
}

- (UIResponder<UITextInput>*)fakeboxScribbleForwardingTarget {
  return self.locationBarCoordinator.omniboxScribbleForwardingTarget;
}

#pragma mark - OmniboxStateProvider

- (BOOL)isOmniboxFocused {
  CHECK(!IsChromeNextIaEnabled());
  return [self.locationBarCoordinator isOmniboxFocused];
}

#pragma mark - PopupMenuUIUpdating

- (void)updateUIForOverflowMenuIPHDisplayed {
  if (IsChromeNextIaEnabled()) {
    [_topToolbarViewController updateUIForOverflowMenuIPHDisplayed];
    [_bottomToolbarViewController updateUIForOverflowMenuIPHDisplayed];
  }
  for (id<ToolbarCoordinatee> coordinator in self.coordinators) {
    [coordinator.popupMenuUIUpdater updateUIForOverflowMenuIPHDisplayed];
  }
  [_verticalSidebarViewController updateUIForOverflowMenuIPHDisplayed];
}

- (void)updateUIForIPHDismissed {
  if (IsChromeNextIaEnabled()) {
    [_topToolbarViewController updateUIForIPHDismissed];
    [_bottomToolbarViewController updateUIForIPHDismissed];
  }
  for (id<ToolbarCoordinatee> coordinator in self.coordinators) {
    [coordinator.popupMenuUIUpdater updateUIForIPHDismissed];
  }
  [_verticalSidebarViewController updateUIForIPHDismissed];
}

- (void)setOverflowMenuBlueDot:(BOOL)hasBlueDot {
  if (IsChromeNextIaEnabled()) {
    [_topToolbarViewController setOverflowMenuBlueDot:hasBlueDot];
    [_bottomToolbarViewController setOverflowMenuBlueDot:hasBlueDot];
    [HandlerForProtocol(self.browser->GetCommandDispatcher(),
                        NewTabPageCommands) setNTPBlueDotVisible:hasBlueDot];
  }
  for (id<ToolbarCoordinatee> coordinator in self.coordinators) {
    [coordinator.popupMenuUIUpdater setOverflowMenuBlueDot:hasBlueDot];
  }
  [_verticalSidebarViewController setOverflowMenuBlueDot:hasBlueDot];
}

#pragma mark - PrimaryToolbarViewControllerDelegate

- (void)viewControllerTraitCollectionDidChange:
    (UITraitCollection*)previousTraitCollection {
  CHECK(!IsChromeNextIaEnabled());
  if (!_started) {
    return;
  }
  [self updateToolbarsLayout];
}

- (void)close {
  CHECK(!IsChromeNextIaEnabled());
  if (self.locationBarFocused) {
    id<SceneCommands> sceneHandler =
        HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
    [sceneHandler dismissModalDialogsWithCompletion:nil];
  }
}

- (void)locationBarExpandedInViewController:
    (PrimaryToolbarViewController*)viewController {
  CHECK(!IsChromeNextIaEnabled());
  // Do nothing.
}
- (void)locationBarContractedInViewController:
    (PrimaryToolbarViewController*)viewController {
  CHECK(!IsChromeNextIaEnabled());
  // Do nothing.
}

- (void)viewController:(PrimaryToolbarViewController*)viewController
    tabGroupIndicatorVisibilityUpdated:(BOOL)visible {
  CHECK(!IsChromeNextIaEnabled());
  // Do nothing.
}

#pragma mark - SideSwipeToolbarInteracting

- (BOOL)isInsideToolbar:(CGPoint)point {
  if (IsChromeNextIaEnabled()) {
    return
        [self isPoint:point insideViewController:_topToolbarViewController] ||
        [self isPoint:point insideViewController:_bottomToolbarViewController];
  }
  for (id<ToolbarCoordinatee> coordinator in self.coordinators) {
    if ([self isPoint:point
            insideViewController:[coordinator viewController]]) {
      return YES;
    }
  }
  return NO;
}

#pragma mark - SideSwipeToolbarSnapshotProviding

- (UIImage*)toolbarSideSwipeSnapshotForWebState:(web::WebState*)webState
                                withToolbarType:(ToolbarType)toolbarType {
  if (IsChromeNextIaEnabled()) {
    ToolbarViewController* toolbar;
    ToolbarMediator* mediator;
    switch (toolbarType) {
      case ToolbarType::kPrimary:
        toolbar = _topToolbarViewController;
        mediator = _topToolbarMediator;
        break;
      case ToolbarType::kSecondary:
        toolbar = _bottomToolbarViewController;
        mediator = _bottomToolbarMediator;
        break;
    }

    [mediator updateConsumerWithWebState:webState];
    // Does nothing if `toolbar` doesn't show the button state (i.e. doesn't
    // have the omnibox).
    [_toolbarButtonsMediator updateConsumer:toolbar withWebState:webState];

    UIView* toolbarView = toolbar.view;
    // The toolbar must be in the view hierarchy to be snapshotted.
    if (!toolbarView.window) {
      return nil;
    }
    UIImage* toolbarSnapshot = CaptureViewWithOption(
        toolbarView, toolbarView.window.screen.scale, kClientSideRendering);

    // If the toolbar doesn't span the full width of the window (e.g. because of
    // the App Bar in landscape), pad the snapshot so it matches the full screen
    // width.
    CGFloat windowWidth = toolbarView.window.bounds.size.width;
    CGFloat toolbarHeight = toolbarView.bounds.size.height;
    if (toolbarSnapshot && toolbarView.bounds.size.width < windowWidth &&
        toolbarHeight > 0) {
      CGRect imageRect = [toolbarView convertRect:toolbarView.bounds
                                           toView:toolbarView.window];
      toolbarSnapshot = PadImageWithEdgeStretching(
          toolbarSnapshot, imageRect.origin.x, windowWidth);
    }

    web::WebState* activeWebState =
        self.browser->GetWebStateList()->GetActiveWebState();
    [mediator updateConsumerWithWebState:activeWebState];
    [_toolbarButtonsMediator updateConsumer:toolbar
                               withWebState:activeWebState];

    return toolbarSnapshot;
  }

  AdaptiveToolbarCoordinator* adaptiveToolbarCoordinator =
      [self coordinatorWithToolbarType:toolbarType];

  [adaptiveToolbarCoordinator updateToolbarForSideSwipeSnapshot:webState];

  UIView* toolbarView = adaptiveToolbarCoordinator.viewController.view;
  // The toolbar must be in the view hierarchy to be snapshotted.
  if (!toolbarView.window) {
    return nil;
  }
  UIImage* toolbarSnapshot = CaptureViewWithOption(
      toolbarView, toolbarView.traitCollection.displayScale,
      kClientSideRendering);

  [adaptiveToolbarCoordinator resetToolbarAfterSideSwipeSnapshot];

  return toolbarSnapshot;
}

#pragma mark SideSwipeToolbarSnapshotProviding Private

/// Returns the coordinator coresponding to `toolbarType`.
- (AdaptiveToolbarCoordinator*)coordinatorWithToolbarType:
    (ToolbarType)toolbarType {
  CHECK(!IsChromeNextIaEnabled());
  switch (toolbarType) {
    case ToolbarType::kPrimary:
      return self.primaryToolbarCoordinator;
    case ToolbarType::kSecondary:
      return self.secondaryToolbarCoordinator;
  }
}

/// Prepares location bar for a side swipe snapshot with`webState`.
- (void)updateLocationBarForSideSwipeSnapshot:(web::WebState*)webState {
  CHECK(!IsChromeNextIaEnabled());
  // Hide LocationBarView when taking a snapshot on a web state that is not the
  // active one, as the URL is not updated.
  if (webState != self.browser->GetWebStateList()->GetActiveWebState()) {
    [self.locationBarCoordinator.locationBarViewController.view setHidden:YES];
  }
}

/// Resets location bar after a side swipe snapshot.
- (void)resetLocationBarAfterSideSwipeSnapshot {
  CHECK(!IsChromeNextIaEnabled());
  [self.locationBarCoordinator.locationBarViewController.view setHidden:NO];
}

#pragma mark - GuidedTourCommands

- (void)highlightViewInStep:(GuidedTourStep)step {
  CHECK(!IsChromeNextIaEnabled());
  for (id<GuidedTourCommands> coordinator in self.coordinators) {
    [coordinator highlightViewInStep:step];
  }
}

- (void)stepCompleted:(GuidedTourStep)step {
  CHECK(!IsChromeNextIaEnabled());
  for (id<GuidedTourCommands> coordinator in self.coordinators) {
    [coordinator stepCompleted:step];
  }
}

#pragma mark - ComposeboxAnimationBase

- (void)setEntrypointViewHidden:(BOOL)hidden {
  if (IsChromeNextIaEnabled()) {
    [_topToolbarViewController setLocationBarHidden:hidden];
    [_bottomToolbarViewController setLocationBarHidden:hidden];
    return;
  }
  AdaptiveToolbarCoordinator* adaptiveToolbarCoordinator =
      [self coordinatorWithToolbarType:_omniboxPosition];
  adaptiveToolbarCoordinator.viewController.locationBarContainer.hidden =
      hidden;
}

- (UIView*)entrypointViewVisualCopy {
  if (IsChromeNextIaEnabled()) {
    if ([self isToolbarPositionBottom] || [self isNTP]) {
      return nil;
    }

    UIView* entrypointCopy =
        [_topToolbarViewController locationBarContainerCopy];
    UIView* locationBarSteadyViewVisualCopy =
        _topLocationBarCoordinator.locationBarSteadyViewVisualCopy;
    [entrypointCopy addSubview:locationBarSteadyViewVisualCopy];
    locationBarSteadyViewVisualCopy.translatesAutoresizingMaskIntoConstraints =
        NO;

    AddSameConstraints(entrypointCopy, locationBarSteadyViewVisualCopy);
    return entrypointCopy;
  }

  if (_omniboxPosition == ToolbarType::kSecondary || [self isNTP]) {
    return nil;
  }

  AdaptiveToolbarCoordinator* adaptiveToolbarCoordinator =
      [self coordinatorWithToolbarType:_omniboxPosition];
  UIView* locationBarContainer =
      adaptiveToolbarCoordinator.viewController.locationBarContainer;

  UIView* entrypointCopy = [[UIView alloc] init];
  entrypointCopy.frame =
      [locationBarContainer convertRect:locationBarContainer.bounds toView:nil];
  entrypointCopy.layer.cornerRadius = locationBarContainer.layer.cornerRadius;
  entrypointCopy.backgroundColor = locationBarContainer.backgroundColor;
  UIView* locationBarSteadyViewVisualCopy =
      self.locationBarCoordinator.locationBarSteadyViewVisualCopy;
  [entrypointCopy addSubview:locationBarSteadyViewVisualCopy];
  locationBarSteadyViewVisualCopy.translatesAutoresizingMaskIntoConstraints =
      NO;

  [NSLayoutConstraint activateConstraints:@[
    [locationBarSteadyViewVisualCopy.centerXAnchor
        constraintEqualToAnchor:entrypointCopy.centerXAnchor],
    [locationBarSteadyViewVisualCopy.centerYAnchor
        constraintEqualToAnchor:entrypointCopy.centerYAnchor],
    [locationBarSteadyViewVisualCopy.widthAnchor
        constraintEqualToAnchor:entrypointCopy.widthAnchor],
    [locationBarSteadyViewVisualCopy.heightAnchor
        constraintEqualToAnchor:entrypointCopy.heightAnchor],
  ]];

  return entrypointCopy;
}

#pragma mark - LocationBarBadgeCommands

- (void)updateBadgeConfig:(LocationBarBadgeConfiguration*)config {
  CHECK(IsChromeNextIaEnabled());
  [_topLocationBarCoordinator updateBadgeConfig:config];
  [_bottomLocationBarCoordinator updateBadgeConfig:config];
}

- (void)updateColorForIPH {
  CHECK(IsChromeNextIaEnabled());
  [_topLocationBarCoordinator updateColorForIPH];
  [_bottomLocationBarCoordinator updateColorForIPH];
}

- (void)hideBadgeForType:(LocationBarBadgeType)type {
  [_topLocationBarCoordinator hideBadgeForType:type];
  [_bottomLocationBarCoordinator hideBadgeForType:type];
}

- (void)markDisplayedBadgeAsUnread:(BOOL)read {
  CHECK(IsChromeNextIaEnabled());
  [_topLocationBarCoordinator markDisplayedBadgeAsUnread:read];
  [_bottomLocationBarCoordinator markDisplayedBadgeAsUnread:read];
}

- (void)setBadgeCustomLeadingViewType:(CustomLeadingViewType)type {
  CHECK(IsChromeNextIaEnabled());
  [_topLocationBarCoordinator setBadgeCustomLeadingViewType:type];
  [_bottomLocationBarCoordinator setBadgeCustomLeadingViewType:type];
}

#pragma mark - ReaderModeChipCommands

- (void)showReaderModeChip {
  if (IsChromeNextIaEnabled()) {
    [_topLocationBarCoordinator.readerModeChipHandler showReaderModeChip];
    [_bottomLocationBarCoordinator.readerModeChipHandler showReaderModeChip];
  } else {
    [self.locationBarCoordinator.readerModeChipHandler showReaderModeChip];
  }
}

- (void)hideReaderModeChip {
  if (IsChromeNextIaEnabled()) {
    [_topLocationBarCoordinator.readerModeChipHandler hideReaderModeChip];
    [_bottomLocationBarCoordinator.readerModeChipHandler hideReaderModeChip];
  } else {
    [self.locationBarCoordinator.readerModeChipHandler hideReaderModeChip];
  }
}

#pragma mark - ContextualPanelEntrypointCommands

- (void)notifyContextualPanelEntrypointIPHDismissed {
  CHECK(IsChromeNextIaEnabled());
  [_topLocationBarCoordinator notifyContextualPanelEntrypointIPHDismissed];
  [_bottomLocationBarCoordinator notifyContextualPanelEntrypointIPHDismissed];
}

- (void)cancelContextualPanelEntrypointLoudMoment {
  CHECK(IsChromeNextIaEnabled());
  [_topLocationBarCoordinator cancelContextualPanelEntrypointLoudMoment];
  [_bottomLocationBarCoordinator cancelContextualPanelEntrypointLoudMoment];
}

#pragma mark - PageActionMenuEntryPointCommands

- (void)toggleEntryPointHighlight:(BOOL)highlight {
  CHECK(IsChromeNextIaEnabled());
  CHECK(IsPageActionMenuEnabled());
  [_topLocationBarCoordinator
      togglePageActionMenuEntryPointHighlight:highlight];
  [_bottomLocationBarCoordinator
      togglePageActionMenuEntryPointHighlight:highlight];
}

#pragma mark - ToolbarCommands

- (void)triggerToolbarSlideInAnimation {
  if (IsChromeNextIaEnabled()) {
    [_topToolbarViewController triggerToolbarSlideInAnimation];
    [_bottomToolbarViewController triggerToolbarSlideInAnimation];
    return;
  }
  for (id<ToolbarCommands> coordinator in self.coordinators) {
    [coordinator triggerToolbarSlideInAnimation];
  }
}

- (void)indicateLensOverlayVisible:(BOOL)lensOverlayVisible {
  if (IsChromeNextIaEnabled()) {
    [_topLocationBarCoordinator setLensOverlayVisible:lensOverlayVisible];
    [_bottomLocationBarCoordinator setLensOverlayVisible:lensOverlayVisible];
    return;
  } else {
    [self.locationBarCoordinator setLensOverlayVisible:lensOverlayVisible];
  }

  for (id<ToolbarCommands> coordinator in self.coordinators) {
    [coordinator indicateLensOverlayVisible:lensOverlayVisible];
  }
}

- (void)focusLocationBarForVoiceOver {
  if (IsChromeNextIaEnabled()) {
    if (_topToolbarViewController.hasOmnibox) {
      [_topLocationBarCoordinator focusOmniboxForVoiceOver];
    } else {
      [_bottomLocationBarCoordinator focusOmniboxForVoiceOver];
    }
  } else {
    id<OmniboxCommands> omniboxHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), OmniboxCommands);
    [omniboxHandler focusOmniboxForVoiceOver];
  }
}

#pragma mark - LegacyToolbarMediatorDelegate

- (void)transitionOmniboxToToolbarType:(ToolbarType)toolbarType {
  if (IsChromeNextIaEnabled()) {
    return;
  }

  ToolbarPosition position = (toolbarType == ToolbarType::kSecondary)
                                 ? ToolbarPosition::kBottom
                                 : ToolbarPosition::kTop;
  // When Chrome Next is disabled, the active toolbar position changes
  // dynamically during focus/NTP transitions (managed by
  // LegacyToolbarMediator). Update the BrowserLayoutState to keep it in sync.
  [self updateLayoutStateToolbarPosition:position];
}

- (void)transitionSteadyStateOmniboxToToolbarType:(ToolbarType)toolbarType {
  _steadyStateOmniboxPosition = toolbarType;
}

#pragma mark - ToolbarMediatorDelegate

- (void)toolbarMediator:(ToolbarMediator*)mediator
    didUpdateHasOmnibox:(BOOL)hasOmnibox {
  // Only the toolbar with the omnibox shows its control buttons, so only it
  // gets their state.
  if (hasOmnibox) {
    [_toolbarButtonsMediator addConsumer:mediator.consumer];
  } else {
    [_toolbarButtonsMediator removeConsumer:mediator.consumer];
  }
}

#pragma mark - ToolbarButtonsMediatorDelegate

- (void)toolbarButtonsMediatorDidTapAssistantInIncognito:
    (ToolbarButtonsMediator*)mediator {
  base::RecordAction(
      base::UserMetricsAction("MobileToolbarAssistantIncognitoTapped"));
  id<SnackbarCommands> snackbarHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), SnackbarCommands);
  id<SceneCommands> sceneHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
  [snackbarHandler
      showSnackbarWithMessage:
          l10n_util::GetNSString(IDS_IOS_APP_BAR_GEMINI_NOT_AVAILABLE_INCOGNITO)
                   buttonText:l10n_util::GetNSString(
                                  IDS_IOS_APP_BAR_SWITCH_MODES)
                messageAction:^{
                  base::RecordAction(base::UserMetricsAction(
                      "MobileToolbarAssistantIncognitoSwitchModesTapped"));
                  [sceneHandler
                      displayTabGridInMode:TabGridOpeningMode::kRegular];
                }
             completionAction:nil];
}

#pragma mark - FullscreenBrowserAgentObserving

- (void)fullscreenWillUpdateObscuredInsetRange:(FullscreenBrowserAgent*)agent {
  agent->AddObscuredInsetRange(UIRectEdgeTop,
                               [self collapsedPrimaryToolbarHeight],
                               [self expandedPrimaryToolbarHeight]);
  agent->AddObscuredInsetRange(UIRectEdgeBottom,
                               [self collapsedSecondaryToolbarHeight],
                               [self expandedSecondaryToolbarHeight]);
}

- (void)fullscreenWillUpdateState:(FullscreenBrowserAgent*)agent {
  CGFloat topMin = [self collapsedPrimaryToolbarHeight];
  CGFloat topMax = [self expandedPrimaryToolbarHeight];
  CGFloat topInset = topMin + (topMax - topMin) * agent->top_progress();
  agent->AddObscuredInset(UIRectEdgeTop, topInset);
  if (!agent->is_animating()) {
    [_topToolbarViewController
        updateForFullscreenProgress:agent->top_progress()];
  }

  CGFloat bottomMin = [self collapsedSecondaryToolbarHeight];
  CGFloat bottomMax = [self expandedSecondaryToolbarHeight];
  CGFloat bottomInset =
      bottomMin + (bottomMax - bottomMin) * agent->bottom_progress();
  agent->AddObscuredInset(UIRectEdgeBottom, bottomInset);
  if (!agent->is_animating()) {
    [_bottomToolbarViewController
        updateForFullscreenProgress:agent->bottom_progress()];
  }
}

- (void)fullscreenDidUpdateInterpolatedProgress:(FullscreenBrowserAgent*)agent {
  [_topToolbarViewController
      updateForFullscreenProgress:agent->interpolated_progress()];
  [_bottomToolbarViewController
      updateForFullscreenProgress:agent->interpolated_progress()];
}

#pragma mark - BrowserLayoutStateObserver

- (void)browserLayoutState:(BrowserLayoutState*)layoutState
    willChangeToolbarPosition:(ToolbarPosition)toolbarPosition {
  [self updateLayoutForToolbarPosition:toolbarPosition];
}

#pragma mark - Private

/// Whether the omnibox is currently in edit state.
- (BOOL)inEditState {
  CHECK(!IsChromeNextIaEnabled());
  return [self isOmniboxFirstResponder] || [self showingOmniboxPopup];
}

/// Returns primary and secondary coordinator in a array. Helper to call method
/// on both coordinators.
- (NSArray<id<ToolbarCoordinatee>>*)coordinators {
  return @[ self.primaryToolbarCoordinator, self.secondaryToolbarCoordinator ];
}

/// Returns the trait environment of the toolbars.
- (id<UITraitEnvironment>)traitEnvironment {
  return self.primaryToolbarViewController;
}

/// Updates toolbars layout whith current omnibox focus state and trait
/// collection.
- (void)updateToolbarsLayout {
  CHECK(!IsChromeNextIaEnabled());
  [self.legacyToolbarMediator
      toolbarTraitCollectionChangedTo:self.traitEnvironment.traitCollection];
  BOOL omniboxFocused = [self inEditState];
  [self.orchestrator
      transitionToStateOmniboxFocused:omniboxFocused
                      toolbarExpanded:omniboxFocused &&
                                      !CanShowTabStrip(self.traitEnvironment)
                              trigger:[self omniboxFocusTrigger]
                             animated:NO
                           completion:nil];
}

/// Returns the appropriate `OmniboxFocusTrigger` depending on whether this is
/// an incognito browser, the NTP is displayed, and whether the fakebox was
/// pinned if it was selected.
- (OmniboxFocusTrigger)omniboxFocusTrigger {
  web::WebState* webState =
      self.browser->GetWebStateList()->GetActiveWebState();
  if (!webState) {
    return OmniboxFocusTrigger::kOther;
  }
  if (!IsVisibleURLNewTabPage(webState)) {
    return OmniboxFocusTrigger::kOther;
  }

  // (De)focusing on NTP.

  if (self.isOffTheRecord || !IsSplitToolbarMode(self.traitEnvironment)) {
    return _focusedFromFakebox ? OmniboxFocusTrigger::kUnpinnedFakebox
                               : OmniboxFocusTrigger::kNTPOmnibox;
  }

  return _fakeboxPinned ? OmniboxFocusTrigger::kPinnedFakebox
                        : OmniboxFocusTrigger::kUnpinnedFakebox;
}

- (void)updateOrchestratorAnimatee {
  CHECK(!IsChromeNextIaEnabled());
  id<ToolbarAnimatee> updatedToolbarAnimatee =
      _omniboxPosition == ToolbarType::kPrimary
          ? self.primaryToolbarCoordinator.toolbarAnimatee
          : self.secondaryToolbarCoordinator.toolbarAnimatee;
  BOOL willChangeToolbarAnimatee =
      updatedToolbarAnimatee != self.orchestrator.toolbarAnimatee;

  // If a change occurs, clear any previous animation effects to prevent the
  // toolbar from remaining expanded
  if (willChangeToolbarAnimatee) {
    [self.orchestrator
        transitionToStateOmniboxFocused:NO
                        toolbarExpanded:NO
                                trigger:OmniboxFocusTrigger::kOther
                               animated:NO
                             completion:nil];
  }

  self.orchestrator.toolbarAnimatee = updatedToolbarAnimatee;
  self.orchestrator.locationBarAnimatee =
      [self.locationBarCoordinator locationBarAnimatee];
  self.orchestrator.editViewAnimatee =
      [self.locationBarCoordinator editViewAnimatee];
}

- (BOOL)isNTP {
  web::WebState* webState =
      self.browser->GetWebStateList()->GetActiveWebState();
  if (!webState) {
    return NO;
  }
  return IsVisibleURLNewTabPage(webState);
}

// Creates a new toolbar view controller, for the associated `mediator`.
- (ToolbarViewController*)
    createToolbarViewControllerForMediator:(ToolbarMediator*)mediator
                               locationBar:(LocationBarCoordinator*)locationBar
                       textOnlyLocationBar:
                           (LocationBarCoordinator*)textOnlyLocationBar
                               topPosition:(BOOL)topPosition {
  CHECK(IsChromeNextIaEnabled());

  BOOL incognito = self.profile->IsOffTheRecord();

  Browser* browser = self.browser;
  CommandDispatcher* dispatcher = browser->GetCommandDispatcher();

  ToolbarViewController* toolbarViewController =
      [[ToolbarViewController alloc] initInIncognito:incognito
                                         topPosition:topPosition];
  toolbarViewController.layoutGuideCenter =
      LayoutGuideCenterForBrowser(browser);
  toolbarViewController.buttonFactory = [self createToolbarButtonFactory];
  toolbarViewController.buttonActions = _toolbarButtonActions;
  toolbarViewController.mutator = mediator;
  toolbarViewController.browserCoordinatorHandler =
      HandlerForProtocol(dispatcher, BrowserCoordinatorCommands);
  toolbarViewController.toolbarHeightDelegate = self.toolbarHeightDelegate;
  [toolbarViewController
      setLocationBarViewController:locationBar.locationBarViewController
          andSteadyViewLayoutGuide:locationBar.steadyViewLayoutGuide];
  [toolbarViewController
      setTextOnlyLocationBarViewController:textOnlyLocationBar
                                               .locationBarViewController];
  // The toolbar measures the text-only location bar to size the collapsed
  // glass pill, so it must be told when that content changes.
  textOnlyLocationBar.contentSizeDelegate = toolbarViewController;
  toolbarViewController.bannerPromoDelegate = mediator;

  if (incognito) {
    toolbarViewController.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  }

  mediator.consumer = toolbarViewController;

  return toolbarViewController;
}

// Creates a new location bar coordinator.
- (LocationBarCoordinator*)createLocationBarCoordinatorActive:(BOOL)active
                                                  topPosition:(BOOL)topPosition
                                                     textOnly:(BOOL)textOnly {
  LocationBarCoordinator* coordinator =
      [[LocationBarCoordinator alloc] initWithBrowser:self.browser
                                             textOnly:textOnly];
  if (IsLocationBarPerformanceImprovementsEnabled()) {
    [coordinator setLocationBarActive:active];
  }
  [coordinator start];
  [coordinator setTopPosition:topPosition];
  if (!IsLocationBarPerformanceImprovementsEnabled()) {
    [coordinator setLocationBarActive:active];
  }

  return coordinator;
}

// Creates the mediator and the actions of the control buttons, shared by the
// surfaces showing them.
- (void)createToolbarButtonsMediatorAndActions {
  Browser* browser = self.browser;
  CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
  BrowserActionFactory* actionFactory = [[BrowserActionFactory alloc]
      initWithBrowser:browser
             scenario:kMenuScenarioHistogramToolbarMenu];
  ProfileIOS* profile = self.profile;
  BOOL incognito = profile->IsOffTheRecord();
  ProfileIOS* regularProfile = profile->GetOriginalProfile();

  _toolbarButtonsMediator = [[ToolbarButtonsMediator alloc]
          initWithIncognito:incognito
               webStateList:browser->GetWebStateList()
              actionFactory:actionFactory
                    profile:regularProfile
                prefService:regularProfile->GetPrefs()
      authenticationService:AuthenticationServiceFactory::GetForProfile(
                                regularProfile)
         templateURLService:ios::TemplateURLServiceFactory::GetForProfile(
                                regularProfile)
            identityManager:IdentityManagerFactory::GetForProfile(
                                regularProfile)
              geminiService:GeminiServiceFactory::GetForProfile(regularProfile)
         geminiBrowserAgent:GeminiBrowserAgent::FromBrowser(browser)];
  _toolbarButtonsMediator.navigationBrowserAgent =
      WebNavigationBrowserAgent::FromBrowser(browser);
  _toolbarButtonsMediator.tabBasedIPHAgent =
      TabBasedIPHBrowserAgent::FromBrowser(browser);
  _toolbarButtonsMediator.geminiHandler =
      HandlerForProtocol(dispatcher, GeminiCommands);
  _toolbarButtonsMediator.sceneHandler =
      HandlerForProtocol(dispatcher, SceneCommands);
  _toolbarButtonsMediator.baseViewController = self.baseViewController;
  _toolbarButtonsMediator.delegate = self;

  _toolbarButtonActions = [[ToolbarButtonActions alloc] init];
  _toolbarButtonActions.mutator = _toolbarButtonsMediator;
  _toolbarButtonActions.popupMenuHandler =
      HandlerForProtocol(dispatcher, PopupMenuCommands);
  _toolbarButtonActions.activityServiceHandler =
      HandlerForProtocol(dispatcher, ActivityServiceCommands);
  _toolbarButtonActions.sceneHandler =
      HandlerForProtocol(dispatcher, SceneCommands);
  if (!incognito && IsActorEnabled()) {
    _toolbarButtonActions.actorOverlayHandler =
        HandlerForProtocol(dispatcher, ActorOverlayCommands);
  }
  _toolbarButtonsMediator.tabGridMenuConsumer = _toolbarButtonActions;
}

// Creates a factory for the buttons of the Next IA toolbars and of the vertical
// sidebar. Outside incognito, the buttons hide the Gemini floaty while their
// context menu shows.
- (ToolbarButtonFactory*)createToolbarButtonFactory {
  BOOL incognito = self.profile->IsOffTheRecord();
  ToolbarButtonFactory* factory =
      [[ToolbarButtonFactory alloc] initWithIncognito:incognito];
  if (!incognito) {
    factory.geminiHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), GeminiCommands);
  }
  return factory;
}

// Creates the vertical sidebar, with the shared buttons' actions.
- (VerticalSidebarViewController*)createVerticalSidebarViewController {
  BOOL incognito = self.profile->IsOffTheRecord();
  VerticalSidebarViewController* sidebar =
      [[VerticalSidebarViewController alloc]
          initWithButtonFactory:[self createToolbarButtonFactory]
                        actions:_toolbarButtonActions
              layoutGuideCenter:LayoutGuideCenterForBrowser(self.browser)
           // In the Legacy IA, the omnibox has the assistant entry point.
           showsAssistantButton:IsChromeNextIaEnabled()];
  if (incognito) {
    sidebar.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  }
  return sidebar;
}

// Hides the toolbars' control buttons while the vertical sidebar shows them, or
// shows them again.
- (void)setToolbarControlButtonsHiddenForVerticalSidebar:(BOOL)hidden {
  if (IsChromeNextIaEnabled()) {
    // Both toolbars hide their buttons, so the sidebar doesn't depend on which
    // one has the omnibox, which can change while the sidebar is shown.
    [_topToolbarViewController
        setControlButtonsHiddenForVerticalSidebar:hidden];
    [_bottomToolbarViewController
        setControlButtonsHiddenForVerticalSidebar:hidden];
    return;
  }
  // The sidebar shows the secondary toolbar's buttons, which the primary
  // toolbar also has when the toolbar isn't split (e.g. folded landscape).
  [self.primaryToolbarCoordinator
      setControlButtonsHiddenForVerticalSidebar:hidden];
  [self.secondaryToolbarCoordinator
      setControlButtonsHiddenForVerticalSidebar:hidden];
}

// Creates a new toolbar mediator.
- (ToolbarMediator*)createToolbarMediatorTopPosition:(BOOL)topPosition {
  CHECK(IsChromeNextIaEnabled());

  Browser* browser = self.browser;
  DefaultBrowserBannerPromoAppAgent* agent = nil;
  if (topPosition && !self.profile->IsOffTheRecord()) {
    agent = [DefaultBrowserBannerPromoAppAgent
        agentFromApp:browser->GetSceneState().profileState.appState];
  }

  ToolbarMediator* toolbarMediator = [[ToolbarMediator alloc]
              initWithWebStateList:browser->GetWebStateList()
              fullscreenController:FullscreenController::FromBrowser(browser)
            fullscreenBrowserAgent:FullscreenBrowserAgent::FromBrowser(browser)
                       topPosition:topPosition
      defaultBrowserBannerAppAgent:agent];
  CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
  if (IsFullscreenRefactoringEnabled()) {
    toolbarMediator.fullscreenCommands =
        HandlerForProtocol(dispatcher, FullscreenCommands);
  }
  toolbarMediator.findInPageHandler =
      HandlerForProtocol(dispatcher, FindInPageCommands);
  toolbarMediator.settingsHandler =
      HandlerForProtocol(dispatcher, SettingsCommands);
  toolbarMediator.delegate = self;
  toolbarMediator.browserLayoutState = _browserLayoutState;

  return toolbarMediator;
}

// Returns whether the toolbar position is currently at the bottom of the
// screen.
- (BOOL)isToolbarPositionBottom {
  return _browserLayoutState.toolbarPosition == ToolbarPosition::kBottom;
}

// Returns whether `point` in window coordinates is inside the frame of
// `viewController`'s view.
- (BOOL)isPoint:(CGPoint)point
    insideViewController:(UIViewController*)viewController {
  // The toolbar bounds are inset by 1 because CGRectContainsPoint does
  // include points on the max X and Y edges, which will happen frequently
  // with edge swipes from the right side.
  CGRect toolbarBounds = CGRectInset(viewController.view.bounds, -1, -1);
  CGPoint pointInToolbarCoordinates = [viewController.view convertPoint:point
                                                               fromView:nil];
  return CGRectContainsPoint(toolbarBounds, pointInToolbarCoordinates);
}

// Updates the BrowserLayoutState's toolbarPosition property.
- (void)updateLayoutStateToolbarPosition:(ToolbarPosition)position {
  CHECK(!IsChromeNextIaEnabled());
  [_browserLayoutState setToolbarPosition:position passKey:PassKey()];
}

// Updates the visual layout and child coordinators to match the given position.
- (void)updateLayoutForToolbarPosition:(ToolbarPosition)toolbarPosition {
  BOOL isToolbarAtBottom = toolbarPosition == ToolbarPosition::kBottom;
  _omniboxPosition =
      isToolbarAtBottom ? ToolbarType::kSecondary : ToolbarType::kPrimary;

  if (!IsChromeNextIaEnabled()) {
    [self updateOrchestratorAnimatee];
  }

  if (IsChromeNextIaEnabled()) {
    [_topLocationBarCoordinator setLocationBarActive:!isToolbarAtBottom];
    [_topTextOnlyLocationBarCoordinator
        setLocationBarActive:!isToolbarAtBottom];
    [_bottomLocationBarCoordinator setLocationBarActive:isToolbarAtBottom];
    [_bottomTextOnlyLocationBarCoordinator
        setLocationBarActive:isToolbarAtBottom];
  } else {
    if (isToolbarAtBottom) {
      [self.secondaryToolbarCoordinator
          setLocationBarViewController:self.locationBarCoordinator
                                           .locationBarViewController];
      [self.primaryToolbarCoordinator setLocationBarViewController:nil];
    } else {
      [self.primaryToolbarCoordinator
          setLocationBarViewController:self.locationBarCoordinator
                                           .locationBarViewController];
      [self.secondaryToolbarCoordinator setLocationBarViewController:nil];
    }
  }

  [self.toolbarHeightDelegate toolbarsHeightChanged];
}

// Helper for public methods returning the toolbar height. Returns whether
// `toolbarView` is hidden. The toolbar is only legitimately hidden on the NTP.
// During transitions or navigations to a webpage, `toolbarView` may still have
// `isHidden == YES` before the layout pass finishes, so `NO` is returned
// immediately to lay out the webpage with full toolbar content insets.
- (BOOL)isToolbarHidden:(UIView*)toolbarView {
  CHECK(IsChromeNextIaEnabled());
  if (!toolbarView) {
    return YES;
  }

  if (!toolbarView.isHidden) {
    return NO;
  }

  web::WebState* webState =
      self.browser->GetWebStateList()->GetActiveWebState();
  if (!webState) {
    // No web state to have a toolbar for.
    return YES;
  }

  // The toolbar is only legitimately hidden on the NTP (including while the
  // NTP is still loading, as `-toolbarsHeightChanged` is not re-triggered when
  // loading completes).
  if (IsVisibleURLNewTabPage(webState)) {
    return YES;
  }

  return NO;
}

@end
