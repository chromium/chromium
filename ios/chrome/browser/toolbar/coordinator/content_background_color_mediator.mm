// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/coordinator/content_background_color_mediator.h"

#import <memory>

#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "base/scoped_observation.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/shared/model/web_state_list/active_web_state_observation_forwarder.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/toolbar/ui/content_background_color_consumer.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer_bridge.h"

@interface ContentBackgroundColorMediator () <CRWWebStateObserver,
                                              WebStateListObserving>
@end

@implementation ContentBackgroundColorMediator {
  // The observed WebStateList; non-null until `-disconnect`.
  raw_ptr<WebStateList> _webStateList;
  // Bridges WebStateListObserver events while active.
  std::unique_ptr<WebStateListObserverBridge> _webStateListObserver;
  // Manages observation of `_webStateList` via `_webStateListObserver` while
  // active. Declared after `_webStateListObserver` so it is destroyed first.
  std::unique_ptr<base::ScopedObservation<WebStateList, WebStateListObserver>>
      _webStateListObservation;
  // Bridges WebStateObserver events for the active WebState while active.
  std::unique_ptr<web::WebStateObserverBridge> _activeWebStateObserver;
  // Forwards observation to whichever WebState is currently active. Declared
  // after `_activeWebStateObserver` so it is destroyed first.
  std::unique_ptr<ActiveWebStateObservationForwarder>
      _activeWebStateObservationForwarder;
}

- (instancetype)initWithWebStateList:(WebStateList*)webStateList {
  self = [super init];
  if (self) {
    CHECK(webStateList);
    _webStateList = webStateList;
  }
  return self;
}

#pragma mark - Properties

- (void)setConsumer:(id<ContentBackgroundColorConsumer>)consumer {
  if (_consumer == consumer) {
    return;
  }
  _consumer = consumer;
  [self updateConsumer];
}

- (void)setActive:(BOOL)active {
  if (_active == active || !_webStateList) {
    return;
  }
  _active = active;
  if (!active) {
    // Reset in reverse creation order so observations detach before their
    // observer bridges are destroyed.
    _activeWebStateObservationForwarder.reset();
    _activeWebStateObserver.reset();
    _webStateListObservation.reset();
    _webStateListObserver.reset();
    return;
  }
  _webStateListObserver = std::make_unique<WebStateListObserverBridge>(self);
  _webStateListObservation = std::make_unique<
      base::ScopedObservation<WebStateList, WebStateListObserver>>(
      _webStateListObserver.get());
  _webStateListObservation->Observe(_webStateList);
  _activeWebStateObserver = std::make_unique<web::WebStateObserverBridge>(self);
  _activeWebStateObservationForwarder =
      std::make_unique<ActiveWebStateObservationForwarder>(
          _webStateList, _activeWebStateObserver.get());
  [self updateConsumer];
}

- (void)setNTPBackgroundColor:(UIColor*)NTPBackgroundColor {
  if (_NTPBackgroundColor == NTPBackgroundColor ||
      [_NTPBackgroundColor isEqual:NTPBackgroundColor]) {
    return;
  }
  _NTPBackgroundColor = NTPBackgroundColor;
  [self updateConsumer];
}

#pragma mark - Public

- (void)disconnect {
  // Must precede clearing `_webStateList`, since `-setActive:` returns early
  // when `_webStateList` is null and would otherwise leave observers attached.
  self.active = NO;
  _webStateList = nullptr;
}

#pragma mark - CRWWebStateObserver

- (void)webState:(web::WebState*)webState
    didStartNavigation:(web::NavigationContext*)navigationContext {
  // The visible URL, and with it whether the NTP shows, changes here.
  [self updateConsumer];
}

- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigationContext {
  [self updateConsumer];
}

- (void)webState:(web::WebState*)webState didLoadPageWithSuccess:(BOOL)success {
  // When navigating to the NTP (e.g. back from a web page), the NTP tab helper
  // only marks the NTP visible once its page loads, after the navigation
  // finishes. The tab helper observes the WebState from its creation, before
  // this mediator, so it's up to date here.
  [self updateConsumer];
}

- (void)webStateDidChangeUnderPageBackgroundColor:(web::WebState*)webState {
  [self updateConsumer];
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  if (status.active_web_state_change()) {
    [self updateConsumer];
  }
}

#pragma mark - Private

// Returns the background color of the content of the active WebState.
- (UIColor*)contentBackgroundColor {
  web::WebState* webState = _webStateList->GetActiveWebState();
  UIColor* color = nil;
  if (webState) {
    color = IsVisibleURLNewTabPage(webState)
                ? self.NTPBackgroundColor
                : webState->GetUnderPageBackgroundColor();
  }
  return color ?: [UIColor colorNamed:kBackgroundColor];
}

// Pushes the content's background color to the consumer while active.
- (void)updateConsumer {
  id<ContentBackgroundColorConsumer> consumer = self.consumer;
  if (!self.active || !consumer) {
    return;
  }
  [consumer setContentBackgroundColor:[self contentBackgroundColor]];
}

@end
