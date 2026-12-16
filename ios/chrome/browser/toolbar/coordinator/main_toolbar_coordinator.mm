// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/coordinator/main_toolbar_coordinator.h"

#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/notreached.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/banner_promo/model/default_browser_banner_promo_app_agent.h"
#import "ios/chrome/browser/bubble/model/tab_based_iph_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_browser_agent.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/location_bar/ui_bundled/location_bar_coordinator.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/browser_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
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
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/legacy_toolbar_mediator.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_constants.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_type.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_utils.h"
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
#import "ios/web/public/web_state.h"
#import "ui/base/l10n/l10n_util.h"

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
}  // namespace

@interface MainToolbarCoordinator () <BrowserLayoutStateObserver,
                                      ContextualPanelEntrypointCommands,
                                      FullscreenBrowserAgentObserving,
                                      LocationBarBadgeCommands,
                                      PageActionMenuEntryPointCommands,
                                      ReaderModeChipCommands,
                                      LegacyToolbarMediatorDelegate,
                                      ToolbarButtonsMediatorDelegate,
                                      ToolbarCommands,
                                      ToolbarMediatorDelegate>

/// Whether this coordinator has been started.
@property(nonatomic, assign) BOOL started;

/// Mediator observing WebStateList for toolbars.
@property(nonatomic, strong) LegacyToolbarMediator* legacyToolbarMediator;

@end

@implementation MainToolbarCoordinator {
  // The mediator for this coordinator.
  MainToolbarMediator* _mainToolbarMediator;
  // The layout state for the browser.
  __weak BrowserLayoutState* _browserLayoutState;
  /// Mediator for the state of the toolbars' control buttons, shared by the
  /// surfaces showing them.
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
  /// Bottom location bar coordinator.
  LocationBarCoordinator* _bottomLocationBarCoordinator;
  /// Bottom text-only location bar coordinator.
  LocationBarCoordinator* _bottomTextOnlyLocationBarCoordinator;
}

@synthesize baseViewController = _baseViewController;

- (instancetype)initWithBrowser:(Browser*)browser {
  CHECK(browser);
  self = [super initWithBaseViewController:nil browser:browser];
  if (self) {
    [self.browser->GetCommandDispatcher()
        startDispatchingToTarget:self
                     forProtocol:@protocol(ToolbarCommands)];
  }
  return self;
}

- (void)start {
  if (self.started) {
    return;
  }
  Browser* browser = self.browser;
  _browserLayoutState = browser->GetBrowserLayoutState();
  [_browserLayoutState addObserver:self];
  [browser->GetCommandDispatcher()
      startDispatchingToTarget:self
                   forProtocol:@protocol(FakeboxFocuser)];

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

  [self createToolbarButtonsMediatorAndActions];
  // On iPhone Duo, the vertical sidebar shows the control buttons whenever the
  // device is folded, so it's part of the app for its whole lifetime.
  if (IsDuoVerticalBarSupported()) {
    _verticalSidebarViewController = [self createVerticalSidebarViewController];
  }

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
  _topToolbarViewController = [self
      createToolbarViewControllerForMediator:_topToolbarMediator
                                 locationBar:_topLocationBarCoordinator
                         textOnlyLocationBar:_topTextOnlyLocationBarCoordinator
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

  _fullscreenObserver = std::make_unique<FullscreenBrowserAgentObserverBridge>(
      self, FullscreenBrowserAgent::FromBrowser(browser));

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
  _bottomToolbarViewController =
      [self createToolbarViewControllerForMediator:_bottomToolbarMediator
                                       locationBar:_bottomLocationBarCoordinator
                               textOnlyLocationBar:
                                   _bottomTextOnlyLocationBarCoordinator
                                       topPosition:NO];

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
}

- (void)stop {
  if (!self.started) {
    return;
  }

  [_toolbarButtonsMediator disconnect];
  _toolbarButtonsMediator = nil;
  _toolbarButtonActions = nil;
  _verticalSidebarViewController = nil;

  [_topToolbarMediator disconnect];
  _topToolbarMediator = nil;
  [_topLocationBarCoordinator stop];
  _topLocationBarCoordinator = nil;
  [_topTextOnlyLocationBarCoordinator stop];
  _topTextOnlyLocationBarCoordinator = nil;
  _topToolbarViewController = nil;
  _fullscreenObserver = nullptr;

  [_tabGroupIndicatorCoordinator stop];

  [_bottomToolbarMediator disconnect];
  _bottomToolbarMediator = nil;
  [_bottomLocationBarCoordinator stop];
  _bottomLocationBarCoordinator = nil;
  [_bottomTextOnlyLocationBarCoordinator stop];
  _bottomTextOnlyLocationBarCoordinator = nil;
  _bottomToolbarViewController = nil;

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

- (UIViewController*)verticalSidebarViewController {
  return _verticalSidebarViewController;
}

- (UIViewController*)primaryToolbarViewController {
  return _topToolbarViewController;
}

- (UIViewController*)secondaryToolbarViewController {
  return _bottomToolbarViewController;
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

  id<FindInPageCommands> findInPageCommandsHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), FindInPageCommands);
  [findInPageCommandsHandler showFindUIIfActive];

  id<TextZoomCommands> textZoomCommandsHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), TextZoomCommands);
  [textZoomCommandsHandler showTextZoomUIIfActive];
}

- (void)setToolbarHeightDelegate:(id<ToolbarHeightDelegate>)delegate {
  _toolbarHeightDelegate = delegate;
  _topToolbarViewController.toolbarHeightDelegate = delegate;
  _bottomToolbarViewController.toolbarHeightDelegate = delegate;
}

#pragma mark Omnibox and LocationBar

- (BOOL)isOmniboxFirstResponder {
  NOTREACHED();
}

- (BOOL)showingOmniboxPopup {
  NOTREACHED();
}

- (void)setBottomOmniboxOffsetForPopup:(CGFloat)bottomOffset {
  [self.legacyToolbarMediator setBottomOmniboxOffsetForPopup:bottomOffset];
}

#pragma mark ToolbarHeightProviding

- (CGFloat)collapsedPrimaryToolbarHeight {
  if ([self isToolbarHidden:_topToolbarViewController.view]) {
    return 0.0;
  }
  if ([self isToolbarPositionBottom]) {
    return 0;
  }
  if (CanShowTabStrip(self.traitEnvironment)) {
    // `kTopToolbarIPadHeightFullscreen` assumes the status bar safe area
    // gives the collapsed location bar room above the toolbar. In the
    // status band (iPhone Duo unfolded), fullscreen collapses the band and
    // hides the status bar, so the toolbar collapses to the top of the
    // screen and needs the full collapsed height.
    if (_browserLayoutState.statusBandActive) {
      return kToolbarHeightFullscreen;
    }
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

- (CGFloat)expandedPrimaryToolbarHeight {
  if ([self isToolbarHidden:_topToolbarViewController.view]) {
    return 0.0;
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
    return height;
  }
  if (IsGlassToolbarEnabled()) {
    return height + kGlassExpandedHeight + 2 * kGlassToolbarMargin;
  }
  if (ShouldHaveFullHeightTopToolbar(self.traitEnvironment)) {
    return height + kToolbarHeight;
  }
  return height + kTopToolbarIPhonePortraitHeight;
}

- (CGFloat)collapsedSecondaryToolbarHeight {
  if ([self isToolbarHidden:_bottomToolbarViewController.view]) {
    return 0.0;
  }
  if (![self isToolbarPositionBottom]) {
    return 0.0;
  }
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

- (CGFloat)expandedSecondaryToolbarHeight {
  if ([self isToolbarHidden:_bottomToolbarViewController.view]) {
    return 0.0;
  }
  if (![self isToolbarPositionBottom]) {
    return 0.0;
  }
  if (IsGlassToolbarEnabled()) {
    return kGlassExpandedHeight + 2 * kGlassToolbarMargin;
  }
  return kToolbarHeight;
}

#pragma mark - FakeboxFocuser

- (void)focusOmniboxFromFakebox:(BOOL)fromFakebox
                            pinned:(BOOL)pinned
    fakeboxButtonsSnapshotProvider:
        (id<FakeboxButtonsSnapshotProvider>)provider {
  NOTREACHED();
}

#pragma mark - NewTabPageControllerDelegate

- (void)setScrollProgressForTabletOmnibox:(CGFloat)progress {
  [_topToolbarViewController setNTPScrollProgress:progress];
  [_bottomToolbarViewController setNTPScrollProgress:progress];
}

- (UIResponder<UITextInput>*)fakeboxScribbleForwardingTarget {
  // The toolbars don't forward the fakebox's Scribble input to their omnibox.
  return nil;
}

#pragma mark - OmniboxStateProvider

- (BOOL)isOmniboxFocused {
  NOTREACHED();
}

#pragma mark - PopupMenuUIUpdating

- (void)updateUIForOverflowMenuIPHDisplayed {
  [_topToolbarViewController updateUIForOverflowMenuIPHDisplayed];
  [_bottomToolbarViewController updateUIForOverflowMenuIPHDisplayed];
  [_verticalSidebarViewController updateUIForOverflowMenuIPHDisplayed];
}

- (void)updateUIForIPHDismissed {
  [_topToolbarViewController updateUIForIPHDismissed];
  [_bottomToolbarViewController updateUIForIPHDismissed];
  [_verticalSidebarViewController updateUIForIPHDismissed];
}

- (void)setOverflowMenuBlueDot:(BOOL)hasBlueDot {
  [_topToolbarViewController setOverflowMenuBlueDot:hasBlueDot];
  [_bottomToolbarViewController setOverflowMenuBlueDot:hasBlueDot];
  [HandlerForProtocol(self.browser->GetCommandDispatcher(), NewTabPageCommands)
      setNTPBlueDotVisible:hasBlueDot];
  [_verticalSidebarViewController setOverflowMenuBlueDot:hasBlueDot];
}

#pragma mark - SideSwipeToolbarInteracting

- (BOOL)isInsideToolbar:(CGPoint)point {
  return [self isPoint:point insideViewController:_topToolbarViewController] ||
         [self isPoint:point insideViewController:_bottomToolbarViewController];
}

#pragma mark - SideSwipeToolbarSnapshotProviding

- (UIImage*)toolbarSideSwipeSnapshotForWebState:(web::WebState*)webState
                                withToolbarType:(ToolbarType)toolbarType {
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
  [_toolbarButtonsMediator updateConsumer:toolbar withWebState:activeWebState];

  return toolbarSnapshot;
}

#pragma mark - ComposeboxAnimationBase

- (void)setEntrypointViewHidden:(BOOL)hidden {
  [_topToolbarViewController setLocationBarHidden:hidden];
  [_bottomToolbarViewController setLocationBarHidden:hidden];
}

- (UIView*)entrypointViewVisualCopy {
  if ([self isToolbarPositionBottom] || [self isNTP]) {
    return nil;
  }

  UIView* entrypointCopy = [_topToolbarViewController locationBarContainerCopy];
  UIView* locationBarSteadyViewVisualCopy =
      _topLocationBarCoordinator.locationBarSteadyViewVisualCopy;
  [entrypointCopy addSubview:locationBarSteadyViewVisualCopy];
  locationBarSteadyViewVisualCopy.translatesAutoresizingMaskIntoConstraints =
      NO;

  AddSameConstraints(entrypointCopy, locationBarSteadyViewVisualCopy);
  return entrypointCopy;
}

#pragma mark - LocationBarBadgeCommands

- (void)updateBadgeConfig:(LocationBarBadgeConfiguration*)config {
  [_topLocationBarCoordinator updateBadgeConfig:config];
  [_bottomLocationBarCoordinator updateBadgeConfig:config];
}

- (void)updateColorForIPH {
  [_topLocationBarCoordinator updateColorForIPH];
  [_bottomLocationBarCoordinator updateColorForIPH];
}

- (void)hideBadgeForType:(LocationBarBadgeType)type {
  [_topLocationBarCoordinator hideBadgeForType:type];
  [_bottomLocationBarCoordinator hideBadgeForType:type];
}

- (void)markDisplayedBadgeAsUnread:(BOOL)read {
  [_topLocationBarCoordinator markDisplayedBadgeAsUnread:read];
  [_bottomLocationBarCoordinator markDisplayedBadgeAsUnread:read];
}

- (void)setBadgeCustomLeadingViewType:(CustomLeadingViewType)type {
  [_topLocationBarCoordinator setBadgeCustomLeadingViewType:type];
  [_bottomLocationBarCoordinator setBadgeCustomLeadingViewType:type];
}

#pragma mark - ReaderModeChipCommands

- (void)showReaderModeChip {
  [_topLocationBarCoordinator.readerModeChipHandler showReaderModeChip];
  [_bottomLocationBarCoordinator.readerModeChipHandler showReaderModeChip];
}

- (void)hideReaderModeChip {
  [_topLocationBarCoordinator.readerModeChipHandler hideReaderModeChip];
  [_bottomLocationBarCoordinator.readerModeChipHandler hideReaderModeChip];
}

#pragma mark - ContextualPanelEntrypointCommands

- (void)notifyContextualPanelEntrypointIPHDismissed {
  [_topLocationBarCoordinator notifyContextualPanelEntrypointIPHDismissed];
  [_bottomLocationBarCoordinator notifyContextualPanelEntrypointIPHDismissed];
}

- (void)cancelContextualPanelEntrypointLoudMoment {
  [_topLocationBarCoordinator cancelContextualPanelEntrypointLoudMoment];
  [_bottomLocationBarCoordinator cancelContextualPanelEntrypointLoudMoment];
}

#pragma mark - PageActionMenuEntryPointCommands

- (void)toggleEntryPointHighlight:(BOOL)highlight {
  CHECK(IsPageActionMenuEnabled());
  [_topLocationBarCoordinator
      togglePageActionMenuEntryPointHighlight:highlight];
  [_bottomLocationBarCoordinator
      togglePageActionMenuEntryPointHighlight:highlight];
}

#pragma mark - ToolbarCommands

- (void)triggerToolbarSlideInAnimation {
  [_topToolbarViewController triggerToolbarSlideInAnimation];
  [_bottomToolbarViewController triggerToolbarSlideInAnimation];
}

- (void)indicateLensOverlayVisible:(BOOL)lensOverlayVisible {
  [_topLocationBarCoordinator setLensOverlayVisible:lensOverlayVisible];
  [_bottomLocationBarCoordinator setLensOverlayVisible:lensOverlayVisible];
}

- (void)focusLocationBarForVoiceOver {
  if (_topToolbarViewController.hasOmnibox) {
    [_topLocationBarCoordinator focusOmniboxForVoiceOver];
  } else {
    [_bottomLocationBarCoordinator focusOmniboxForVoiceOver];
  }
}

#pragma mark - LegacyToolbarMediatorDelegate

- (void)transitionOmniboxToToolbarType:(ToolbarType)toolbarType {
  // The toolbar position is driven by `MainToolbarMediator` through
  // `BrowserLayoutState`.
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

/// Returns the trait environment of the toolbars.
- (id<UITraitEnvironment>)traitEnvironment {
  return _topToolbarViewController;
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

// Creates a factory for the buttons of the toolbars and of the vertical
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
           showsAssistantButton:YES];
  if (incognito) {
    sidebar.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  }
  return sidebar;
}

// Hides the toolbars' control buttons while the vertical sidebar shows them, or
// shows them again.
- (void)setToolbarControlButtonsHiddenForVerticalSidebar:(BOOL)hidden {
  // Both toolbars hide their buttons, so the sidebar doesn't depend on which
  // one has the omnibox, which can change while the sidebar is shown.
  [_topToolbarViewController setControlButtonsHiddenForVerticalSidebar:hidden];
  [_bottomToolbarViewController
      setControlButtonsHiddenForVerticalSidebar:hidden];
}

// Creates a new toolbar mediator.
- (ToolbarMediator*)createToolbarMediatorTopPosition:(BOOL)topPosition {
  Browser* browser = self.browser;
  DefaultBrowserBannerPromoAppAgent* agent = nil;
  if (topPosition && !self.profile->IsOffTheRecord()) {
    agent = [DefaultBrowserBannerPromoAppAgent
        agentFromApp:browser->GetSceneState().profileState.appState];
  }

  ToolbarMediator* toolbarMediator = [[ToolbarMediator alloc]
              initWithWebStateList:browser->GetWebStateList()
            fullscreenBrowserAgent:FullscreenBrowserAgent::FromBrowser(browser)
                       topPosition:topPosition
      defaultBrowserBannerAppAgent:agent];
  CommandDispatcher* dispatcher = browser->GetCommandDispatcher();
  toolbarMediator.fullscreenCommands =
      HandlerForProtocol(dispatcher, FullscreenCommands);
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

// Updates the visual layout and child coordinators to match the given position.
- (void)updateLayoutForToolbarPosition:(ToolbarPosition)toolbarPosition {
  BOOL isToolbarAtBottom = toolbarPosition == ToolbarPosition::kBottom;
  [_topLocationBarCoordinator setLocationBarActive:!isToolbarAtBottom];
  [_topTextOnlyLocationBarCoordinator setLocationBarActive:!isToolbarAtBottom];
  [_bottomLocationBarCoordinator setLocationBarActive:isToolbarAtBottom];
  [_bottomTextOnlyLocationBarCoordinator
      setLocationBarActive:isToolbarAtBottom];

  [self.toolbarHeightDelegate toolbarsHeightChanged];
}

// Helper for public methods returning the toolbar height. Returns whether
// `toolbarView` is hidden. The toolbar is only legitimately hidden on the NTP.
// During transitions or navigations to a webpage, `toolbarView` may still have
// `isHidden == YES` before the layout pass finishes, so `NO` is returned
// immediately to lay out the webpage with full toolbar content insets.
- (BOOL)isToolbarHidden:(UIView*)toolbarView {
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
