// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/profile/deferred_first_run_profile_agent.h"

#import "base/check.h"
#import "base/values.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"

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

// Registers or deregisters the DeferredFirstRun promo based on whether any
// deferred screens remain in Local State.
- (void)updatePromoRegistrationState {
  PrefService* localState = GetApplicationContext()->GetLocalState();
  CHECK(localState);
  if (localState->GetList(prefs::kFirstRunDeferredScreens).empty()) {
    PromosManagerFactory::GetForProfile(self.profileState.profile)
        ->DeregisterPromo(promos_manager::Promo::DeferredFirstRun);
    [self.profileState removeAgent:self];
  } else {
    PromosManagerFactory::GetForProfile(self.profileState.profile)
        ->RegisterPromoForSingleDisplay(
            promos_manager::Promo::DeferredFirstRun);
  }
}
@end
