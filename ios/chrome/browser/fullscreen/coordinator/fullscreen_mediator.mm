// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/coordinator/fullscreen_mediator.h"

#import <UIKit/UIKit.h>

#import <algorithm>
#import <optional>

#import "base/apple/foundation_util.h"
#import "base/auto_reset.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/time/time.h"
#import "base/types/pass_key.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_constants.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/scoped_fullscreen_disabler.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/browser_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/web/model/web_view_proxy/web_view_proxy_tab_helper.h"
#import "ios/chrome/browser/web/model/web_view_proxy/web_view_proxy_tab_helper_observer_bridge.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ios/web/public/content_type_util.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "ui/base/page_transition_types.h"

// C++ factory class that generates the PassKey required to mutate
// the FullscreenBrowserAgent.
class FullscreenMediatorPassKeyFactory {
 public:
  static base::PassKey<FullscreenMediatorPassKeyFactory> passkey() {
    return base::PassKey<FullscreenMediatorPassKeyFactory>();
  }
};

namespace {

// Helper function to return a passkey used to mutate the browser agent state.
inline base::PassKey<FullscreenMediatorPassKeyFactory> PassKey() {
  return FullscreenMediatorPassKeyFactory::passkey();
}

// Floors each edge of `insets` to the nearest lower physical pixel boundary so
// web content slightly overlaps adjacent toolbars instead of leaving a subpixel
// gap.
UIEdgeInsets FloorInsetsToPixel(UIEdgeInsets insets) {
  return UIEdgeInsetsMake(AlignValueToLowerPixel(insets.top),
                          AlignValueToLowerPixel(insets.left),
                          AlignValueToLowerPixel(insets.bottom),
                          AlignValueToLowerPixel(insets.right));
}

// Returns true while viewport insets are updated per frame via
// `-fullscreenDidUpdateInterpolatedProgress:`.
bool IsAnimatingViewportInsets(const FullscreenBrowserAgent* browser_agent) {
  if (@available(iOS 26, *)) {
    return browser_agent->is_animating();
  }
  return false;
}

}  // namespace

@interface FullscreenMediator () <BrowserLayoutStateObserver,
                                  CRWWebStateObserver,
                                  CRWWebViewScrollViewProxyObserver,
                                  FullscreenBrowserAgentObserving,
                                  WebStateListObserving,
                                  WebViewProxyTabHelperObserving>

// The active WebState.
@property(nonatomic, assign) web::WebState* webState;

// The scroll view proxy of the active WebState.
@property(nonatomic, weak) CRWWebViewScrollViewProxy* scrollViewProxy;

@end

@implementation FullscreenMediator {
  raw_ptr<FullscreenBrowserAgent> _browserAgent;
  raw_ptr<WebStateList> _webStateList;
  std::unique_ptr<WebStateListObserverBridge> _webStateListObserver;
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserver;
  std::unique_ptr<WebViewProxyTabHelperObserverBridge> _webViewProxyObserver;
  std::unique_ptr<FullscreenBrowserAgentObserverBridge> _browserAgentObserver;
  __weak BrowserLayoutState* _browserLayoutState;
  std::unique_ptr<ScopedFullscreenDisabler> _voiceOverDisabler;
  CGFloat _lastContentOffset;
  BOOL _isBottomOmnibox;
  BOOL _updatingInsets;
  BOOL _handlingScroll;
  // Indicates whether the inset ranges have been initialized on startup.
  BOOL _hasInitializedInsets;
  // Scroll distance since the start of the drag, or since the scroll direction
  // changed.
  CGFloat _scrollTotal;
  // The time at which the first scroll began in the current page session.
  std::optional<base::TimeTicks> _startScrollingTime;
  // Whether the time spent scrolling to bottom has been recorded for the
  // current page session.
  BOOL _isScrollingTimeRecorded;
  // Whether the current drag gesture started while scrolled to the bottom of
  // the page.
  BOOL _startedDragAtBottom;
  // Cached result of `-canCollapseToolbar`, updated when dragging starts, when
  // scroll baselines sync during/after zooming, or when content height or inset
  // ranges change.
  BOOL _canCollapseToolbar;
  // Last recorded content height to detect programmatic scroll clamping during
  // contentSize updates.
  CGFloat _lastContentHeight;
  // Last recorded vertical translation of the scroll view's pan gesture.
  CGFloat _lastPanTranslationY;
  // Last scroll delta driven by the user's touch while tracking.
  CGFloat _lastTrackingScrollDelta;
  // Whether a zoom gesture is active between
  // `webViewScrollViewWillBeginZooming:` and
  // `webViewScrollViewDidEndZooming:atScale:`. Keeps fullscreen locked across
  // pinch-to-bounce handoff frames or programmatic/double-tap zooms where
  // `zooming` and `zoomBouncing` can briefly both be `NO`.
  BOOL _inZoomGesture;
  // Number of unexpected programmatic scroll offset jumps intercepted and
  // restored during the current navigation session.
  int _unexpectedScrollJumpRestoredCount;

  // Wall-clock timestamp when the app entered background while in fullscreen.
  // Uses `base::Time` instead of `base::TimeTicks` because `mach_absolute_time`
  // pauses while the iOS device is asleep.
  std::optional<base::Time> _backgroundedWhileFullscreenTimestamp;
}

#pragma mark - Public

- (instancetype)initWithBrowserAgent:(FullscreenBrowserAgent*)browserAgent
                        webStateList:(WebStateList*)webStateList
                  browserLayoutState:(BrowserLayoutState*)browserLayoutState {
  if ((self = [super init])) {
    CHECK(browserAgent);
    CHECK(webStateList);
    CHECK(browserLayoutState);
    _browserAgent = browserAgent;
    _webStateList = webStateList;
    _browserLayoutState = browserLayoutState;
    [_browserLayoutState addObserver:self];
    _isBottomOmnibox =
        _browserLayoutState.toolbarPosition == ToolbarPosition::kBottom;
    _webStateListObserver = std::make_unique<WebStateListObserverBridge>(self);
    _webStateList->AddObserver(_webStateListObserver.get());
    _webStateObserver = std::make_unique<web::WebStateObserverBridge>(self);
    _webViewProxyObserver =
        std::make_unique<WebViewProxyTabHelperObserverBridge>(self);
    _browserAgentObserver =
        std::make_unique<FullscreenBrowserAgentObserverBridge>(self,
                                                               browserAgent);
    self.webState = _webStateList->GetActiveWebState();

    NSNotificationCenter* defaultCenter = [NSNotificationCenter defaultCenter];
    [defaultCenter
        addObserver:self
           selector:@selector(voiceOverStatusDidChange)
               name:UIAccessibilityVoiceOverStatusDidChangeNotification
             object:nil];
    [self updateVoiceOverDisablerAnimated:NO];
    [defaultCenter addObserver:self
                      selector:@selector(applicationDidEnterBackground)
                          name:UIApplicationDidEnterBackgroundNotification
                        object:nil];
    [defaultCenter addObserver:self
                      selector:@selector(applicationWillEnterForeground)
                          name:UIApplicationWillEnterForegroundNotification
                        object:nil];
    [defaultCenter addObserver:self
                      selector:@selector(keyboardWillShow:)
                          name:UIKeyboardWillShowNotification
                        object:nil];
    [defaultCenter addObserver:self
                      selector:@selector(keyboardWillChangeFrame:)
                          name:UIKeyboardWillChangeFrameNotification
                        object:nil];
    // On iPadOS, collapsing the software keyboard while keeping focus (e.g.
    // with a hardware keyboard) can post only
    // `UIKeyboardDidChangeFrameNotification` without
    // `UIKeyboardWillChangeFrameNotification` or
    // `UIKeyboardWillHideNotification`.
    [defaultCenter addObserver:self
                      selector:@selector(keyboardDidChangeFrame:)
                          name:UIKeyboardDidChangeFrameNotification
                        object:nil];
    [defaultCenter addObserver:self
                      selector:@selector(keyboardWillHide:)
                          name:UIKeyboardWillHideNotification
                        object:nil];
  }
  return self;
}

- (void)disconnect {
  _voiceOverDisabler.reset();
  _browserAgent = nullptr;
  if (_webStateList) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
    _webStateListObserver = nullptr;
    _webStateList = nullptr;
  }
  self.webState = nullptr;
  _webStateObserver = nullptr;
  _browserAgentObserver = nullptr;
  _webViewProxyObserver = nullptr;
  [_browserLayoutState removeObserver:self];
  _browserLayoutState = nil;
  [[NSNotificationCenter defaultCenter] removeObserver:self];
}

- (BOOL)isScrolledToBottomForTesting {
  return [self isScrolledToBottom];
}

#pragma mark - Properties

- (void)setWebState:(web::WebState*)webState {
  if (_webState == webState) {
    return;
  }
  if (_webState) {
    _webState->RemoveObserver(_webStateObserver.get());
    WebViewProxyTabHelper::FromWebState(_webState)->RemoveObserver(
        _webViewProxyObserver.get());
  }
  _webState = webState;
  [self resetScrollTrackingState];
  if (_webState) {
    _webState->AddObserver(_webStateObserver.get());
    WebViewProxyTabHelper* tabHelper =
        WebViewProxyTabHelper::FromWebState(_webState);
    tabHelper->AddObserver(_webViewProxyObserver.get());
    self.scrollViewProxy = tabHelper->GetWebViewProxy().scrollViewProxy;
    _browserAgent->ClearForceFullscreen(PassKey(),
                                        ForceFullscreenFeature::kHideToolbars);
    _browserAgent->ExitFullscreen(PassKey(),
                                  FullscreenModeTransitionTrigger::kTabSwitch,
                                  /*animated=*/false);
  } else {
    self.scrollViewProxy = nil;
  }
}

- (void)setScrollViewProxy:(CRWWebViewScrollViewProxy*)scrollViewProxy {
  if (_scrollViewProxy == scrollViewProxy) {
    return;
  }
  [_scrollViewProxy removeObserver:self];
  _scrollViewProxy = scrollViewProxy;
  [_scrollViewProxy addObserver:self];
  _canCollapseToolbar = NO;
  _inZoomGesture = NO;
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  if (status.active_web_state_change()) {
    self.webState = status.new_active_web_state;
  }
}

#pragma mark - BrowserLayoutStateObserver

- (void)browserLayoutState:(BrowserLayoutState*)layoutState
    didChangeToolbarPosition:(ToolbarPosition)toolbarPosition {
  BOOL isCurrentLayoutBottomOmnibox =
      toolbarPosition == ToolbarPosition::kBottom;
  if (_isBottomOmnibox == isCurrentLayoutBottomOmnibox) {
    return;
  }
  _isBottomOmnibox = isCurrentLayoutBottomOmnibox;
  _browserAgent->InvalidateInsetRange();
}

#pragma mark - CRWWebStateObserver

- (void)webStateWasShown:(web::WebState*)webState {
  id<CRWWebViewProxy> webView =
      WebViewProxyTabHelper::FromWebState(webState)->GetWebViewProxy();
  if (@available(iOS 26, *)) {
    webView.shouldUseViewContentInset = YES;
  } else {
    webView.shouldUseViewContentInset = NO;
  }
  // TODO(crbug.com/496229929): Call InvalidateInsetRange() from the correct
  // event(s).
  if (!_hasInitializedInsets) {
    _browserAgent->InvalidateInsetRange();
    _hasInitializedInsets = YES;
  } else {
    [self setViewportInsetRange];
  }
  [self updateViewportInsets];
}

- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigationContext {
  if (!navigationContext->IsSameDocument()) {
    [self resetScrollTrackingState];
    const ui::PageTransition transition =
        navigationContext->GetPageTransition();
    // Exclude back/forward navigations to a previously reloaded history entry,
    // which preserve `PAGE_TRANSITION_RELOAD` as their core type.
    const BOOL isReload =
        !(transition & ui::PAGE_TRANSITION_FORWARD_BACK) &&
        ui::PageTransitionCoreTypeIs(transition, ui::PAGE_TRANSITION_RELOAD);
    const FullscreenModeTransitionTrigger trigger =
        isReload ? FullscreenModeTransitionTrigger::kPageReload
                 : FullscreenModeTransitionTrigger::kNavigation;
    _browserAgent->ClearForceFullscreen(PassKey(),
                                        ForceFullscreenFeature::kHideToolbars);
    _browserAgent->ExitFullscreen(PassKey(), trigger, /*animated=*/true);
    if (!IsAnimatingViewportInsets(_browserAgent)) {
      [self updateViewportInsets];
    }
  }
}

- (void)webStateDestroyed:(web::WebState*)webState {
  DCHECK_EQ(self.webState, webState);
  self.webState = nullptr;
}

#pragma mark - WebViewProxyTabHelperObserving

- (void)webViewProxyDidChange:(WebViewProxyTabHelper*)tabHelper {
  self.scrollViewProxy = tabHelper->GetWebViewProxy().scrollViewProxy;
}

- (void)webViewProxyTabHelperWasDestroyed:(WebViewProxyTabHelper*)tabHelper {
  self.scrollViewProxy = nil;
}

#pragma mark - CRWWebViewScrollViewProxyObserver

- (BOOL)webViewScrollViewShouldScrollToTop:
    (CRWWebViewScrollViewProxy*)webViewScrollViewProxy {
  // Exit fullscreen when the status bar is tapped, but don't allow the scroll-
  // to-top animation to occur if the toolbars are fully collapsed.
  BOOL scrollToTop = _browserAgent->State() != FullscreenState::kUICollapsed;
  _browserAgent->ExitFullscreen(
      PassKey(), FullscreenModeTransitionTrigger::kUserTappedStatusBar,
      /*animated=*/true);
  return scrollToTop;
}

- (void)webViewScrollViewDidScroll:(CRWWebViewScrollViewProxy*)scrollView {
  CGFloat previousContentOffset = _lastContentOffset;
  CGFloat contentOffset = scrollView.contentOffset.y;
  CGFloat delta = contentOffset - _lastContentOffset;
  _lastContentOffset = contentOffset;

  if (_handlingScroll || _updatingInsets) {
    return;
  }

  // Ignore scroll updates while zooming or bouncing back from a zoom limit so
  // pinch-driven offset and `contentSize` changes neither toggle toolbars nor
  // trigger programmatic offset restoration (crbug.com/597792244).
  if ([self isZoomingOrBouncing]) {
    [self syncScrollTrackingBaseline:scrollView];
    return;
  }

  // Ignore programmatic scrolls (e.g. from inset updates), except when content
  // fits within the collapsed viewport and WebKit clamps `contentOffset`.
  // Only process other scroll events when actively driven by the user's touch
  // or residual momentum.
  if (!scrollView.isDragging && !scrollView.isDecelerating) {
    [self exitFullscreenIfContentFitsCollapsedViewport];
    return;
  }

  CGFloat contentHeight = scrollView.contentSize.height;
  BOOL contentHeightChanged = contentHeight != _lastContentHeight;
  _lastContentHeight = contentHeight;

  CGPoint panTranslation = [scrollView.panGestureRecognizer
      translationInView:scrollView.panGestureRecognizer.view];
  CGFloat panTransDelta = panTranslation.y - _lastPanTranslationY;
  _lastPanTranslationY = panTranslation.y;

  // Ignore programmatic `contentOffset` adjustments triggered by WebKit layer
  // tree commits during `contentSize` updates while a drag or deceleration is
  // active, and exit fullscreen if content shrunk to fit the collapsed
  // viewport.
  if (contentHeightChanged) {
    _canCollapseToolbar = [self canCollapseToolbar];
    [self exitFullscreenIfContentFitsCollapsedViewport];
    return;
  }

  if (delta == 0) {
    return;
  }

  CGFloat minOffset = -scrollView.contentInset.top;
  CGFloat scrollViewHeight = CGRectGetHeight(scrollView.frame);
  CGFloat maxOffset = std::max(minOffset, contentHeight - scrollViewHeight +
                                              scrollView.contentInset.bottom);

  // Check if content is scrolled past the top. Allow upward (`delta < 0`)
  // scrolls when toolbars are collapsed so pulling down at the top can still
  // reveal them (e.g., bottom omnibox where `topInsetRemaining == 0`, or fast
  // swipes).
  CGFloat topInsetRemaining =
      _browserAgent->max_insets().top - _browserAgent->insets().top;
  if (contentOffset + topInsetRemaining <= minOffset &&
      (delta > 0 || _browserAgent->State() == FullscreenState::kUIExpanded)) {
    return;
  }
  // Check if content is scrolled past the bottom. Allow upward (`delta < 0`)
  // scrolls when the page has no scrollable range (`maxOffset == minOffset`)
  // so a shrunk page cannot block scroll-to-exit.
  if (contentOffset > maxOffset && (delta > 0 || maxOffset > minOffset)) {
    return;
  }
  // Exclude bottom overscroll when returning to or into the scrollable range so
  // clamping or rubber-banding back to `maxOffset` does not emit a spurious
  // upward scroll delta.
  if (previousContentOffset > maxOffset && maxOffset > minOffset) {
    delta = contentOffset - maxOffset;
    if (delta == 0) {
      return;
    }
  }

  // Ignore programmatic `contentOffset` adjustments triggered by WebKit layer
  // tree commits (e.g., `adjustMainFrameDelegatedScrollPosition`) while a drag
  // or deceleration is active. When WebKit snaps `contentOffset` without pan
  // gesture movement or against active deceleration within the scrollable
  // bounds, restore `previousContentOffset` so the page does not visibly jump.
  // Check `panTransDelta == 0` rather than requiring opposite signs because
  // dragging the native scroll indicator moves the pan gesture in the same
  // direction as `contentOffset`.
  BOOL isProgrammaticTrackingScroll =
      scrollView.isTracking && panTransDelta == 0;
  BOOL isOpposingDecelerationScroll =
      !scrollView.isTracking && scrollView.isDecelerating &&
      _lastTrackingScrollDelta != 0 && delta * _lastTrackingScrollDelta < 0;
  if (isProgrammaticTrackingScroll || isOpposingDecelerationScroll) {
    BOOL canRestoreOffset =
        previousContentOffset > minOffset && previousContentOffset < maxOffset;
    if (canRestoreOffset) {
      ++_unexpectedScrollJumpRestoredCount;
      _lastContentOffset = previousContentOffset;
      _updatingInsets = YES;
      scrollView.contentOffset =
          CGPointMake(scrollView.contentOffset.x, previousContentOffset);
      _updatingInsets = NO;
    }
    return;
  }

  if (scrollView.isTracking) {
    _lastTrackingScrollDelta = delta;
  }

  if (!_browserAgent->IsEnabled() || _browserAgent->IsForceFullscreen()) {
    return;
  }

  // Prevent short pages from collapsing the toolbars on downward scrolls while
  // still allowing upward scrolls to expand them.
  if (delta > 0 && !_canCollapseToolbar) {
    return;
  }

  if (IsFullscreenEasedTransitionsEnabled() && _browserAgent->is_animating()) {
    return;
  }
  _handlingScroll = YES;

  // If the direction changed, reset the _scrollTotal.
  if ((delta > 0 && _scrollTotal < 0) || (delta < 0 && _scrollTotal > 0)) {
    _scrollTotal = delta;
  } else {
    _scrollTotal += delta;
  }

  CGFloat scrollVelocity = 0.0;
  if (IsFullscreenEasedTransitionsEnabled()) {
    CGPoint panVelocity = [scrollView.panGestureRecognizer
        velocityInView:scrollView.panGestureRecognizer.view];
    scrollVelocity = std::abs(panVelocity.y);
  }

  _browserAgent->IncrementalScroll(delta, scrollVelocity, PassKey());

  if (IsFullscreenEasedTransitionsEnabled()) {
    CGFloat progress = _browserAgent->top_progress();
    switch (_browserAgent->settled_state()) {
      case FullscreenState::kUIExpanded:
        if (progress <= kEnterFullscreenProgressThreshold) {
          _browserAgent->EnterFullscreen(
              PassKey(),
              FullscreenModeTransitionTrigger::kUserInitiatedFinishedByCode,
              /*animated=*/true);
        }
        break;
      case FullscreenState::kUICollapsed:
        if (progress >= kExitFullscreenProgressThreshold) {
          _browserAgent->ExitFullscreen(
              PassKey(),
              FullscreenModeTransitionTrigger::kUserInitiatedFinishedByCode,
              /*animated=*/true);
        }
        break;
      case FullscreenState::kInProgress:
        break;
    }
  }

  _handlingScroll = NO;
}

- (void)webViewScrollViewWillBeginDragging:
    (CRWWebViewScrollViewProxy*)webViewScrollViewProxy {
  // Skip normal drag setup while zooming so pinch-out rubber-banding cannot
  // trigger `-exitFullscreenIfContentFitsCollapsedViewport` and the synced
  // `_lastPanTranslationY` is preserved instead of reset to 0.
  if ([self isZoomingOrBouncing]) {
    [self syncScrollTrackingBaseline:webViewScrollViewProxy];
    _startedDragAtBottom = NO;
    return;
  }
  _lastContentOffset = webViewScrollViewProxy.contentOffset.y;
  _lastContentHeight = webViewScrollViewProxy.contentSize.height;
  // Reset to 0 rather than reading `translationInView:` because UIKit has
  // already accumulated the initial pan translation when `willBeginDragging`
  // fires, and applies that initial translation on the first `didScroll`.
  _lastPanTranslationY = 0;
  _lastTrackingScrollDelta = 0;
  _scrollTotal = 0;
  if ([self exitFullscreenIfContentFitsCollapsedViewport]) {
    _canCollapseToolbar = NO;
    _startedDragAtBottom = NO;
    return;
  }
  _canCollapseToolbar = [self canCollapseToolbar];
  _startedDragAtBottom =
      [self isScrolledToBottom] &&
      _browserAgent->State() == FullscreenState::kUICollapsed;
  if (!_startScrollingTime.has_value() && _canCollapseToolbar) {
    _startScrollingTime = base::TimeTicks::Now();
    _isScrollingTimeRecorded = NO;
  }
}

- (void)webViewScrollViewWillEndDragging:
            (CRWWebViewScrollViewProxy*)webViewScrollViewProxy
                            withVelocity:(CGPoint)velocity
                     targetContentOffset:(inout CGPoint*)targetContentOffset {
  if ([self isZoomingOrBouncing]) {
    return;
  }
  if (velocity.y != 0) {
    _lastTrackingScrollDelta = velocity.y;
  }
}

- (void)webViewScrollViewDidEndDragging:
            (CRWWebViewScrollViewProxy*)webViewScrollViewProxy
                         willDecelerate:(BOOL)decelerate {
  if (!decelerate) {
    [self snap];
    _startedDragAtBottom = NO;
    [self recordScrollToBottomMetricIfApplicable];
  }
}

- (void)webViewScrollViewDidEndDecelerating:
    (CRWWebViewScrollViewProxy*)webViewScrollViewProxy {
  [self snap];
  _startedDragAtBottom = NO;
  [self recordScrollToBottomMetricIfApplicable];
}

- (void)webViewScrollViewWillBeginZooming:
    (CRWWebViewScrollViewProxy*)webViewScrollViewProxy {
  _inZoomGesture = YES;
  _startedDragAtBottom = NO;
  [self syncScrollTrackingBaseline:webViewScrollViewProxy];
}

- (void)webViewScrollViewDidEndZooming:
            (CRWWebViewScrollViewProxy*)webViewScrollViewProxy
                               atScale:(CGFloat)scale {
  _inZoomGesture = NO;
  [self syncScrollTrackingBaseline:webViewScrollViewProxy];
  // UIKit invokes `scrollViewDidEndZooming:withView:atScale:` once any zoom
  // bounce completes, so snap any toolbar caught mid-transition if idle.
  if (!webViewScrollViewProxy.dragging &&
      !webViewScrollViewProxy.decelerating) {
    [self snap];
  }
}

- (void)webViewScrollViewProxyDidSetScrollView:
    (CRWWebViewScrollViewProxy*)webViewScrollViewProxy {
  _inZoomGesture = NO;
}

#pragma mark - FullscreenCommands

- (void)enterFullscreenWithTrigger:(FullscreenModeTransitionTrigger)trigger
                          animated:(BOOL)animated {
  _browserAgent->EnterFullscreen(PassKey(), trigger, animated);
}

- (void)exitFullscreenWithTrigger:(FullscreenModeTransitionTrigger)trigger
                         animated:(BOOL)animated {
  _browserAgent->ExitFullscreen(PassKey(), trigger, animated);
}

- (void)disableFullscreenWithTrigger:(FullscreenModeTransitionTrigger)trigger
                            animated:(BOOL)animated {
  _browserAgent->IncrementDisabledCounter(PassKey(), trigger, animated);
}

- (void)reenableFullscreen {
  _browserAgent->DecrementDisabledCounter(PassKey());
}

- (void)forceFullscreen:(BOOL)enable feature:(ForceFullscreenFeature)feature {
  _browserAgent->ForceFullscreen(PassKey(), enable, feature);
}

- (void)exitForceFullscreenWithTrigger:
    (FullscreenModeTransitionTrigger)trigger {
  _browserAgent->ExitForceFullscreen(PassKey(), trigger);
}

#pragma mark - System Notifications

- (void)voiceOverStatusDidChange {
  [self updateVoiceOverDisablerAnimated:YES];
}

// Returns whether VoiceOver is currently running.
- (BOOL)isVoiceOverRunning {
  return UIAccessibilityIsVoiceOverRunning();
}

// Creates `_voiceOverDisabler` with `kDisabledByVoiceOver` when VoiceOver is
// running, or releases it when VoiceOver stops.
- (void)updateVoiceOverDisablerAnimated:(BOOL)animated {
  _voiceOverDisabler =
      [self isVoiceOverRunning]
          ? std::make_unique<ScopedFullscreenDisabler>(
                self, FullscreenModeTransitionTrigger::kDisabledByVoiceOver,
                animated)
          : nullptr;
}

- (void)applicationDidEnterBackground {
  _browserAgent->ClearForceFullscreen(PassKey(),
                                      ForceFullscreenFeature::kHideToolbars);
  if (_browserAgent->State() == FullscreenState::kUIExpanded ||
      _browserAgent->IsForceFullscreen()) {
    _backgroundedWhileFullscreenTimestamp = std::nullopt;
  } else {
    _backgroundedWhileFullscreenTimestamp = base::Time::Now();
  }
  [self exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                      kAppBackgrounded
                         animated:NO];
}

- (void)applicationWillEnterForeground {
  if (_backgroundedWhileFullscreenTimestamp.has_value()) {
    RecordFullscreenBackgroundDuration(
        base::Time::Now() - _backgroundedWhileFullscreenTimestamp.value());
    _backgroundedWhileFullscreenTimestamp = std::nullopt;
  }
  [self exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::
                                      kAppForegrounded
                         animated:NO];
}

- (void)keyboardWillShow:(NSNotification*)notification {
  [self updateKeyboardHeightFromNotification:notification];
}

- (void)keyboardWillChangeFrame:(NSNotification*)notification {
  [self updateKeyboardHeightFromNotification:notification];
}

- (void)keyboardDidChangeFrame:(NSNotification*)notification {
  [self updateKeyboardHeightFromNotification:notification];
}

- (void)keyboardWillHide:(NSNotification*)notification {
  if ([self isKeyboardNotificationFromOtherScreen:notification]) {
    return;
  }
  _browserAgent->SetKeyboardObscuredInset(0);
}

- (void)updateKeyboardHeightFromNotification:(NSNotification*)notification {
  if (!self.webState ||
      [self isKeyboardNotificationFromOtherScreen:notification]) {
    return;
  }

  UIView* view = self.webState->GetView();
  if (!view.window) {
    return;
  }

  _browserAgent->SetKeyboardObscuredInset(
      VisibleKeyboardHeightFromNotification(notification, view.window));
}

// Returns YES if `notification` originates from a different screen than the
// active WebState's window.
- (BOOL)isKeyboardNotificationFromOtherScreen:(NSNotification*)notification {
  UIScreen* notificationScreen =
      base::apple::ObjCCast<UIScreen>(notification.object);
  UIScreen* windowScreen =
      self.webState ? self.webState->GetView().window.windowScene.screen : nil;
  return notificationScreen && windowScreen &&
         notificationScreen != windowScreen;
}

#pragma mark - FullscreenBrowserAgentObserving

- (void)fullscreenDidUpdateState:(FullscreenBrowserAgent*)agent {
  if (IsAnimatingViewportInsets(agent) && !agent->invalidating_inset_range()) {
    // Sync bottom content inset (frame-0 expansion range and mid-animation
    // keyboard updates); obscuredInsets are updated per frame via
    // `-fullscreenDidUpdateInterpolatedProgress:`.
    CGFloat bottomInset = agent->interpolated_insets().bottom;
    [self syncBottomContentInsetForObscuredBottomInset:bottomInset];
    return;
  }
  [self updateViewportInsets];
}

- (void)fullscreenDidUpdateInterpolatedProgress:(FullscreenBrowserAgent*)agent {
  if (@available(iOS 26, *)) {
    [self applyObscuredInsets:agent->interpolated_insets()];
  }
}

- (void)fullscreenDidUpdateObscuredInsetRange:(FullscreenBrowserAgent*)agent {
  [self setViewportInsetRange];
  _canCollapseToolbar = [self canCollapseToolbar];
}

- (void)fullscreen:(FullscreenBrowserAgent*)agent
     didTransition:(FullscreenTransition)transition {
  _scrollTotal = 0;
}

#pragma mark - Private

// Sets the min/max viewport insets for the current WebView.
- (void)setViewportInsetRange {
  if (!self.webState) {
    return;
  }

  id<CRWWebViewProxy> webView =
      WebViewProxyTabHelper::FromWebState(self.webState)->GetWebViewProxy();
  [webView setMinimumViewportInset:_browserAgent->min_insets()
              maximumViewportInset:_browserAgent->max_insets()];
}

// Updates the WebView's obscuredInsets and the scroll view's contentInset.
- (void)updateViewportInsets {
  [self applyObscuredInsets:_browserAgent->insets()];
}

// Applies `obscuredInsets` to the active WebView and syncs the scroll view's
// bottom content inset with any overlapping keyboard inset.
- (void)applyObscuredInsets:(UIEdgeInsets)obscuredInsets {
  if (!self.webState) {
    return;
  }

  obscuredInsets = FloorInsetsToPixel(obscuredInsets);

  id<CRWWebViewProxy> webView =
      WebViewProxyTabHelper::FromWebState(self.webState)->GetWebViewProxy();
  CRWWebViewScrollViewProxy* scrollView = self.scrollViewProxy;

  base::AutoReset<BOOL> updatingInsets(&_updatingInsets, YES);
  if (_browserAgent->invalidating_inset_range()) {
    // Preserve perceived scroll position on rotation or omnibox position
    // change.
    CGPoint offset = scrollView.contentOffset;
    offset.y += scrollView.contentInset.top;
    webView.obscuredInsets = obscuredInsets;
    offset.y -= scrollView.contentInset.top;
    scrollView.contentOffset = offset;
  } else {
    webView.obscuredInsets = obscuredInsets;
  }
  [self syncBottomContentInsetForObscuredBottomInset:obscuredInsets.bottom];
}

// Syncs the scroll view's bottom content inset with `obscuredBottomInset` and
// the keyboard inset, adjusted for pre-iOS 26 frame resizing.
- (void)syncBottomContentInsetForObscuredBottomInset:
    (CGFloat)obscuredBottomInset {
  web::WebState* webState = self.webState;
  if (!webState) {
    return;
  }
  // On iOS 26+ while expanding, keep `contentInset.bottom` at least at
  // `content_insets().bottom` (target toolbar + keyboard) so
  // `animate_alongside` callbacks (such as `-scrollToBottom`) see the full
  // scrollable range on frame 0 and later per-frame ticks do not clamp it.
  CGFloat bottomContentInset = AlignValueToLowerPixel(
      std::max(obscuredBottomInset, _browserAgent->content_insets().bottom));
  if (!@available(iOS 26, *)) {
    if (!web::IsContentTypePdf(webState->GetContentsMimeType())) {
      // Below iOS 26, CRWWebViewContentView insets the frame by
      // `obscuredInsets` (except PDFs), so only inset the keyboard overflow.
      bottomContentInset -= AlignValueToLowerPixel(obscuredBottomInset);
    }
  }
  CRWWebViewScrollViewProxy* scrollView = self.scrollViewProxy;
  if (scrollView.contentInset.bottom != bottomContentInset) {
    base::AutoReset<BOOL> updatingInsets(&_updatingInsets, YES);
    UIEdgeInsets updatedContentInset = scrollView.contentInset;
    updatedContentInset.bottom = bottomContentInset;
    scrollView.contentInset = updatedContentInset;
    if (!scrollView.automaticallyAdjustsScrollIndicatorInsets) {
      scrollView.verticalScrollIndicatorInsets = updatedContentInset;
      scrollView.horizontalScrollIndicatorInsets = updatedContentInset;
    }
  }
}

// Advances `_scrollViewProxy.contentOffset.y` so the bottom of the page rests
// just above the expanded bottom chrome. Assumes viewport insets and frame
// updates for the transition have already been applied.
- (void)scrollToBottom {
  if (!_scrollViewProxy) {
    return;
  }
  CGFloat scrollViewHeight = CGRectGetHeight(_scrollViewProxy.frame);
  if (_scrollViewProxy.contentSize.height <= 0.0 || scrollViewHeight <= 0.0) {
    return;
  }
  CGFloat bottomOffset = _scrollViewProxy.contentSize.height -
                         scrollViewHeight +
                         _scrollViewProxy.contentInset.bottom;
  CGPoint offset = _scrollViewProxy.contentOffset;
  if (bottomOffset > offset.y) {
    base::AutoReset<BOOL> updatingInsets(&_updatingInsets, YES);
    offset.y = bottomOffset;
    _scrollViewProxy.contentOffset = offset;
  }
}

// Snaps the fullscreen progress to 0.0 or 1.0.
- (void)snap {
  if (!_browserAgent->IsEnabled() || _browserAgent->IsForceFullscreen() ||
      [self isZoomingOrBouncing]) {
    return;
  }

  if ([self exitFullscreenIfContentFitsCollapsedViewport]) {
    return;
  }

  // Show the toolbars if the user started dragging at the bottom of the page
  // and finished dragging while still at the bottom with the toolbars fully
  // collapsed. Advance `contentOffset.y` alongside the expanding bottom chrome
  // so the bottom of the page rests just above it.
  if (_startedDragAtBottom && [self isScrolledToBottom] &&
      _browserAgent->State() != FullscreenState::kUIExpanded) {
    __weak __typeof(self) weakSelf = self;
    _browserAgent->ExitFullscreen(
        PassKey(), FullscreenModeTransitionTrigger::kBottomReached,
        /*animated=*/true, ^{
          [weakSelf scrollToBottom];
        });
    return;
  }

  CGFloat topProgress = _browserAgent->top_progress();
  CGFloat bottomProgress = _browserAgent->bottom_progress();
  if (_lastContentOffset != 0) {
    if ((topProgress == 0.0 && bottomProgress == 0.0) ||
        (topProgress == 1.0 && bottomProgress == 1.0)) {
      return;
    }
  }

  // Top and bottom toolbars track separate progress values. When the top
  // toolbar cannot collapse (e.g. bottom omnibox mode), `min_insets().top`
  // equals `max_insets().top` and `topProgress` stays at 1.0, so fall back to
  // `bottomProgress` as the effective toolbar progress.
  CGFloat progress = topProgress;
  if (_browserAgent->min_insets().top == _browserAgent->max_insets().top) {
    progress = bottomProgress;
  }

  BOOL shouldEnterFullscreen = NO;
  if ([self canCollapseToolbar]) {
    if (IsFullscreenEasedTransitionsEnabled()) {
      shouldEnterFullscreen =
          _browserAgent->settled_state() == FullscreenState::kUICollapsed;
    } else if (_scrollTotal > kFullscreenSnapThreshold) {
      shouldEnterFullscreen = YES;
    } else if (_scrollTotal >= -kFullscreenSnapThreshold &&
               _lastContentOffset != 0) {
      shouldEnterFullscreen = progress < 0.5;
    }
  }

  RecordFullscreenSnapProgress(progress, /*is_enter=*/shouldEnterFullscreen);
  if (shouldEnterFullscreen) {
    _browserAgent->EnterFullscreen(
        PassKey(),
        FullscreenModeTransitionTrigger::kUserInitiatedFinishedByCode,
        /*animated=*/true);
  } else {
    _browserAgent->ExitFullscreen(
        PassKey(),
        FullscreenModeTransitionTrigger::kUserInitiatedFinishedByCode,
        /*animated=*/true);
  }
}

// Returns the viewport height when toolbars are fully collapsed, or 0.0 if the
// scroll view is missing or has non-positive frame height.
- (CGFloat)collapsedViewportHeight {
  CGFloat frameHeight = CGRectGetHeight(_scrollViewProxy.frame);
  if (frameHeight <= 0.0) {
    return 0.0;
  }
  if (!@available(iOS 26, *)) {
    if (self.webState &&
        web::IsContentTypePdf(self.webState->GetContentsMimeType())) {
      // Below iOS 26, `CRWWebViewContentView` insets the PDF WebView's top
      // frame edge by `max_insets().top` and leaves its bottom un-inset.
      return frameHeight + _browserAgent->max_insets().top -
             (_browserAgent->min_insets().top +
              _browserAgent->min_insets().bottom);
    }
    // Below iOS 26, `CRWWebViewContentView` insets the WebView's frame by
    // `insets()`.
    return frameHeight +
           (_browserAgent->insets().top - _browserAgent->min_insets().top) +
           (_browserAgent->insets().bottom -
            _browserAgent->min_insets().bottom);
  }
  return frameHeight -
         (_browserAgent->min_insets().top + _browserAgent->min_insets().bottom);
}

// Returns whether the content is tall enough to collapse the toolbar.
- (BOOL)canCollapseToolbar {
  CGFloat contentHeight = _scrollViewProxy.contentSize.height;
  CGFloat collapsedViewportHeight = [self collapsedViewportHeight];
  if (contentHeight <= 0.0 || collapsedViewportHeight <= 0.0) {
    return NO;
  }
  return contentHeight > collapsedViewportHeight +
                             _browserAgent->max_insets().top +
                             _browserAgent->max_insets().bottom;
}

// Exits fullscreen if content fits within the collapsed viewport. Returns YES
// if an exit transition was triggered.
- (BOOL)exitFullscreenIfContentFitsCollapsedViewport {
  if (_browserAgent->IsForceFullscreen() ||
      _browserAgent->State() == FullscreenState::kUIExpanded) {
    return NO;
  }
  CGFloat contentHeight = _scrollViewProxy.contentSize.height;
  CGFloat collapsedViewportHeight = [self collapsedViewportHeight];
  if (contentHeight <= 0.0 || collapsedViewportHeight <= 0.0 ||
      contentHeight > collapsedViewportHeight) {
    return NO;
  }
  _scrollTotal = 0;
  _browserAgent->ExitFullscreen(PassKey(),
                                FullscreenModeTransitionTrigger::kForcedByCode,
                                /*animated=*/true);
  return YES;
}

// Returns whether the view is scrolled all the way to the bottom.
- (BOOL)isScrolledToBottom {
  if (!_scrollViewProxy) {
    return NO;
  }
  CGFloat contentOffset = _scrollViewProxy.contentOffset.y;
  CGFloat scrollViewHeight = CGRectGetHeight(_scrollViewProxy.frame);
  CGFloat contentHeight = _scrollViewProxy.contentSize.height;
  return contentOffset + scrollViewHeight -
             _scrollViewProxy.contentInset.bottom >=
         contentHeight - 1.0;
}

// Returns whether the scroll view is actively zooming or bouncing back from a
// zoom limit.
- (BOOL)isZoomingOrBouncing {
  if (_inZoomGesture) {
    return YES;
  }
  CRWWebViewScrollViewProxy* scrollViewProxy = self.scrollViewProxy;
  return scrollViewProxy.zooming || scrollViewProxy.zoomBouncing;
}

// Syncs tracked scroll baselines and `_canCollapseToolbar` to `scrollView`'s
// current state so the next scroll event does not treat zoom-driven changes as
// a scroll delta or programmatic jump.
- (void)syncScrollTrackingBaseline:(CRWWebViewScrollViewProxy*)scrollView {
  _lastContentOffset = scrollView.contentOffset.y;
  _lastContentHeight = scrollView.contentSize.height;
  UIPanGestureRecognizer* panGestureRecognizer =
      scrollView.panGestureRecognizer;
  _lastPanTranslationY =
      [panGestureRecognizer translationInView:panGestureRecognizer.view].y;
  _lastTrackingScrollDelta = 0;
  _scrollTotal = 0;
  _canCollapseToolbar = [self canCollapseToolbar];
}

// Resets per-page and per-gesture scroll tracking state.
- (void)resetScrollTrackingState {
  RecordFullscreenUnexpectedScrollOffsetJumpRestoredCount(
      _unexpectedScrollJumpRestoredCount);
  _unexpectedScrollJumpRestoredCount = 0;
  _startScrollingTime = std::nullopt;
  _isScrollingTimeRecorded = NO;
  _startedDragAtBottom = NO;
  _canCollapseToolbar = NO;
  _inZoomGesture = NO;
  _lastContentOffset = 0;
  _lastContentHeight = 0;
  _lastPanTranslationY = 0;
  _lastTrackingScrollDelta = 0;
  _scrollTotal = 0;
}

// Records the time spent scrolling to the bottom if applicable.
- (void)recordScrollToBottomMetricIfApplicable {
  // Pinch-out rubber-banding can temporarily shrink `contentSize` below the
  // viewport and make `-isScrolledToBottom` report `YES`.
  if ([self isZoomingOrBouncing]) {
    return;
  }
  if (!_isScrollingTimeRecorded && _startScrollingTime.has_value() &&
      [self isScrolledToBottom]) {
    base::UmaHistogramLongTimes(
        kFullscreenScrollToTheBottomTime,
        base::TimeTicks::Now() - _startScrollingTime.value());
    _isScrollingTimeRecorded = YES;
  }
}

@end
