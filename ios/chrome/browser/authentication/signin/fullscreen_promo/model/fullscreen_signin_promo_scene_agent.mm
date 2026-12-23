// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/signin/fullscreen_promo/model/fullscreen_signin_promo_scene_agent.h"

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/notreached.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/objc/identity_manager_observer_bridge.h"
#import "components/sync/service/sync_service.h"
#import "components/version_info/version_info.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/profile/profile_state_observer.h"
#import "ios/chrome/browser/authentication/history_sync/model/history_sync_utils.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_utils.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"

@interface FullscreenSigninPromoSceneAgent () <IdentityManagerObserving,
                                               ProfileStateObserver>
@end

@implementation FullscreenSigninPromoSceneAgent {
  // The PromosManager used by the scene agent to manage promo display.
  raw_ptr<PromosManager> _promosManager;

  // The AuthenticationService used by the mediator to monitor sign-in status.
  raw_ptr<AuthenticationService> _authService;

  // Bridge to observe changes in the identity manager.
  std::unique_ptr<signin::IdentityManagerObserverBridge>
      _identityManagerObserver;

  // The SyncService used to check if the history sync can be skipped.
  raw_ptr<syncer::SyncService> _syncService;

  // The PrefService used to check if the history sync can be skipped.
  raw_ptr<PrefService> _prefService;

  // The Feature Engagement Tracker waited on before reading promo trigger
  // counts.
  raw_ptr<feature_engagement::Tracker> _tracker;
}

- (instancetype)initWithPromosManager:(PromosManager*)promosManager
                          authService:(AuthenticationService*)authService
                      identityManager:(signin::IdentityManager*)identityManager
                          syncService:(syncer::SyncService*)syncService
                          prefService:(PrefService*)prefService
                              tracker:(feature_engagement::Tracker*)tracker {
  self = [super init];
  if (self) {
    CHECK(tracker);
    _promosManager = promosManager;
    _authService = authService;
    _identityManagerObserver =
        std::make_unique<signin::IdentityManagerObserverBridge>(identityManager,
                                                                self);
    _syncService = syncService;
    _prefService = prefService;
    _tracker = tracker;
  }
  return self;
}

#pragma mark - ObservingSceneAgent

- (void)setSceneState:(SceneState*)sceneState {
  [super setSceneState:sceneState];

  [self.sceneState.profileState addObserver:self];
}

#pragma mark - ProfileStateObserver

- (void)profileState:(ProfileState*)profileState
    didTransitionToInitStage:(ProfileInitStage)nextInitStage
               fromInitStage:(ProfileInitStage)fromInitStage {
  [self handlePromoRegistration];
}

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  [self handlePromoRegistration];
}

- (void)sceneStateDidDisableUI:(SceneState*)sceneState {
  _identityManagerObserver.reset();
  _identityManagerObserver = nullptr;
  _promosManager = nullptr;
  _authService = nullptr;
  _syncService = nullptr;
  _prefService = nullptr;
  _tracker = nullptr;
  [self.sceneState.profileState removeObserver:self];
  [self.sceneState removeObserver:self];
}

#pragma mark - Private

// Waits for the Feature Engagement Tracker to initialize, then registers or
// deregisters the sign-in fullscreen promo if profile initialization is over
// and the scene is in the foreground.
- (void)handlePromoRegistration {
  SceneState* sceneState = self.sceneState;
  if (sceneState.profileState.initStage < ProfileInitStage::kFinal ||
      sceneState.activationLevel < SceneActivationLevelForegroundActive) {
    return;
  }

  // `ShouldPresentUserSigninUpgrade()` reads FET trigger counts, which require
  // an initialized tracker.
  __weak __typeof(self) weakSelf = self;
  _tracker->AddOnInitializedCallback(base::BindOnce(^(bool initialized) {
    [weakSelf didInitializeFeatureEngagementTracker:initialized];
  }));
}

// Registers or deregisters the sign-in fullscreen promo once the Feature
// Engagement Tracker finishes initializing.
- (void)didInitializeFeatureEngagementTracker:(BOOL)initialized {
  // `_promosManager` is cleared if the scene UI was torn down while waiting.
  if (!_promosManager) {
    return;
  }

  if (!initialized) {
    _promosManager->DeregisterPromo(promos_manager::Promo::FullscreenSignin);
    return;
  }

  SceneState* sceneState = self.sceneState;
  ProfileState* profileState = sceneState.profileState;
  if (profileState.initStage < ProfileInitStage::kFinal ||
      sceneState.activationLevel < SceneActivationLevelForegroundActive) {
    return;
  }

  if (!profileState.currentUIBlocker &&
      signin::ShouldPresentUserSigninUpgrade(
          sceneState.browserProviderInterface.mainBrowser->GetProfile(),
          version_info::GetVersion())) {
    _promosManager->RegisterPromoForSingleDisplay(
        promos_manager::Promo::FullscreenSignin);
    return;
  }

  _promosManager->DeregisterPromo(promos_manager::Promo::FullscreenSignin);
}

#pragma mark - IdentityManagerObserving

- (void)primaryAccountDidChange:
    (const signin::PrimaryAccountChangeEvent&)event {
  if (_authService->HasPrimaryIdentity()) {
    history_sync::HistorySyncSkipReason skipReason =
        history_sync::GetSkipReason(_syncService, _authService, _prefService,
                                    /*isOptional=*/YES);
    if (skipReason != history_sync::HistorySyncSkipReason::kNone) {
      // Deregister the promo if the user signed in and the history sync can be
      // skipped.
      _promosManager->DeregisterPromo(promos_manager::Promo::FullscreenSignin);
    }
  }
}

- (void)identityManagerDidShutdown:(signin::IdentityManager*)identityManager {
  NOTREACHED();
}

@end
