// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_web_view_proxy_observer.h"

#import "base/check.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_content_adjustment_util.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_model.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/legacy_fullscreen_mediator.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ios/web/common/features.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"

@interface FullscreenWebViewProxyObserver () <CRWWebViewScrollViewProxyObserver>
// The model and mediator passed on initialization.
@property(nonatomic, readonly) FullscreenModel* model;
@property(nonatomic, readonly) LegacyFullscreenMediator* mediator;
@end

@implementation FullscreenWebViewProxyObserver
@synthesize proxy = _proxy;
@synthesize model = _model;
@synthesize mediator = _mediator;

- (instancetype)initWithModel:(FullscreenModel*)model
                     mediator:(LegacyFullscreenMediator*)mediator {
  if ((self = [super init])) {
    _model = model;
    DCHECK(_model);
    _mediator = mediator;
    DCHECK(_mediator);
  }
  return self;
}

- (void)dealloc {
  [_proxy.scrollViewProxy removeObserver:self];
  _model = nullptr;
  _mediator = nullptr;
}

#pragma mark - Accessors

- (void)setProxy:(id<CRWWebViewProxy>)proxy {
  if (_proxy == proxy) {
    return;
  }
  [_proxy.scrollViewProxy removeObserver:self];
  _proxy = proxy;
  [_proxy.scrollViewProxy addObserver:self];
}

#pragma mark - CRWWebViewScrollViewProxyObserver

- (BOOL)webViewScrollViewShouldScrollToTop:
    (CRWWebViewScrollViewProxy*)webViewScrollViewProxy {
  // Exit fullscreen when the status bar is tapped, but don't allow the scroll-
  // to-top animation to occur if the toolbars are fully collapsed.
  BOOL scrollToTop = !AreCGFloatsEqual(self.model->progress(), 0.0);
  self.mediator->ExitFullscreen(
      FullscreenModeTransitionTrigger::kUserTappedStatusBar);
  return scrollToTop;
}

- (void)webViewScrollViewDidScroll:
    (CRWWebViewScrollViewProxy*)webViewScrollViewProxy {
  if (!web::features::ShouldUseBroadcasterForSmoothScrolling()) {
    // When the broadcaster is disabled, the model's top inset must be manually
    // updated to ensure that it correctly identifies the top of the page when
    // calculating overscroll and scroll boundaries.
    self.model->SetTopContentInset(webViewScrollViewProxy.contentInset.top);
    self.model->SetContentHeight(webViewScrollViewProxy.contentSize.height);
    self.model->SetScrollViewHeight(webViewScrollViewProxy.frame.size.height);
    BOOL wasDecelerating = webViewScrollViewProxy.isDecelerating;
    self.model->SetYContentOffset(webViewScrollViewProxy.contentOffset.y);
    // Programmatically updating `contentOffset` in `FullscreenWebViewResizer`
    // while `UIScrollView` is decelerating cancels deceleration in UIKit
    // without invoking `-scrollViewDidEndDecelerating:`. End the scroll state
    // in the model so the toolbar snap animation can complete.
    if (wasDecelerating && !webViewScrollViewProxy.isDecelerating &&
        !webViewScrollViewProxy.isDragging) {
      self.model->SetScrollViewIsScrolling(false);
    }
  }
}

- (void)webViewScrollViewWillBeginDragging:
    (CRWWebViewScrollViewProxy*)webViewScrollViewProxy {
  if (!web::features::ShouldUseBroadcasterForSmoothScrolling()) {
    // Manually relay dimensions on drag start to ensure the model has
    // up-to-date state before processing the scroll.
    self.model->SetTopContentInset(webViewScrollViewProxy.contentInset.top);
    self.model->SetContentHeight(webViewScrollViewProxy.contentSize.height);
    self.model->SetScrollViewHeight(webViewScrollViewProxy.frame.size.height);
    self.model->SetYContentOffset(webViewScrollViewProxy.contentOffset.y);
    self.model->SetScrollViewIsScrolling(true);
    self.model->SetScrollViewIsDragging(true);
  }
}

- (void)webViewScrollViewWillEndDragging:
            (CRWWebViewScrollViewProxy*)webViewScrollViewProxy
                            withVelocity:(CGPoint)velocity
                     targetContentOffset:(inout CGPoint*)targetContentOffset {
  if (!web::features::ShouldUseBroadcasterForSmoothScrolling()) {
    self.model->SetScrollViewIsDragging(false);
  }
}

- (void)webViewScrollViewDidEndDragging:
            (CRWWebViewScrollViewProxy*)webViewScrollViewProxy
                         willDecelerate:(BOOL)decelerate {
  if (!web::features::ShouldUseBroadcasterForSmoothScrolling()) {
    self.model->SetScrollViewIsDragging(false);
    if (!decelerate) {
      self.model->SetScrollViewIsScrolling(false);
    }
  }
}

- (void)webViewScrollViewDidEndDecelerating:
    (CRWWebViewScrollViewProxy*)webViewScrollViewProxy {
  if (!web::features::ShouldUseBroadcasterForSmoothScrolling()) {
    self.model->SetScrollViewIsScrolling(false);
  }
}

- (void)webViewScrollViewWillBeginZooming:
    (CRWWebViewScrollViewProxy*)webViewScrollViewProxy {
  if (!web::features::ShouldUseBroadcasterForSmoothScrolling()) {
    self.model->SetScrollViewIsZooming(true);
  }
}

- (void)webViewScrollViewDidEndZooming:
            (CRWWebViewScrollViewProxy*)webViewScrollViewProxy
                               atScale:(CGFloat)scale {
  if (!web::features::ShouldUseBroadcasterForSmoothScrolling()) {
    self.model->SetScrollViewIsZooming(false);
  }
}

@end
