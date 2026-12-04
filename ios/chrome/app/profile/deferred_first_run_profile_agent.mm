// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/profile/deferred_first_run_profile_agent.h"

#import "base/check.h"
#import "base/check_deref.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/first_run/model/deferred_first_run_util.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"

@implementation DeferredFirstRunProfileAgent

#pragma mark - ProfileStateObserver

- (void)profileState:(ProfileState*)profileState
    didTransitionToInitStage:(ProfileInitStage)nextInitStage
               fromInitStage:(ProfileInitStage)fromInitStage {
  if (nextInitStage == ProfileInitStage::kFinal) {
    [self updatePromoRegistrationState];
  }
}

- (void)profileState:(ProfileState*)profileState
    sceneDidBecomeActive:(SceneState*)sceneState {
  if (profileState.initStage == ProfileInitStage::kFinal) {
    [self updatePromoRegistrationState];
  }
}

#pragma mark - Private

// Removes the deferred screens that are no longer eligible, then registers the
// `DeferredFirstRun` promo if any remain in Local State. Otherwise, deregisters
// the promo and removes this agent, since there is nothing left to show.
- (void)updatePromoRegistrationState {
  PrefService* localState = GetApplicationContext()->GetLocalState();
  CHECK(localState);
  ProfileIOS* profile = self.profileState.profile;
  RemoveIneligibleDeferredFirstRunScreens(
      *localState, CHECK_DEREF(profile->GetPrefs()),
      CHECK_DEREF(SyncServiceFactory::GetForProfile(profile)),
      CHECK_DEREF(AuthenticationServiceFactory::GetForProfile(profile)),
      CHECK_DEREF(feature_engagement::TrackerFactory::GetForProfile(profile)));
  PromosManager* promosManager = PromosManagerFactory::GetForProfile(profile);
  if (HasDeferredFirstRunScreens(localState)) {
    promosManager->RegisterPromoForSingleDisplay(
        promos_manager::Promo::DeferredFirstRun);
  } else {
    promosManager->DeregisterPromo(promos_manager::Promo::DeferredFirstRun);
    [self.profileState removeAgent:self];
  }
}
@end
