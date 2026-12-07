// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_app_agent.h"

#import <Foundation/Foundation.h>

#import <initializer_list>
#import <memory>
#import <optional>
#import <utility>

#import "base/memory/raw_ptr.h"
#import "base/observer_list.h"
#import "base/strings/sys_string_conversions.h"
#import "base/values.h"
#import "components/policy/core/common/cloud/cloud_policy_constants.h"
#import "components/policy/core/common/cloud/mock_cloud_policy_store.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/policy/core/common/policy_service_impl.h"
#import "components/policy/core/common/schema_registry.h"
#import "components/policy/proto/device_management_backend.pb.h"
#import "components/signin/public/base/gaia_id_hash.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/app/application_delegate/app_init_stage.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/application_delegate/fake_startup_information.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_policy_test_util.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/policy/model/profile_policy_connector_mock.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_manager_observer_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/signin_test_util.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

// Value of `prefs::kGeminiActOnWebSettings` disabling Act on Web (`0` =
// enabled, `1` = disabled).
constexpr int kGeminiActOnWebSettingsDisabled = 1;

// `TestProfileManagerIOS` subclass that exposes `NotifyProfileUnloaded()` to
// exercise `OnProfileUnloaded()` without tearing down the profile manager.
class UnloadableTestProfileManagerIOS : public TestProfileManagerIOS {
 public:
  void AddObserver(ProfileManagerObserverIOS* observer) override {
    tracked_observers_.AddObserver(observer);
    TestProfileManagerIOS::AddObserver(observer);
  }

  void RemoveObserver(ProfileManagerObserverIOS* observer) override {
    tracked_observers_.RemoveObserver(observer);
    TestProfileManagerIOS::RemoveObserver(observer);
  }

  void NotifyProfileUnloaded(ProfileIOS* profile) {
    tracked_observers_.Notify(&ProfileManagerObserverIOS::OnProfileUnloaded,
                              this, profile);
  }

 private:
  base::ObserverList<ProfileManagerObserverIOS, true> tracked_observers_;
};

// `PolicyServiceImpl` subclass exposing provider-update notifications for
// testing cloud policy management changes.
class FakePolicyService : public policy::PolicyServiceImpl {
 public:
  FakePolicyService() : policy::PolicyServiceImpl(/*providers=*/{}) {}

  void AddProviderUpdateObserver(ProviderUpdateObserver* observer) override {
    observers_.AddObserver(observer);
  }

  void RemoveProviderUpdateObserver(ProviderUpdateObserver* observer) override {
    observers_.RemoveObserver(observer);
  }

  void NotifyProviderUpdatePropagated() {
    observers_.Notify(&ProviderUpdateObserver::OnProviderUpdatePropagated,
                      nullptr);
  }

  bool HasProviderUpdateObservers() const { return !observers_.empty(); }

 private:
  base::ObserverList<ProviderUpdateObserver, true> observers_;
};

}  // namespace

class RemoteActorAppAgentTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    [app_group::GetCommonGroupUserDefaults()
        removeObjectForKey:app_group::kChromeActiveGaiaIDHashesPreference];
    startup_information_ = [[FakeStartupInformation alloc] init];
    app_state_ =
        [[AppState alloc] initWithStartupInformation:startup_information_];

    auto policy_service = std::make_unique<FakePolicyService>();
    policy_service_ = policy_service.get();
    TestProfileIOS::Builder builder = CreateProfileBuilder();
    builder.SetPolicyConnector(std::make_unique<ProfilePolicyConnectorMock>(
        std::move(policy_service), &schema_registry_, &policy_store_));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    authentication_service_ =
        AuthenticationServiceFactory::GetForProfile(profile_);
  }

  void TearDown() override {
    if (agent_) {
      [app_state_ removeAgent:agent_];
      agent_ = nil;
    }
    app_state_ = nil;
    startup_information_ = nil;
    authentication_service_ = nullptr;
    profile_ = nullptr;
    policy_service_ = nullptr;
    [app_group::GetCommonGroupUserDefaults()
        removeObjectForKey:app_group::kChromeActiveGaiaIDHashesPreference];
    PlatformTest::TearDown();
  }

  // Returns a profile builder with Sync and Authentication testing factories.
  TestProfileIOS::Builder CreateProfileBuilder() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              SyncServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    return builder;
  }

  // Advances init to `kBrowserObjectsForBackgroundHandlers` and attaches the
  // agent.
  void StartAgent() {
    AdvanceAppInitStageTo(AppInitStage::kBrowserObjectsForBackgroundHandlers);
    agent_ = [[RemoteActorAppAgent alloc] init];
    [app_state_ addAgent:agent_];
  }

  void AdvanceAppInitStageTo(AppInitStage target_stage) {
    if (app_state_.initStage == AppInitStage::kStart) {
      [app_state_ startInitialization];
    }
    while (app_state_.initStage < target_stage) {
      [app_state_ queueTransitionToNextInitStage];
    }
  }

  // Registers `identity` if needed and signs it into the personal profile.
  FakeSystemIdentity* AddAndSignInFakeIdentity(
      FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1]) {
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    if (!system_identity_manager->ContainsIdentity(identity)) {
      system_identity_manager->AddIdentity(identity);
    }
    authentication_service_->SignIn(identity,
                                    signin_metrics::AccessPoint::kStartPage);
    return identity;
  }

  // Creates a managed work profile for `identity`, optionally setting
  // `kGeminiSparkSettings` when `spark_policy` is provided, and signs it in.
  TestProfileIOS* AddAndSignInManagedProfile(
      FakeSystemIdentity* identity = [FakeSystemIdentity fakeManagedIdentity],
      std::optional<gemini::SparkSettingsPolicy> spark_policy = std::nullopt) {
    TestProfileIOS* managed_profile = AddManagedProfileWithBuilder(
        profile_manager_, identity, CreateProfileBuilder());
    if (spark_policy.has_value()) {
      SetSparkPolicy(managed_profile, *spark_policy);
    }
    AuthenticationServiceFactory::GetForProfile(managed_profile)
        ->SignIn(identity, signin_metrics::AccessPoint::kStartPage);
    return managed_profile;
  }

  void SetSparkPolicy(TestProfileIOS* profile,
                      gemini::SparkSettingsPolicy policy) {
    profile->GetTestingPrefService()->SetManagedPref(
        prefs::kGeminiSparkSettings, base::Value(static_cast<int>(policy)));
  }

  // Verifies `kChromeActiveGaiaIDHashesPreference` in shared App Group
  // defaults: empty expects `@[]`, otherwise order-insensitive hash match.
  void ExpectStoredGaiaIDHashes(
      std::initializer_list<GaiaId> expected_gaia_ids) {
    NSArray<NSString*>* stored_hashes = [app_group::GetCommonGroupUserDefaults()
        stringArrayForKey:app_group::kChromeActiveGaiaIDHashesPreference];
    if (expected_gaia_ids.size() == 0) {
      EXPECT_NSEQ(stored_hashes, @[]);
      return;
    }
    ASSERT_NE(stored_hashes, nil);
    EXPECT_EQ(stored_hashes.count, expected_gaia_ids.size());
    NSMutableSet<NSString*>* expected_hashes =
        [NSMutableSet setWithCapacity:expected_gaia_ids.size()];
    for (const GaiaId& gaia_id : expected_gaia_ids) {
      [expected_hashes
          addObject:base::SysUTF8ToNSString(
                        signin::GaiaIdHash::FromGaiaId(gaia_id).ToBase64())];
    }
    EXPECT_NSEQ([NSSet setWithArray:stored_hashes], expected_hashes);
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  policy::SchemaRegistry schema_registry_;
  policy::MockCloudPolicyStore policy_store_{
      policy::dm_protocol::GetChromeUserPolicyType()};
  UnloadableTestProfileManagerIOS profile_manager_;
  FakeStartupInformation* startup_information_;
  AppState* app_state_;
  raw_ptr<FakePolicyService> policy_service_;
  raw_ptr<TestProfileIOS> profile_;
  raw_ptr<AuthenticationService> authentication_service_;
  RemoteActorAppAgent* agent_;
};

// Tests that signed-in profiles' GAIA ID hashes are written once app init
// reaches kBrowserObjectsForBackgroundHandlers.
TEST_F(RemoteActorAppAgentTest, SyncsSignedInProfilesWhenBrowserObjectsReady) {
  FakeSystemIdentity* identity = AddAndSignInFakeIdentity();

  AdvanceAppInitStageTo(AppInitStage::kBrowserBasic);
  agent_ = [[RemoteActorAppAgent alloc] init];
  [app_state_ addAgent:agent_];
  EXPECT_EQ([app_group::GetCommonGroupUserDefaults()
                objectForKey:app_group::kChromeActiveGaiaIDHashesPreference],
            nil);

  AdvanceAppInitStageTo(AppInitStage::kBrowserObjectsForBackgroundHandlers);
  ExpectStoredGaiaIDHashes({identity.gaiaId});
}

// Tests that stale hashes are cleared on startup and sign-in/sign-out updates
// App Group defaults immediately.
TEST_F(RemoteActorAppAgentTest, UpdatesGaiaIDHashOnSignInAndSignOut) {
  [app_group::GetCommonGroupUserDefaults()
      setObject:@[ @"stale_gaia_id_hash" ]
         forKey:app_group::kChromeActiveGaiaIDHashesPreference];

  StartAgent();
  ExpectStoredGaiaIDHashes({});

  FakeSystemIdentity* identity = AddAndSignInFakeIdentity();
  ExpectStoredGaiaIDHashes({identity.gaiaId});

  authentication_service_->SignOut(signin_metrics::ProfileSignout::kTest);
  ExpectStoredGaiaIDHashes({});
}

// Tests that all loaded policy-eligible profiles (e.g., iPad multi-window) are
// advertised together and individually removed on sign-out, window unload, or
// deletion.
TEST_F(RemoteActorAppAgentTest,
       AdvertisesLoadedEligibleProfilesAndPrunesOnSignOutUnloadAndDeletion) {
  StartAgent();

  FakeSystemIdentity* personal_identity = AddAndSignInFakeIdentity();
  FakeSystemIdentity* managed_identity =
      [FakeSystemIdentity fakeManagedIdentity];
  TestProfileIOS* managed_profile = AddAndSignInManagedProfile(
      managed_identity, gemini::SparkSettingsPolicy::kAllowed);

  ExpectStoredGaiaIDHashes({personal_identity.gaiaId, managed_identity.gaiaId});

  authentication_service_->SignOut(signin_metrics::ProfileSignout::kTest);
  ExpectStoredGaiaIDHashes({managed_identity.gaiaId});

  // Closing one window while another profile remains loaded removes the
  // unloaded profile's hash immediately.
  AddAndSignInFakeIdentity(personal_identity);
  ExpectStoredGaiaIDHashes({personal_identity.gaiaId, managed_identity.gaiaId});
  profile_manager_.NotifyProfileUnloaded(profile_);
  ExpectStoredGaiaIDHashes({managed_identity.gaiaId});

  // Marking a loaded work profile for permanent deletion also removes its hash.
  profile_manager_.MarkProfileForDeletion(managed_profile->GetProfileName());
  ExpectStoredGaiaIDHashes({});
}

// Tests that sequential profile unloads during multi-profile app termination
// (`startupInformation.isTerminating == YES`) and `PrepareForDestruction()`
// preserve persisted GAIA ID hashes even when the remaining profile is
// policy-blocked.
TEST_F(RemoteActorAppAgentTest, PreservesHashesOnMultiProfileTermination) {
  FakeSystemIdentity* personal_identity = AddAndSignInFakeIdentity();
  TestProfileIOS* blocked_work_profile = AddAndSignInManagedProfile();

  StartAgent();
  ExpectStoredGaiaIDHashes({personal_identity.gaiaId});

  // Simulate `MainController -applicationWillTerminate:` / `-stopChromeMain`
  // unloading the personal profile first while the policy-blocked work profile
  // is still loaded, then unloading the work profile and tearing down.
  startup_information_.isTerminating = YES;
  profile_manager_.NotifyProfileUnloaded(profile_);
  ExpectStoredGaiaIDHashes({personal_identity.gaiaId});

  profile_manager_.NotifyProfileUnloaded(blocked_work_profile);
  ExpectStoredGaiaIDHashes({personal_identity.gaiaId});

  profile_manager_.PrepareForDestruction();
  ExpectStoredGaiaIDHashes({personal_identity.gaiaId});
}

// Tests that a profile blocked by enterprise policy is excluded and updates
// dynamically as policy prefs change.
TEST_F(RemoteActorAppAgentTest, ExcludesProfileBlockedByPolicy) {
  FakeSystemIdentity* identity = AddAndSignInFakeIdentity();
  SetSparkPolicy(profile_, gemini::SparkSettingsPolicy::kNotAllowed);

  StartAgent();
  ExpectStoredGaiaIDHashes({});

  SetSparkPolicy(profile_, gemini::SparkSettingsPolicy::kAllowed);
  ExpectStoredGaiaIDHashes({identity.gaiaId});

  sync_preferences::TestingPrefServiceSyncable* prefs =
      profile_->GetTestingPrefService();
  prefs->SetManagedPref(prefs::kGeminiActOnWebSettings,
                        base::Value(kGeminiActOnWebSettingsDisabled));
  ExpectStoredGaiaIDHashes({});

  prefs->RemoveManagedPref(prefs::kGeminiActOnWebSettings);
  ExpectStoredGaiaIDHashes({identity.gaiaId});
}

// Tests that changes to `kIncognitoModeAvailability` refresh the advertised
// GAIA ID hashes.
TEST_F(RemoteActorAppAgentTest,
       RefreshesHashesWhenForcedIncognitoPolicyPrefChanges) {
  FakeSystemIdentity* identity = AddAndSignInFakeIdentity();
  StartAgent();
  ExpectStoredGaiaIDHashes({identity.gaiaId});

  sync_preferences::TestingPrefServiceSyncable* prefs =
      profile_->GetTestingPrefService();
  prefs->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      base::Value(static_cast<int>(IncognitoModePrefs::kForced)));
  ExpectStoredGaiaIDHashes({});

  prefs->RemoveManagedPref(policy::policy_prefs::kIncognitoModeAvailability);
  ExpectStoredGaiaIDHashes({identity.gaiaId});

  prefs->SetSupervisedUserPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      base::Value(static_cast<int>(IncognitoModePrefs::kForced)));
  ExpectStoredGaiaIDHashes({});

  prefs->RemoveSupervisedUserPref(
      policy::policy_prefs::kIncognitoModeAvailability);
  ExpectStoredGaiaIDHashes({identity.gaiaId});
}

// Tests that asynchronously resolving a primary account's hosted domain as
// managed removes its GAIA ID hash without restarting the agent.
TEST_F(RemoteActorAppAgentTest,
       ExcludesProfileWhenExtendedAccountInfoResolvesAsManaged) {
  FakeSystemIdentity* identity = AddAndSignInFakeIdentity();
  StartAgent();
  ExpectStoredGaiaIDHashes({identity.gaiaId});

  SetPrimaryAccountHostedDomainForTesting(profile_, "example.com");

  ExpectStoredGaiaIDHashes({});
}

// Tests that loading a work profile keeps it excluded by default until
// `kGeminiSparkSettings` allows it, and removes its hash when disallowed.
TEST_F(RemoteActorAppAgentTest, ExcludesWorkProfileUntilAllowedByPolicy) {
  FakeSystemIdentity* personal_identity = AddAndSignInFakeIdentity();
  StartAgent();
  ExpectStoredGaiaIDHashes({personal_identity.gaiaId});

  FakeSystemIdentity* managed_identity =
      [FakeSystemIdentity fakeManagedIdentity];
  TestProfileIOS* managed_profile =
      AddAndSignInManagedProfile(managed_identity);
  ExpectStoredGaiaIDHashes({personal_identity.gaiaId});

  SetSparkPolicy(managed_profile, gemini::SparkSettingsPolicy::kAllowed);
  ExpectStoredGaiaIDHashes({personal_identity.gaiaId, managed_identity.gaiaId});

  SetSparkPolicy(managed_profile, gemini::SparkSettingsPolicy::kNotAllowed);
  ExpectStoredGaiaIDHashes({personal_identity.gaiaId});
}

// Tests that stored GAIA ID hashes refresh when a profile's cloud policy
// management state changes without pref updates, and that observation stops
// cleanly on teardown.
TEST_F(RemoteActorAppAgentTest,
       RefreshesHashesWhenCloudPolicyManagementStateChanges) {
  FakeSystemIdentity* identity = AddAndSignInFakeIdentity();
  StartAgent();
  ASSERT_TRUE(policy_service_->HasProviderUpdateObservers());
  ExpectStoredGaiaIDHashes({identity.gaiaId});

  auto policy_data = std::make_unique<enterprise_management::PolicyData>();
  policy_data->set_managed_by("example.com");
  policy_store_.set_policy_data_for_testing(std::move(policy_data));
  policy_service_->NotifyProviderUpdatePropagated();
  ExpectStoredGaiaIDHashes({});

  policy_store_.set_policy_data_for_testing(nullptr);
  policy_service_->NotifyProviderUpdatePropagated();
  ExpectStoredGaiaIDHashes({identity.gaiaId});

  profile_manager_.PrepareForDestruction();
  EXPECT_FALSE(policy_service_->HasProviderUpdateObservers());
}
