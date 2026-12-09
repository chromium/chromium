// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/backend_promo/model/backend_promo_profile_agent.h"

#import "base/functional/bind.h"
#import "components/prefs/pref_change_registrar.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/backend_promo/model/backend_promo_service.h"
#import "ios/chrome/browser/backend_promo/model/backend_promo_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios_util.h"

@implementation BackendPromoProfileAgent {
  // Observes the personal profile name in local state, to stop the service
  // once its profile is no longer the personal profile.
  PrefChangeRegistrar _localStateRegistrar;
}

- (void)notifyServiceIfForegroundActive {
  if (self.profileState.initStage < ProfileInitStage::kFinal) {
    return;
  }
  BackendPromoService* service =
      BackendPromoServiceFactory::GetForProfileIfExists(
          self.profileState.profile);
  if (service) {
    service->NotifyBackendAppForegroundActive();
  }
}

// Starts observing the personal profile name in local state. The personal
// profile can become a managed profile while the app runs (see
// `MakePersonalProfileManagedWithGaiaID()`), after its service was started.
- (void)startObservingPersonalProfileName {
  _localStateRegistrar.Init(GetApplicationContext()->GetLocalState());
  __weak __typeof(self) weakSelf = self;
  _localStateRegistrar.Add(prefs::kPersonalProfileName,
                           base::BindRepeating(
                               [](BackendPromoProfileAgent* agent) {
                                 [agent personalProfileNameDidChange];
                               },
                               weakSelf));
}

// Stops the service if the profile is no longer the personal profile.
- (void)personalProfileNameDidChange {
  ProfileIOS* profile = self.profileState.profile;
  if (profile && IsPersonalProfile(profile)) {
    return;
  }
  _localStateRegistrar.RemoveAll();
  if (BackendPromoService* service =
          BackendPromoServiceFactory::GetForProfileIfExists(profile)) {
    service->Stop();
  }
}

#pragma mark - ProfileStateAgent

- (void)setProfileState:(ProfileState*)profileState {
  [super setProfileState:profileState];
  if (!profileState) {
    // The agent was removed from its profile state.
    _localStateRegistrar.RemoveAll();
  }
}

#pragma mark - ProfileStateObserver

- (void)profileState:(ProfileState*)profileState
    didTransitionToInitStage:(ProfileInitStage)nextInitStage
               fromInitStage:(ProfileInitStage)fromInitStage {
  if (nextInitStage != ProfileInitStage::kFinal) {
    return;
  }

  // Start the service early, even if not foreground active yet.
  // Backend promos are only shown in the personal profile, since enterprise
  // policies of managed profiles may restrict promos.
  ProfileIOS* profile = self.profileState.profile;
  if (profile && IsPersonalProfile(profile)) {
    BackendPromoService* service =
        BackendPromoServiceFactory::GetForProfile(profile);
    if (service) {
      service->Start();
      [self startObservingPersonalProfileName];
    }
  }

  if (profileState.foregroundActiveScene) {
    [self notifyServiceIfForegroundActive];
  }
}

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  if (level == SceneActivationLevelForegroundActive) {
    [self notifyServiceIfForegroundActive];
  }
}

@end
