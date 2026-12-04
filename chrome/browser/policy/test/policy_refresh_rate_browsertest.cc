// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <variant>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/policy/profile_policy_connector_builder.h"
#include "chrome/browser/policy/schema_registry_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_impl.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/policy/core/common/cloud/cloud_external_data_manager.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_core.h"
#include "components/policy/core/common/cloud/cloud_policy_manager.h"
#include "components/policy/core/common/cloud/cloud_policy_refresh_scheduler.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_client.h"
#include "components/policy/core/common/cloud/mock_user_cloud_policy_store.h"
#include "components/policy/core/common/cloud/profile_cloud_policy_manager.h"
#include "components/policy/core/common/cloud/user_cloud_policy_manager.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/mock_policy_service.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/policy/core/common/policy_service.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/pref_test_utils.h"
#include "content/public/test/browser_test.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace policy {

namespace {

#if BUILDFLAG(IS_CHROMEOS)
// Waits until `CloudPolicyCore::StartRefreshScheduler()` has run on `core`.
class RefreshSchedulerStartedWaiter : public CloudPolicyCore::Observer {
 public:
  explicit RefreshSchedulerStartedWaiter(CloudPolicyCore* core) : core_(*core) {
    observation_.Observe(&*core_);
  }
  ~RefreshSchedulerStartedWaiter() override = default;

  [[nodiscard]] bool Wait() {
    if (core_->refresh_scheduler()) {
      return true;
    }
    return future_.Wait();
  }

  // CloudPolicyCore::Observer:
  void OnCoreConnected(CloudPolicyCore* core) override {}
  void OnRefreshSchedulerStarted(CloudPolicyCore* core) override {
    observation_.Reset();
    future_.SetValue();
  }
  void OnCoreDisconnecting(CloudPolicyCore* core) override {}

 private:
  const raw_ref<CloudPolicyCore> core_;
  base::ScopedObservation<CloudPolicyCore, CloudPolicyCore::Observer>
      observation_{this};
  base::test::TestFuture<void> future_;
};
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

// Verifies that `PolicyRefreshRate` updates profile prefs and
// `CloudPolicyRefreshScheduler` across unset, custom, dynamic, clamped,
// invalid-type, and machine-scope fallback policy states.
class PolicyRefreshRateBrowserTest : public PolicyTest {
 protected:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();

    Profile* profile = chrome_test_utils::GetProfile(this);
    CloudPolicyManager* manager = profile->GetCloudPolicyManager();
    ASSERT_TRUE(manager);
    ASSERT_TRUE(profile->GetPrefs()->FindPreference(
        policy_prefs::kUserPolicyRefreshRate));

#if BUILDFLAG(IS_CHROMEOS)
    // `UserCloudPolicyManagerAsh` starts the refresh scheduler and tracks the
    // profile refresh rate pref once both initial policy load and profile
    // initialization are done.
    ASSERT_TRUE(manager->core()->client());
    ASSERT_TRUE(RefreshSchedulerStartedWaiter(manager->core()).Wait());
#else
    UserCloudPolicyManager* user_manager = profile->GetUserCloudPolicyManager();
    ASSERT_TRUE(user_manager);
    ASSERT_FALSE(user_manager->core()->client());
    // Leave `MockCloudPolicyClient` unregistered so connecting does not post an
    // immediate policy fetch or extension store load.
    user_manager->Connect(
        profile->GetPrefs(),
        std::make_unique<testing::NiceMock<MockCloudPolicyClient>>());
#endif
    ASSERT_TRUE(manager->core()->refresh_scheduler());
  }

  CloudPolicyRefreshScheduler* GetRefreshScheduler() {
    CloudPolicyManager* manager =
        chrome_test_utils::GetProfile(this)->GetCloudPolicyManager();
    return manager ? manager->core()->refresh_scheduler() : nullptr;
  }
};

IN_PROC_BROWSER_TEST_F(PolicyRefreshRateBrowserTest, Unset) {
  PrefService* local_state = g_browser_process->local_state();
  const PrefService::Preference* local_pref =
      local_state->FindPreference(policy_prefs::kUserPolicyRefreshRate);
  ASSERT_TRUE(local_pref);
  EXPECT_FALSE(local_pref->IsManaged());
  EXPECT_EQ(local_state->GetInteger(policy_prefs::kUserPolicyRefreshRate),
            CloudPolicyRefreshScheduler::kDefaultRefreshDelayMs);

  PrefService* profile_prefs = chrome_test_utils::GetProfile(this)->GetPrefs();
  const PrefService::Preference* profile_pref =
      profile_prefs->FindPreference(policy_prefs::kUserPolicyRefreshRate);
  ASSERT_TRUE(profile_pref);
  EXPECT_FALSE(profile_pref->IsManaged());
  EXPECT_EQ(profile_prefs->GetInteger(policy_prefs::kUserPolicyRefreshRate),
            CloudPolicyRefreshScheduler::kDefaultRefreshDelayMs);

  ASSERT_TRUE(GetRefreshScheduler());
  EXPECT_EQ(GetRefreshScheduler()->GetActualRefreshDelay(),
            CloudPolicyRefreshScheduler::kDefaultRefreshDelayMs);
}

IN_PROC_BROWSER_TEST_F(PolicyRefreshRateBrowserTest, CustomRefreshRate) {
  PrefService* profile_prefs = chrome_test_utils::GetProfile(this)->GetPrefs();
  const PrefService::Preference* pref =
      profile_prefs->FindPreference(policy_prefs::kUserPolicyRefreshRate);
  ASSERT_TRUE(pref);

  PolicyMap policies;
  SetPolicy(&policies, key::kPolicyRefreshRate, base::Value(3600000));
  UpdateProviderPolicy(policies);
  WaitForPrefValue(profile_prefs, policy_prefs::kUserPolicyRefreshRate,
                   base::Value(3600000));

  EXPECT_TRUE(pref->IsManaged());
  EXPECT_EQ(profile_prefs->GetInteger(policy_prefs::kUserPolicyRefreshRate),
            3600000);
  ASSERT_TRUE(GetRefreshScheduler());
  EXPECT_EQ(GetRefreshScheduler()->GetActualRefreshDelay(), 3600000);

  // Dynamically update the policy.
  SetPolicy(&policies, key::kPolicyRefreshRate, base::Value(7200000));
  UpdateProviderPolicy(policies);
  WaitForPrefValue(profile_prefs, policy_prefs::kUserPolicyRefreshRate,
                   base::Value(7200000));
  EXPECT_TRUE(pref->IsManaged());
  EXPECT_EQ(GetRefreshScheduler()->GetActualRefreshDelay(), 7200000);

  // Clear the policy and verify dynamic reset back to the default delay.
  policies.Clear();
  UpdateProviderPolicy(policies);
  WaitForPrefValue(profile_prefs, policy_prefs::kUserPolicyRefreshRate,
                   base::Value(static_cast<int>(
                       CloudPolicyRefreshScheduler::kDefaultRefreshDelayMs)));
  EXPECT_FALSE(pref->IsManaged());
  EXPECT_EQ(GetRefreshScheduler()->GetActualRefreshDelay(),
            CloudPolicyRefreshScheduler::kDefaultRefreshDelayMs);
}

IN_PROC_BROWSER_TEST_F(PolicyRefreshRateBrowserTest, ClampedRefreshRate) {
  PrefService* profile_prefs = chrome_test_utils::GetProfile(this)->GetPrefs();
  ASSERT_TRUE(
      profile_prefs->FindPreference(policy_prefs::kUserPolicyRefreshRate));

  PolicyMap policies;
  SetPolicy(&policies, key::kPolicyRefreshRate, base::Value(300000));
  UpdateProviderPolicy(policies);
  WaitForPrefValue(profile_prefs, policy_prefs::kUserPolicyRefreshRate,
                   base::Value(300000));

  EXPECT_EQ(profile_prefs->GetInteger(policy_prefs::kUserPolicyRefreshRate),
            300000);
  ASSERT_TRUE(GetRefreshScheduler());
  EXPECT_EQ(GetRefreshScheduler()->GetActualRefreshDelay(),
            CloudPolicyRefreshScheduler::kRefreshDelayMinMs);

  SetPolicy(&policies, key::kPolicyRefreshRate, base::Value(700000000));
  UpdateProviderPolicy(policies);
  WaitForPrefValue(profile_prefs, policy_prefs::kUserPolicyRefreshRate,
                   base::Value(700000000));
  EXPECT_EQ(GetRefreshScheduler()->GetActualRefreshDelay(),
            CloudPolicyRefreshScheduler::kRefreshDelayMaxMs);
}

IN_PROC_BROWSER_TEST_F(PolicyRefreshRateBrowserTest, InvalidTypeIgnored) {
  PolicyMap policies;
  SetPolicy(&policies, key::kPolicyRefreshRate, base::Value("not_an_int"));
  UpdateProviderPolicy(policies);

  PrefService* profile_prefs = chrome_test_utils::GetProfile(this)->GetPrefs();
  const PrefService::Preference* pref =
      profile_prefs->FindPreference(policy_prefs::kUserPolicyRefreshRate);
  ASSERT_TRUE(pref);
  EXPECT_FALSE(pref->IsManaged());
  EXPECT_EQ(profile_prefs->GetInteger(policy_prefs::kUserPolicyRefreshRate),
            CloudPolicyRefreshScheduler::kDefaultRefreshDelayMs);
  ASSERT_TRUE(GetRefreshScheduler());
  EXPECT_EQ(GetRefreshScheduler()->GetActualRefreshDelay(),
            CloudPolicyRefreshScheduler::kDefaultRefreshDelayMs);
}

IN_PROC_BROWSER_TEST_F(PolicyRefreshRateBrowserTest, MachineScopeFallback) {
  PrefService* local_state = g_browser_process->local_state();
  PrefService* profile_prefs = chrome_test_utils::GetProfile(this)->GetPrefs();
  const PrefService::Preference* local_pref =
      local_state->FindPreference(policy_prefs::kUserPolicyRefreshRate);
  ASSERT_TRUE(local_pref);
  const PrefService::Preference* profile_pref =
      profile_prefs->FindPreference(policy_prefs::kUserPolicyRefreshRate);
  ASSERT_TRUE(profile_pref);

  PolicyMap policies;
  policies.Set(key::kPolicyRefreshRate, POLICY_LEVEL_MANDATORY,
               POLICY_SCOPE_MACHINE, POLICY_SOURCE_PLATFORM,
               base::Value(5400000), nullptr);
  UpdateProviderPolicy(policies);
  WaitForPrefValue(local_state, policy_prefs::kUserPolicyRefreshRate,
                   base::Value(5400000));
  WaitForPrefValue(profile_prefs, policy_prefs::kUserPolicyRefreshRate,
                   base::Value(5400000));

  EXPECT_TRUE(local_pref->IsManaged());
  EXPECT_EQ(local_state->GetInteger(policy_prefs::kUserPolicyRefreshRate),
            5400000);

  EXPECT_TRUE(profile_pref->IsManaged());
  EXPECT_EQ(profile_prefs->GetInteger(policy_prefs::kUserPolicyRefreshRate),
            5400000);

  ASSERT_TRUE(GetRefreshScheduler());
  EXPECT_EQ(GetRefreshScheduler()->GetActualRefreshDelay(), 5400000);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Verifies machine-over-user scope precedence and fallback to user scope when
// the machine policy is cleared.
class PolicyRefreshRateScopePrecedenceBrowserTest : public PolicyTest {
 protected:
  void SetUpInProcessBrowserTestFixture() override {
    PolicyTest::SetUpInProcessBrowserTestFixture();
    ProfileImpl::SetCloudPolicyManagerFactoryForTesting(
        base::BindRepeating(&CreateUserCloudPolicyManager));
  }

  void TearDownInProcessBrowserTestFixture() override {
    ProfileImpl::SetCloudPolicyManagerFactoryForTesting({});
    PolicyTest::TearDownInProcessBrowserTestFixture();
  }

  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();

    Profile* profile = chrome_test_utils::GetProfile(this);
    ASSERT_TRUE(profile->GetPrefs()->FindPreference(
        policy_prefs::kUserPolicyRefreshRate));
    UserCloudPolicyManager* user_manager = profile->GetUserCloudPolicyManager();
    ASSERT_TRUE(user_manager);
    ASSERT_FALSE(user_manager->core()->client());
    user_manager->Connect(
        profile->GetPrefs(),
        std::make_unique<testing::NiceMock<MockCloudPolicyClient>>());
    ASSERT_TRUE(user_manager->core()->refresh_scheduler());
  }

  void SetUserPolicy(int value) {
    Profile* profile = chrome_test_utils::GetProfile(this);
    UserCloudPolicyManager* manager = profile->GetUserCloudPolicyManager();
    auto* store =
        static_cast<MockUserCloudPolicyStore*>(manager->core()->store());

    MockPolicyServiceProviderUpdateObserver observer;
    base::RunLoop run_loop;
    EXPECT_CALL(observer, OnProviderUpdatePropagated(testing::_))
        .Times(testing::AnyNumber());
    EXPECT_CALL(observer, OnProviderUpdatePropagated(manager))
        .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
    base::ScopedObservation<PolicyService,
                            PolicyService::ProviderUpdateObserver>
        observation(&observer);
    observation.Observe(profile->GetProfilePolicyConnector()->policy_service());

    SetPolicy(&store->policy_map_, key::kPolicyRefreshRate, base::Value(value));
    store->NotifyStoreLoaded();
    run_loop.Run();
  }

  CloudPolicyRefreshScheduler* GetRefreshScheduler() {
    UserCloudPolicyManager* manager =
        chrome_test_utils::GetProfile(this)->GetUserCloudPolicyManager();
    return manager ? manager->core()->refresh_scheduler() : nullptr;
  }

 private:
  static std::variant<std::unique_ptr<UserCloudPolicyManager>,
                      std::unique_ptr<ProfileCloudPolicyManager>>
  CreateUserCloudPolicyManager(Profile* profile) {
    auto store = std::make_unique<testing::NiceMock<MockUserCloudPolicyStore>>(
        dm_protocol::GetChromeUserPolicyType());
    store->NotifyStoreLoaded();
    auto manager = std::make_unique<UserCloudPolicyManager>(
        std::move(store), /*extension_install_user_store=*/nullptr,
        /*component_policy_cache_path=*/base::FilePath(),
        /*external_data_manager=*/nullptr,
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        network::TestNetworkConnectionTracker::CreateGetter());
    manager->Init(profile->GetPolicySchemaRegistryService()->registry());
    return manager;
  }
};

IN_PROC_BROWSER_TEST_F(PolicyRefreshRateScopePrecedenceBrowserTest,
                       MachineScopeOverridesUserScope) {
  PrefService* local_state = g_browser_process->local_state();
  Profile* profile = chrome_test_utils::GetProfile(this);
  PrefService* profile_prefs = profile->GetPrefs();
  ASSERT_TRUE(
      local_state->FindPreference(policy_prefs::kUserPolicyRefreshRate));
  ASSERT_TRUE(
      profile_prefs->FindPreference(policy_prefs::kUserPolicyRefreshRate));

  PolicyMap machine_policies;
  machine_policies.Set(key::kPolicyRefreshRate, POLICY_LEVEL_MANDATORY,
                       POLICY_SCOPE_MACHINE, POLICY_SOURCE_PLATFORM,
                       base::Value(5400000), nullptr);
  UpdateProviderPolicy(machine_policies);
  WaitForPrefValue(local_state, policy_prefs::kUserPolicyRefreshRate,
                   base::Value(5400000));
  WaitForPrefValue(profile_prefs, policy_prefs::kUserPolicyRefreshRate,
                   base::Value(5400000));

  SetUserPolicy(3600000);

  EXPECT_EQ(local_state->GetInteger(policy_prefs::kUserPolicyRefreshRate),
            5400000);
  EXPECT_EQ(profile_prefs->GetInteger(policy_prefs::kUserPolicyRefreshRate),
            5400000);
  ASSERT_TRUE(GetRefreshScheduler());
  EXPECT_EQ(GetRefreshScheduler()->GetActualRefreshDelay(), 5400000);

  const PolicyMap::Entry* entry =
      profile->GetProfilePolicyConnector()
          ->policy_service()
          ->GetPolicies(PolicyNamespace(POLICY_DOMAIN_CHROME, std::string()))
          .Get(key::kPolicyRefreshRate);
  ASSERT_TRUE(entry);
  EXPECT_EQ(entry->scope, POLICY_SCOPE_MACHINE);
  ASSERT_EQ(entry->conflicts.size(), 1u);
  EXPECT_EQ(entry->conflicts[0].entry().scope, POLICY_SCOPE_USER);
  EXPECT_TRUE(entry->HasMessage(PolicyMap::MessageType::kInfo));
  EXPECT_FALSE(entry->HasMessage(PolicyMap::MessageType::kWarning));

  // Clearing the machine policy allows the user-scope policy to take effect.
  UpdateProviderPolicy(PolicyMap());
  WaitForPrefValue(profile_prefs, policy_prefs::kUserPolicyRefreshRate,
                   base::Value(3600000));
  WaitForPrefValue(local_state, policy_prefs::kUserPolicyRefreshRate,
                   base::Value(static_cast<int>(
                       CloudPolicyRefreshScheduler::kDefaultRefreshDelayMs)));

  EXPECT_FALSE(local_state->FindPreference(policy_prefs::kUserPolicyRefreshRate)
                   ->IsManaged());
  EXPECT_TRUE(
      profile_prefs->FindPreference(policy_prefs::kUserPolicyRefreshRate)
          ->IsManaged());
  EXPECT_EQ(GetRefreshScheduler()->GetActualRefreshDelay(), 3600000);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
// Verifies that distinct profiles apply independent `PolicyRefreshRate` values
// without altering `local_state`.
class PolicyRefreshRateMultiProfileBrowserTest : public PlatformBrowserTest {
 protected:
  void SetUpInProcessBrowserTestFixture() override {
    PlatformBrowserTest::SetUpInProcessBrowserTestFixture();
    policy_for_profile_1_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    PushProfilePolicyConnectorProviderForTesting(&policy_for_profile_1_);
  }

  void SetUpOnMainThread() override {
    PlatformBrowserTest::SetUpOnMainThread();

    profile_1_ = chrome_test_utils::GetProfile(this);
    ASSERT_TRUE(profile_1_);
    ASSERT_TRUE(profile_1_->GetPrefs()->FindPreference(
        policy_prefs::kUserPolicyRefreshRate));
    UserCloudPolicyManager* manager_1 = profile_1_->GetUserCloudPolicyManager();
    ASSERT_TRUE(manager_1);
    ASSERT_FALSE(manager_1->core()->client());
    manager_1->Connect(
        profile_1_->GetPrefs(),
        std::make_unique<testing::NiceMock<MockCloudPolicyClient>>());
    ASSERT_TRUE(manager_1->core()->refresh_scheduler());

    policy_for_profile_2_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    PushProfilePolicyConnectorProviderForTesting(&policy_for_profile_2_);

    ProfileManager* profile_manager = g_browser_process->profile_manager();
    base::FilePath path_profile_2 =
        profile_manager->GenerateNextProfileDirectoryPath();
    profile_2_ =
        &profiles::testing::CreateProfileSync(profile_manager, path_profile_2);
    ASSERT_NE(profile_1_, profile_2_);
    ASSERT_TRUE(profile_2_->GetPrefs()->FindPreference(
        policy_prefs::kUserPolicyRefreshRate));
    UserCloudPolicyManager* manager_2 = profile_2_->GetUserCloudPolicyManager();
    ASSERT_TRUE(manager_2);
    ASSERT_FALSE(manager_2->core()->client());
    manager_2->Connect(
        profile_2_->GetPrefs(),
        std::make_unique<testing::NiceMock<MockCloudPolicyClient>>());
    ASSERT_TRUE(manager_2->core()->refresh_scheduler());
  }

  void TearDownOnMainThread() override {
    profile_1_ = nullptr;
    profile_2_ = nullptr;
    PlatformBrowserTest::TearDownOnMainThread();
  }

  void SetProfileRefreshRate(MockConfigurationPolicyProvider* provider,
                             int refresh_rate) {
    PolicyMap policies;
    policies.Set(key::kPolicyRefreshRate, POLICY_LEVEL_MANDATORY,
                 POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
                 base::Value(refresh_rate), nullptr);
    provider->UpdateChromePolicy(policies);
  }

  raw_ptr<Profile> profile_1_ = nullptr;
  raw_ptr<Profile> profile_2_ = nullptr;
  testing::NiceMock<MockConfigurationPolicyProvider> policy_for_profile_1_;
  testing::NiceMock<MockConfigurationPolicyProvider> policy_for_profile_2_;
};

IN_PROC_BROWSER_TEST_F(PolicyRefreshRateMultiProfileBrowserTest,
                       SeparateProfilesHaveIndependentRefreshRates) {
  ASSERT_TRUE(profile_1_);
  ASSERT_TRUE(profile_1_->GetPrefs()->FindPreference(
      policy_prefs::kUserPolicyRefreshRate));
  ASSERT_TRUE(profile_2_);
  ASSERT_TRUE(profile_2_->GetPrefs()->FindPreference(
      policy_prefs::kUserPolicyRefreshRate));

  SetProfileRefreshRate(&policy_for_profile_1_, 3600000);
  SetProfileRefreshRate(&policy_for_profile_2_, 7200000);

  WaitForPrefValue(profile_1_->GetPrefs(), policy_prefs::kUserPolicyRefreshRate,
                   base::Value(3600000));
  WaitForPrefValue(profile_2_->GetPrefs(), policy_prefs::kUserPolicyRefreshRate,
                   base::Value(7200000));

  EXPECT_EQ(
      profile_1_->GetPrefs()->GetInteger(policy_prefs::kUserPolicyRefreshRate),
      3600000);
  EXPECT_EQ(profile_1_->GetUserCloudPolicyManager()
                ->core()
                ->refresh_scheduler()
                ->GetActualRefreshDelay(),
            3600000);

  EXPECT_EQ(
      profile_2_->GetPrefs()->GetInteger(policy_prefs::kUserPolicyRefreshRate),
      7200000);
  EXPECT_EQ(profile_2_->GetUserCloudPolicyManager()
                ->core()
                ->refresh_scheduler()
                ->GetActualRefreshDelay(),
            7200000);

  PrefService* local_state = g_browser_process->local_state();
  const PrefService::Preference* local_pref =
      local_state->FindPreference(policy_prefs::kUserPolicyRefreshRate);
  ASSERT_TRUE(local_pref);
  EXPECT_FALSE(local_pref->IsManaged());
  EXPECT_EQ(local_state->GetInteger(policy_prefs::kUserPolicyRefreshRate),
            CloudPolicyRefreshScheduler::kDefaultRefreshDelayMs);
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)

}  // namespace policy
