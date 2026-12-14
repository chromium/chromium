// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/whats_new/coordinator/promo/whats_new_scene_agent.h"

#import "base/memory/raw_ptr.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/whats_new/coordinator/whats_new_util.h"

@implementation WhatsNewSceneAgent {
  raw_ptr<PromosManager> _promosManager;
}

- (instancetype)initWithPromosManager:(PromosManager*)promosManager {
  self = [super init];
  if (self) {
    _promosManager = promosManager;
  }
  return self;
}

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  switch (level) {
    case SceneActivationLevelForegroundActive: {
      DCHECK(_promosManager);
      _promosManager->RegisterPromoForContinuousDisplay(
          promos_manager::Promo::WhatsNew);
      break;
    }
    case SceneActivationLevelUnattached:
    case SceneActivationLevelDisconnected:
      break;
    case SceneActivationLevelBackground: {
      id<WhatsNewCommands> handler =
          HandlerForProtocol(sceneState.browserProviderInterface.mainBrowser
                                 ->GetCommandDispatcher(),
                             WhatsNewCommands);
      DCHECK(handler);
      [handler dismissWhatsNew];
      break;
    }
    case SceneActivationLevelForegroundInactive: {
      break;
    }
  }
}

- (void)sceneStateDidDisableUI:(SceneState*)sceneState {
  [self.sceneState removeObserver:self];
  _promosManager = nullptr;
}

@end
