// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/app_bar/coordinator/app_bar_container_mediator.h"

#import <memory>

#import "base/memory/raw_ptr.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer_bridge.h"

@implementation AppBarContainerMediator {
  raw_ptr<FullscreenBrowserAgent> _regularFullscreenBrowserAgent;
  std::unique_ptr<FullscreenBrowserAgentObserverBridge>
      _regularFullscreenObserver;
  raw_ptr<FullscreenBrowserAgent> _incognitoFullscreenBrowserAgent;
  std::unique_ptr<FullscreenBrowserAgentObserverBridge>
      _incognitoFullscreenObserver;
}

- (instancetype)initWithRegularFullscreenBrowserAgent:
                    (FullscreenBrowserAgent*)regularFullscreenBrowserAgent
                      incognitoFullscreenBrowserAgent:
                          (FullscreenBrowserAgent*)
                              incognitoFullscreenBrowserAgent {
  self = [super init];
  if (self) {
    _regularFullscreenBrowserAgent = regularFullscreenBrowserAgent;
    _incognitoFullscreenBrowserAgent = incognitoFullscreenBrowserAgent;
  }
  return self;
}

- (void)setConsumer:(id<FullscreenBrowserAgentObserving>)consumer {
  if (consumer == _consumer) {
    return;
  }
  _regularFullscreenObserver.reset();
  _incognitoFullscreenObserver.reset();
  _consumer = consumer;
  if (!_consumer) {
    return;
  }
  _regularFullscreenObserver =
      std::make_unique<FullscreenBrowserAgentObserverBridge>(
          _consumer, _regularFullscreenBrowserAgent);
  if (_incognitoFullscreenBrowserAgent) {
    _incognitoFullscreenObserver =
        std::make_unique<FullscreenBrowserAgentObserverBridge>(
            _consumer, _incognitoFullscreenBrowserAgent);
  }
}

- (void)disconnect {
  self.consumer = nil;
  _regularFullscreenObserver.reset();
  _incognitoFullscreenObserver.reset();
  _regularFullscreenBrowserAgent = nullptr;
  _incognitoFullscreenBrowserAgent = nullptr;
}

- (void)setIncognitoFullscreenBrowserAgent:
    (FullscreenBrowserAgent*)fullscreenBrowserAgent {
  _incognitoFullscreenObserver.reset();
  _incognitoFullscreenBrowserAgent = fullscreenBrowserAgent;
  if (_incognitoFullscreenBrowserAgent && _consumer) {
    _incognitoFullscreenObserver =
        std::make_unique<FullscreenBrowserAgentObserverBridge>(
            _consumer, _incognitoFullscreenBrowserAgent);
  }
}

@end
