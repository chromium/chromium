// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/policy/model/browser_policy_connector_ios.h"

#import <string>

#import "base/functional/bind.h"
#import "base/test/task_environment.h"
#import "base/values.h"
#import "components/policy/core/browser/browser_policy_connector_base.h"
#import "components/policy/core/common/mock_configuration_policy_provider.h"
#import "components/policy/core/common/policy_map.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/policy/core/common/policy_types.h"
#import "components/policy/policy_constants.h"
#import "components/prefs/testing_pref_service.h"
#import "ios/chrome/browser/policy/model/configuration_policy_handler_list_factory.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/platform_test.h"

namespace {

constexpr char kValidLocalTestPolicies[] =
    R"([{"level":0,"scope":0,"source":0,"name":"a","value":3}])";

}  // namespace

class BrowserPolicyConnectorIOSTest : public PlatformTest {
 protected:
  BrowserPolicyConnectorIOSTest()
      : connector_(base::BindRepeating(&BuildPolicyHandlerList, false)) {
    policy::LocalTestPolicyProvider::RegisterLocalStatePrefs(
        local_state_.registry());
    platform_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
  }

  ~BrowserPolicyConnectorIOSTest() override {
    connector_.Shutdown();
    policy::BrowserPolicyConnectorBase::SetPolicyProviderForTesting(nullptr);
  }

  void InitConnectorWithPolicyTestPageDisabled() {
    policy::PolicyMap policies;
    policies.Set(policy::key::kPolicyTestPageEnabled,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_PLATFORM, base::Value(false), nullptr);
    platform_provider_.UpdateChromePolicy(policies);
    policy::BrowserPolicyConnectorBase::SetPolicyProviderForTesting(
        &platform_provider_);
    connector_.GetPolicyService();
  }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple local_state_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> platform_provider_;
  BrowserPolicyConnectorIOS connector_;
};

TEST_F(BrowserPolicyConnectorIOSTest, MalformedPrefKeepsRealProvidersActive) {
  connector_.GetPolicyService();
  auto* test_provider = connector_.local_test_policy_provider();
  ASSERT_TRUE(test_provider);
  ASSERT_FALSE(test_provider->is_active());

  for (const char* input : {"not-json", "{}", "[1]", "[{}]"}) {
    SCOPED_TRACE(input);
    local_state_.SetString(
        policy::policy_prefs::kLocalTestPoliciesForNextStartup, input);
    connector_.MaybeApplyLocalTestPolicies(&local_state_);

    EXPECT_FALSE(local_state_.HasPrefPath(
        policy::policy_prefs::kLocalTestPoliciesForNextStartup));
    EXPECT_FALSE(test_provider->is_active());
    EXPECT_TRUE(test_provider->GetPolicies().empty());
    for (auto* provider : connector_.GetPolicyProviders()) {
      if (provider != test_provider) {
        EXPECT_TRUE(provider->is_active());
      }
    }
  }
}

TEST_F(BrowserPolicyConnectorIOSTest, ValidPrefActivatesTestProvider) {
  connector_.GetPolicyService();
  auto* test_provider = connector_.local_test_policy_provider();
  ASSERT_TRUE(test_provider);
  local_state_.SetString(policy::policy_prefs::kLocalTestPoliciesForNextStartup,
                         kValidLocalTestPolicies);

  connector_.MaybeApplyLocalTestPolicies(&local_state_);

  EXPECT_FALSE(local_state_.HasPrefPath(
      policy::policy_prefs::kLocalTestPoliciesForNextStartup));
  EXPECT_TRUE(test_provider->is_active());
  EXPECT_EQ(kValidLocalTestPolicies, test_provider->GetPolicies());
  for (auto* provider : connector_.GetPolicyProviders()) {
    EXPECT_EQ(provider == test_provider, provider->is_active());
  }
}

TEST_F(BrowserPolicyConnectorIOSTest, MissingTestProviderConsumesPref) {
  ASSERT_FALSE(connector_.local_test_policy_provider());
  local_state_.SetString(policy::policy_prefs::kLocalTestPoliciesForNextStartup,
                         "[1]");

  connector_.MaybeApplyLocalTestPolicies(&local_state_);

  EXPECT_FALSE(local_state_.HasPrefPath(
      policy::policy_prefs::kLocalTestPoliciesForNextStartup));
}

// Tests that `PolicyTestPageEnabled` set to false blocks applying local test
// policies and still clears `kLocalTestPoliciesForNextStartup`.
TEST_F(BrowserPolicyConnectorIOSTest,
       PolicyTestPageDisabledBlocksAndClearsPref) {
  InitConnectorWithPolicyTestPageDisabled();
  policy::LocalTestPolicyProvider* test_provider =
      connector_.local_test_policy_provider();
  ASSERT_TRUE(test_provider);
  ASSERT_FALSE(test_provider->is_active());

  local_state_.SetString(policy::policy_prefs::kLocalTestPoliciesForNextStartup,
                         kValidLocalTestPolicies);
  connector_.MaybeApplyLocalTestPolicies(&local_state_);

  EXPECT_FALSE(local_state_.HasPrefPath(
      policy::policy_prefs::kLocalTestPoliciesForNextStartup));
  EXPECT_FALSE(test_provider->is_active());
  EXPECT_TRUE(test_provider->GetPolicies().empty());
  for (policy::ConfigurationPolicyProvider* provider :
       connector_.GetPolicyProviders()) {
    if (provider != test_provider) {
      EXPECT_TRUE(provider->is_active());
    }
  }
}
