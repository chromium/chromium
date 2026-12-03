// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/web_state/ui/crw_context_menu_controller.h"

#import "base/check.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/values.h"
#import "ios/web/common/crw_viewport_adjustment.h"
#import "ios/web/common/crw_viewport_adjustment_container.h"
#import "ios/web/common/features.h"
#import "ios/web/js_features/context_menu/context_menu_params_utils.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/ui/context_menu_params.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_delegate.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "ios/web/web_state/ui/buildflags.h"
#import "ios/web/web_state/ui/crw_context_menu_element_fetcher.h"
#import "ui/gfx/geometry/rect_f.h"
#import "ui/gfx/image/image.h"

namespace {

const CGFloat kJavaScriptTimeout = 0.5;

// Wrapper around CFRunLoop() to help crash server put all crashes happening
// while the loop is executed in the same bucket. Marked as `noinline` to
// prevent clang from optimising the function out in official builds.
void __attribute__((noinline)) ContextMenuNestedCFRunLoop() {
  CFRunLoopRun();
}

}  // namespace

@interface CRWContextMenuController () <CRWWebStateObserver,
                                        UIContextMenuInteractionDelegate>

// The context menu responsible for the interaction.
@property(nonatomic, strong) UIContextMenuInteraction* contextMenu;

// View used to do the highlight/dismiss animation.
@property(nonatomic, strong) UIImageView* screenshotView;

@property(nonatomic, strong) WKWebView* webView;

@property(nonatomic) base::WeakPtr<web::WebState> webState;

@property(nonatomic, strong) CRWContextMenuElementFetcher* elementFetcher;

- (UIContextMenuConfiguration*)
    contextMenuConfigurationWithParams:(web::ContextMenuParams)params
                              location:(CGPoint)location
                           interaction:(UIContextMenuInteraction*)interaction;

@end

@implementation CRWContextMenuController {
  // Whether params are already being fetched synchronously.
  BOOL _fetchingParams;
  // Whether the active synchronous param fetch was cancelled before completion.
  BOOL _fetchCancelled;
#if BUILDFLAG(IOS_USE_BE_DEFERRED_CONTEXT_MENU)
  // Deferred configuration currently awaiting element fetch completion, if any.
  UIContextMenuConfiguration* _pendingDeferredConfiguration;
#endif
  // Observes `webState` to dismiss the menu when the page it was built for
  // goes away.
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserver;
  std::unique_ptr<base::ScopedObservation<web::WebState, web::WebStateObserver>>
      _webStateObservation;
}

@synthesize screenshotView = _screenshotView;

- (instancetype)initWithWebView:(WKWebView*)webView
                       webState:(web::WebState*)webState
                  containerView:(UIView*)containerView {
  self = [super init];
  if (self) {
    _contextMenu = [[UIContextMenuInteraction alloc] initWithDelegate:self];

    _webView = webView;

    // Do not add the interaction to the WKWebView itself as this may interfer
    // with the JS touch event. see crbug/351696381.
    [containerView addInteraction:_contextMenu];

    _webState = webState ? webState->GetWeakPtr() : nullptr;
    if (webState) {
      _webStateObserver = std::make_unique<web::WebStateObserverBridge>(self);
      _webStateObservation = std::make_unique<
          base::ScopedObservation<web::WebState, web::WebStateObserver>>(
          _webStateObserver.get());
      _webStateObservation->Observe(webState);
    }

    _elementFetcher =
        [[CRWContextMenuElementFetcher alloc] initWithWebView:webView
                                                     webState:webState];
  }
  return self;
}

- (void)close {
  [self cancelAndDismissMenu];
  [self.elementFetcher close];
  _webStateObservation.reset();
  _webStateObserver.reset();
  self.webState = nullptr;
  self.webView = nil;
}

- (void)dealloc {
  DCHECK(!_webStateObservation);
  DCHECK(!_webStateObserver);
}

#pragma mark - Property

- (UIImageView*)screenshotView {
  if (!_screenshotView) {
    // If the views have a CGRectZero size, it is not taken into account.
    CGRect rectSizedOne = CGRectMake(0, 0, 1, 1);
    _screenshotView = [[UIImageView alloc] initWithFrame:rectSizedOne];
    _screenshotView.backgroundColor = UIColor.clearColor;
  }
  return _screenshotView;
}

- (void)setScreenshotView:(UIImageView*)screenshotView {
  if (_screenshotView.superview) {
    [_screenshotView removeFromSuperview];
  }
  _screenshotView = screenshotView;
}

#pragma mark - UIContextMenuInteractionDelegate

- (UIContextMenuConfiguration*)contextMenuInteraction:
                                   (UIContextMenuInteraction*)interaction
                       configurationForMenuAtLocation:(CGPoint)location {
  if (!self.webState || self.webState->IsCrashed()) {
    return nil;
  }

  CGPoint locationInWebView =
      [self.webView.scrollView convertPoint:location fromView:interaction.view];

  locationInWebView.x /= self.webView.scrollView.zoomScale;
  locationInWebView.y /= self.webView.scrollView.zoomScale;

#if BUILDFLAG(IOS_USE_BE_DEFERRED_CONTEXT_MENU)
  if (@available(iOS 17.4, *)) {
    if (base::FeatureList::IsEnabled(
            web::features::kEnableBEContextMenuConfiguration) &&
        self.webState->GetDelegate()) {
      UIContextMenuConfiguration* config =
          self.webState->GetDelegate()->GetCustomContextMenuConfiguration();
      if (config) {
        [self.elementFetcher cancelFetches];
        [self cancelPendingDeferredConfiguration];
        _pendingDeferredConfiguration = config;
        __weak __typeof(self) weakSelf = self;
        BOOL fetchStarted = [self.elementFetcher
            fetchDOMElementAtPoint:locationInWebView
                 completionHandler:^(const web::ContextMenuParams& params) {
                   [weakSelf completeDeferredConfiguration:config
                                                withParams:params
                                                  location:location
                                               interaction:interaction];
                 }];
        if (!fetchStarted) {
          _pendingDeferredConfiguration = nil;
          return nil;
        }
        return config;
      }
    }
  }
#endif

  std::optional<web::ContextMenuParams> optionalParams =
      [self fetchContextMenuParamsAtLocation:locationInWebView];

  if (!optionalParams.has_value()) {
    return nil;
  }
  web::ContextMenuParams params = optionalParams.value();

  return [self contextMenuConfigurationWithParams:params
                                         location:location
                                      interaction:interaction];
}

- (UITargetedPreview*)contextMenuInteraction:
                          (UIContextMenuInteraction*)interaction
    previewForHighlightingMenuWithConfiguration:
        (UIContextMenuConfiguration*)configuration {
  UIPreviewParameters* previewParameters = [[UIPreviewParameters alloc] init];
  previewParameters.backgroundColor = UIColor.clearColor;

  // If the preview view is not attached to the view hierarchy, fallback to nil
  // to prevent app crashing. See crbug.com/1351669.
  UITargetedPreview* targetPreview =
      self.screenshotView.window
          ? [[UITargetedPreview alloc] initWithView:self.screenshotView
                                         parameters:previewParameters]
          : nil;
  return targetPreview;
}

- (UITargetedPreview*)contextMenuInteraction:
                          (UIContextMenuInteraction*)interaction
    previewForDismissingMenuWithConfiguration:
        (UIContextMenuConfiguration*)configuration {
  UIPreviewParameters* previewParameters = [[UIPreviewParameters alloc] init];
  previewParameters.backgroundColor = UIColor.clearColor;

  // If the dismiss view is not attached to the view hierarchy, fallback to nil
  // to prevent app crashing. See crbug.com/1231888.
  UITargetedPreview* targetPreview =
      self.screenshotView.window
          ? [[UITargetedPreview alloc] initWithView:self.screenshotView
                                         parameters:previewParameters]
          : nil;
  self.screenshotView = nil;
  return targetPreview;
}

- (void)contextMenuInteraction:(UIContextMenuInteraction*)interaction
    willPerformPreviewActionForMenuWithConfiguration:
        (UIContextMenuConfiguration*)configuration
                                            animator:
                                                (id<UIContextMenuInteractionCommitAnimating>)
                                                    animator {
  if (self.webState && self.webState->GetDelegate()) {
    self.webState->GetDelegate()->ContextMenuWillCommitWithAnimator(
        self.webState.get(), animator);
  }
}

- (void)contextMenuInteraction:(UIContextMenuInteraction*)interaction
       willEndForConfiguration:(UIContextMenuConfiguration*)configuration
                      animator:(id<UIContextMenuInteractionAnimating>)animator {
#if BUILDFLAG(IOS_USE_BE_DEFERRED_CONTEXT_MENU)
  if (_pendingDeferredConfiguration == configuration) {
    _pendingDeferredConfiguration = nil;
    [self.elementFetcher cancelFetches];
  }
#endif
  __weak UIView* weakScreenshotView = self.screenshotView;
  [animator addCompletion:^{
    // Check if `self.screenshotView` has already been replaced and removed.
    if (self.screenshotView && self.screenshotView == weakScreenshotView) {
      [self.screenshotView removeFromSuperview];
    }
  }];
}

#pragma mark - CRWWebStateObserver

- (void)webStateWasHidden:(web::WebState*)webState {
  [self cancelAndDismissMenu];
}

- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigationContext {
  // Keep the menu open for uncommitted or same-document navigations since the
  // page it was built for is still active.
  if (!navigationContext->HasCommitted() ||
      navigationContext->IsSameDocument()) {
    return;
  }
  [self cancelAndDismissMenu];
}

- (void)renderProcessGoneForWebState:(web::WebState*)webState {
  [self cancelAndDismissMenu];
}

- (void)webStateDestroyed:(web::WebState*)webState {
  [self close];
}

#pragma mark - Private

// Cancels any in-flight element fetch or pending deferred configuration and
// dismisses any presented menu.
- (void)cancelAndDismissMenu {
  [self.elementFetcher cancelFetches];
#if BUILDFLAG(IOS_USE_BE_DEFERRED_CONTEXT_MENU)
  [self cancelPendingDeferredConfiguration];
#endif
  if (_fetchingParams) {
    _fetchCancelled = YES;
  }
  [self.contextMenu dismissMenu];
}

#if BUILDFLAG(IOS_USE_BE_DEFERRED_CONTEXT_MENU)
// Aborts any pending deferred configuration by fulfilling it with nil.
- (void)cancelPendingDeferredConfiguration {
  UIContextMenuConfiguration* pendingConfig = _pendingDeferredConfiguration;
  if (!pendingConfig) {
    return;
  }
  _pendingDeferredConfiguration = nil;
  web::WebStateDelegate* delegate =
      self.webState ? self.webState->GetDelegate() : nullptr;
  if (delegate) {
    delegate->ContextMenuConfigurationLoaded(pendingConfig, nil);
  }
}

// Completes a deferred context menu configuration with the fetched `params`,
// unless it was already cancelled or superseded.
- (void)completeDeferredConfiguration:(UIContextMenuConfiguration*)config
                           withParams:(const web::ContextMenuParams&)params
                             location:(CGPoint)location
                          interaction:(UIContextMenuInteraction*)interaction {
  if (_pendingDeferredConfiguration != config) {
    return;
  }
  _pendingDeferredConfiguration = nil;

  if (!self.webState || !self.webState->GetDelegate()) {
    return;
  }

  UIContextMenuConfiguration* innerConfig =
      [self contextMenuConfigurationWithParams:params
                                      location:location
                                   interaction:interaction];

  web::WebStateDelegate* delegate =
      self.webState ? self.webState->GetDelegate() : nullptr;
  if (!delegate) {
    return;
  }

  delegate->ContextMenuConfigurationLoaded(config, innerConfig);
}
#endif

- (UIContextMenuConfiguration*)
    contextMenuConfigurationWithParams:(web::ContextMenuParams)params
                              location:(CGPoint)location
                           interaction:(UIContextMenuInteraction*)interaction {
  self.screenshotView.center = location;

  // Adding the screenshotView here so they can be used in the
  // delegate's methods. Will be removed if no menu is presented.
  [interaction.view addSubview:self.screenshotView];

  params.location = [self.webView convertPoint:location
                                      fromView:interaction.view];

  __block UIContextMenuConfiguration* configuration = nil;
  if (self.webState && self.webState->GetDelegate()) {
    self.webState->GetDelegate()->ContextMenuConfiguration(
        self.webState.get(), params, ^(UIContextMenuConfiguration* conf) {
          configuration = conf;
        });
  }

  if (configuration) {
    // User long pressed on a link or an image. Cancelling all touches will
    // intentionally suppress system context menu UI. See crbug.com/1250352.
    [self cancelAllTouches];
  } else {
    [self.screenshotView removeFromSuperview];
  }

  return configuration;
}

// Prevents the web view gesture recognizer to get the touch events.
- (void)cancelAllTouches {
  // All user gestures are handled by a subview of web view scroll view
  // (WKContentView).
  for (UIView* subview in self.webView.scrollView.subviews) {
    for (UIGestureRecognizer* recognizer in subview.gestureRecognizers) {
      if (recognizer.enabled) {
        recognizer.enabled = NO;
        recognizer.enabled = YES;
      }
    }
  }
}

// Resets state tracking an active synchronous element fetch.
- (void)resetFetchingParamsState {
  _fetchingParams = NO;
  _fetchCancelled = NO;
}

// Returns YES if an active synchronous element fetch has not been cancelled
// and its `WebState` is still alive.
- (BOOL)isSyncFetchValid {
  return !_fetchCancelled && self.webState;
}

// Fetches the context menu params for the element at `locationInWebView`. The
// returned params can be empty.
- (std::optional<web::ContextMenuParams>)fetchContextMenuParamsAtLocation:
    (CGPoint)locationInWebView {
  if (_fetchingParams) {
    // Fetching params is done synchronously and spins the runloop, so it is
    // possible that a second context menu is triggered.
    // Add a guard to avoid this.
    return std::nullopt;
  }
  _fetchingParams = YES;
  _fetchCancelled = NO;
  __weak __typeof(self) weakSelf = self;
  base::ScopedClosureRunner resetFetchingState(base::BindOnce(^{
    [weakSelf resetFetchingParamsState];
  }));

  // While traditionally using dispatch_async would be used here, we have to
  // instead use CFRunLoop because dispatch_async blocks the thread. As this
  // function is called by iOS when it detects the user's force touch, it is on
  // the main thread and we cannot block that. CFRunLoop instead just loops on
  // the main thread until the completion block is fired.
  __block BOOL javascriptEvaluationComplete = NO;
  __block BOOL isRunLoopNested = NO;
  __block BOOL isRunLoopComplete = NO;

  __block std::optional<web::ContextMenuParams> resultParams;

  BOOL fetchStarted = [self.elementFetcher
      fetchDOMElementAtPoint:locationInWebView
           completionHandler:^(const web::ContextMenuParams& params) {
             javascriptEvaluationComplete = YES;
             resultParams = params;
             if (isRunLoopNested) {
               CFRunLoopStop(CFRunLoopGetCurrent());
             }
           }];
  if (!fetchStarted) {
    return std::nullopt;
  }

  // Make sure to timeout in case the JavaScript doesn't return in a timely
  // manner. While this is executing, the scrolling on the page is frozen.
  // Interacting with the page will force this method to return even before any
  // of this code is called.
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW,
                               (int64_t)(kJavaScriptTimeout * NSEC_PER_SEC)),
                 dispatch_get_main_queue(), ^{
                   if (!isRunLoopComplete) {
                     // JavaScript didn't complete. Cancel the JavaScript and
                     // return.
                     CFRunLoopStop(CFRunLoopGetCurrent());
                     __typeof(self) strongSelf = weakSelf;
                     [strongSelf.elementFetcher cancelFetches];
                   }
                 });

  // CFRunLoopRun isn't necessary if javascript evaluation is completed or
  // cancelled by the time we reach this line.
  if (!javascriptEvaluationComplete && [weakSelf isSyncFetchValid]) {
    isRunLoopNested = YES;
    ContextMenuNestedCFRunLoop();
    isRunLoopNested = NO;
  }

  isRunLoopComplete = YES;

  if (![weakSelf isSyncFetchValid]) {
    return std::nullopt;
  }

  return resultParams;
}

@end
