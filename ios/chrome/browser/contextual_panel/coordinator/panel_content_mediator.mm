// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/contextual_panel/coordinator/panel_content_mediator.h"

#import <memory>

#import "base/memory/raw_ptr.h"
#import "ios/chrome/browser/contextual_panel/ui/panel_content_consumer.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer_bridge.h"

@interface PanelContentMediator () <FullscreenBrowserAgentObserving>

@end

@implementation PanelContentMediator {
  raw_ptr<FullscreenBrowserAgent> _fullscreenBrowserAgent;
  std::unique_ptr<FullscreenBrowserAgentObserverBridge>
      _fullscreenBrowserAgentObserverBridge;
}

- (instancetype)initWithFullscreenBrowserAgent:
    (FullscreenBrowserAgent*)fullscreenBrowserAgent {
  self = [super init];
  if (self) {
    _fullscreenBrowserAgent = fullscreenBrowserAgent;
    _fullscreenBrowserAgentObserverBridge =
        std::make_unique<FullscreenBrowserAgentObserverBridge>(
            self, _fullscreenBrowserAgent);
  }
  return self;
}

- (void)disconnect {
  _fullscreenBrowserAgentObserverBridge.reset();
  _fullscreenBrowserAgent = nullptr;
}

- (void)dealloc {
  [self disconnect];
}

- (void)setConsumer:(id<PanelContentConsumer>)consumer {
  _consumer = consumer;
  [self.consumer
      updateBottomToolbarHeight:_fullscreenBrowserAgent->max_insets().bottom];
}

#pragma mark - FullscreenBrowserAgentObserving

- (void)fullscreenDidUpdateObscuredInsetRange:(FullscreenBrowserAgent*)agent {
  [self.consumer updateBottomToolbarHeight:agent->max_insets().bottom];
}

@end
