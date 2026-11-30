// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/policy/model/browser_policy_connector_ios.h"

#import "base/functional/bind.h"
#import "base/test/task_environment.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/prefs/testing_pref_service.h"
#import "ios/chrome/browser/policy/model/configuration_policy_handler_list_factory.h"
#import "testing/platform_test.h"

class BrowserPolicyConnectorIOSTest : public PlatformTest {
 protected:
  BrowserPolicyConnectorIOSTest()
      : connector_(base::BindRepeating(&BuildPolicyHandlerList, false)) {
    policy::LocalTestPolicyProvider::RegisterLocalStatePrefs(
        local_state_.registry());
  }

  ~BrowserPolicyConnectorIOSTest() override { connector_.Shutdown(); }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple local_state_;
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
  const std::string policies =
      R"([{"level":0,"scope":0,"source":0,"name":"a","value":3}])";
  local_state_.SetString(policy::policy_prefs::kLocalTestPoliciesForNextStartup,
                         policies);

  connector_.MaybeApplyLocalTestPolicies(&local_state_);

  EXPECT_FALSE(local_state_.HasPrefPath(
      policy::policy_prefs::kLocalTestPoliciesForNextStartup));
  EXPECT_TRUE(test_provider->is_active());
  EXPECT_EQ(policies, test_provider->GetPolicies());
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
