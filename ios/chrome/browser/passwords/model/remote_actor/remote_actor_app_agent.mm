// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_app_agent.h"

#import <memory>
#import <utility>
#import <vector>

#import "base/auto_reset.h"
#import "base/check.h"
#import "base/containers/flat_map.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/scoped_observation.h"
#import "base/strings/sys_string_conversions.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/policy/core/common/policy_service.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/gaia_id_hash.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/primary_account_change_event.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/app/application_delegate/app_init_stage.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/application_delegate/startup_information.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_policy_util.h"
#import "ios/chrome/browser/policy/model/profile_policy_connector.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_manager_observer_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/common/app_group/app_group_constants.h"

namespace {

// Updates the shared common App Group NSUserDefaults with the sorted
// Base64-encoded SHA-256 hashes of all signed-in, policy-eligible profiles in
// `profiles`, or an empty array if none are eligible.
void UpdateActiveGaiaIDHashes(const std::vector<ProfileIOS*>& profiles) {
  NSMutableSet<NSString*>* active_hashes = [NSMutableSet set];
  for (ProfileIOS* profile : profiles) {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    GaiaId gaia_id =
        identity_manager
            ? identity_manager
                  ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
                  .gaia
            : GaiaId();
    if (gaia_id.empty() ||
        !IsRemoteActorCredentialSharingAllowedByPolicy(profile)) {
      continue;
    }
    NSString* hash = base::SysUTF8ToNSString(
        signin::GaiaIdHash::FromGaiaId(gaia_id).ToBase64());
    [active_hashes addObject:hash];
  }

  NSUserDefaults* shared_defaults = app_group::GetCommonGroupUserDefaults();
  // Sort the hashes for a canonical order so `isEqualToArray:` skips redundant
  // writes without depending on profile pointer addresses or names.
  NSArray<NSString*>* updated_hashes =
      [active_hashes.allObjects sortedArrayUsingSelector:@selector(compare:)];
  NSArray<NSString*>* existing_hashes = [shared_defaults
      stringArrayForKey:app_group::kChromeActiveGaiaIDHashesPreference];
  if ([existing_hashes isEqualToArray:updated_hashes]) {
    return;
  }
  [shared_defaults setObject:updated_hashes
                      forKey:app_group::kChromeActiveGaiaIDHashesPreference];
}

// Observes primary account, extended account info, policy prefs, and policy
// provider updates for a single loaded `ProfileIOS`.
class ProfileObserver : public signin::IdentityManager::Observer,
                        public policy::PolicyService::ProviderUpdateObserver {
 public:
  ProfileObserver(ProfileIOS* profile, base::RepeatingClosure on_change)
      : on_change_(std::move(on_change)) {
    CHECK(profile);
    CHECK(on_change_);

    pref_change_registrar_.Init(profile->GetPrefs());
    pref_change_registrar_.Add(prefs::kGeminiSparkSettings, on_change_);
    pref_change_registrar_.Add(prefs::kGeminiEnabledByPolicy, on_change_);
    pref_change_registrar_.Add(prefs::kGeminiActOnWebSettings, on_change_);
    pref_change_registrar_.Add(policy::policy_prefs::kIncognitoModeAvailability,
                               on_change_);

    if (signin::IdentityManager* identity_manager =
            IdentityManagerFactory::GetForProfile(profile)) {
      identity_manager_observation_.Observe(identity_manager);
    }

    if (ProfilePolicyConnector* connector = profile->GetPolicyConnector()) {
      policy_service_observation_.Observe(connector->GetPolicyService());
    }
  }

  ProfileObserver(const ProfileObserver&) = delete;
  ProfileObserver& operator=(const ProfileObserver&) = delete;
  ~ProfileObserver() override = default;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override {
    if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) !=
        signin::PrimaryAccountChangeEvent::Type::kNone) {
      on_change_.Run();
    }
  }

  void OnExtendedAccountInfoUpdated(const AccountInfo& info) override {
    if (info.GetAccountId() ==
        identity_manager_observation_.GetSource()->GetPrimaryAccountId(
            signin::ConsentLevel::kSignin)) {
      on_change_.Run();
    }
  }

  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override {
    identity_manager_observation_.Reset();
  }

  // policy::PolicyService::ProviderUpdateObserver:
  void OnProviderUpdatePropagated(
      policy::ConfigurationPolicyProvider* provider) override {
    on_change_.Run();
  }

 private:
  base::RepeatingClosure on_change_;
  PrefChangeRegistrar pref_change_registrar_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::ScopedObservation<policy::PolicyService,
                          policy::PolicyService::ProviderUpdateObserver>
      policy_service_observation_{this};
};

// Observes loaded profiles and their per-profile identity and policy changes to
// keep the shared GAIA ID hash preference up to date with live policy state
// across all loaded profiles (supporting both single-window iPhone and
// multi-window iPad).
class LoadedProfilesObserverBridge : public ProfileManagerObserverIOS {
 public:
  LoadedProfilesObserverBridge(ProfileManagerIOS* profile_manager,
                               AppState* app_state)
      : app_state_(app_state) {
    CHECK(profile_manager);
    {
      // Suppress `OnProfileLoaded()` refreshes replayed synchronously by
      // `Observe()` so `UpdateHashes()` runs once below.
      base::AutoReset<bool> suppress_updates(&suppressing_updates_, true);
      profile_manager_observation_.Observe(profile_manager);
    }
    // Skip writing until at least one profile has loaded so persisted hashes
    // from the previous session are not wiped during startup.
    if (!profile_observers_.empty()) {
      UpdateHashes();
    }
  }

  ~LoadedProfilesObserverBridge() override = default;

  // ProfileManagerObserverIOS:
  void OnProfileManagerWillBeDestroyed(ProfileManagerIOS* manager) override {
    ResetObservations();
  }

  void OnProfileManagerDestroyed(ProfileManagerIOS* manager) override {
    ResetObservations();
  }

  void OnProfileCreated(ProfileManagerIOS* manager,
                        ProfileIOS* profile) override {}

  void OnProfileLoaded(ProfileManagerIOS* manager,
                       ProfileIOS* profile) override {
    if (manager->IsProfileMarkedForDeletion(profile->GetProfileName())) {
      return;
    }
    if (!profile_observers_.contains(profile)) {
      profile_observers_.emplace(
          profile, std::make_unique<ProfileObserver>(
                       profile, base::BindRepeating(
                                    &LoadedProfilesObserverBridge::UpdateHashes,
                                    base::Unretained(this))));
    }
    UpdateHashes();
  }

  void OnProfileUnloaded(ProfileManagerIOS* manager,
                         ProfileIOS* profile) override {
    if (profile_observers_.erase(profile) == 0) {
      return;
    }
    // Preserve persisted hashes during app termination (`MainController
    // -stopChromeMain` unloads profiles sequentially before
    // `PrepareForDestruction()`), and fall back to preserving when the last
    // profile unloads (e.g. if `startupInformation` is nil).
    if (!app_state_.startupInformation.isTerminating &&
        !profile_observers_.empty()) {
      UpdateHashes();
    }
  }

  void OnProfileMarkedForPermanentDeletion(ProfileManagerIOS* manager,
                                           ProfileIOS* profile) override {
    if (profile_observers_.erase(profile) > 0) {
      UpdateHashes();
    }
  }

 private:
  void UpdateHashes() {
    if (suppressing_updates_) {
      return;
    }
    std::vector<ProfileIOS*> loaded_profiles;
    loaded_profiles.reserve(profile_observers_.size());
    for (const auto& [profile, _] : profile_observers_) {
      loaded_profiles.push_back(profile);
    }
    UpdateActiveGaiaIDHashes(loaded_profiles);
  }

  void ResetObservations() {
    profile_observers_.clear();
    profile_manager_observation_.Reset();
  }

  __weak AppState* app_state_;
  base::ScopedObservation<ProfileManagerIOS, ProfileManagerObserverIOS>
      profile_manager_observation_{this};
  base::flat_map<raw_ptr<ProfileIOS>, std::unique_ptr<ProfileObserver>>
      profile_observers_;
  bool suppressing_updates_ = false;
};

}  // namespace

@implementation RemoteActorAppAgent {
  std::unique_ptr<LoadedProfilesObserverBridge> _observerBridge;
}

#pragma mark - ObservingAppAgent

- (void)setAppState:(AppState*)appState {
  [super setAppState:appState];
  [self startObservingIfReady];
}

#pragma mark - AppStateObserver

- (void)appState:(AppState*)appState
    didTransitionFromInitStage:(AppInitStage)previousInitStage {
  [self startObservingIfReady];
}

#pragma mark - Private

- (void)startObservingIfReady {
  if (_observerBridge ||
      self.appState.initStage <
          AppInitStage::kBrowserObjectsForBackgroundHandlers) {
    return;
  }

  ProfileManagerIOS* profileManager =
      GetApplicationContext()->GetProfileManager();
  if (!profileManager) {
    return;
  }

  _observerBridge = std::make_unique<LoadedProfilesObserverBridge>(
      profileManager, self.appState);
}

@end
