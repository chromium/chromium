// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/policy/chrome_browser_policy_connector.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/policy/core/common/local_test_policy_provider.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/version_info/channel.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace policy {

namespace {

constexpr char kLocalTestPolicies[] =
    R"([{"level":1,"scope":1,"source":5,"name":"AuthServerAllowlist",)"
    R"("value":"https://test.example/"}])";

class TestChromeBrowserPolicyConnector : public ChromeBrowserPolicyConnector {
 public:
  explicit TestChromeBrowserPolicyConnector(
      bool create_test_provider,
      std::optional<bool> policy_test_page_enabled = std::nullopt,
      version_info::Channel channel = version_info::Channel::DEV)
      : create_test_provider_(create_test_provider),
        policy_test_page_enabled_(policy_test_page_enabled),
        channel_(channel) {}

  void Shutdown() override {
    platform_provider_ = nullptr;
    ChromeBrowserPolicyConnector::Shutdown();
    SetLocalTestPolicyProviderForTesting(nullptr);
  }

  MockConfigurationPolicyProvider* platform_provider() {
    return platform_provider_;
  }

 protected:
  std::vector<std::unique_ptr<ConfigurationPolicyProvider>>
  CreatePolicyProviders() override {
    auto platform_provider =
        std::make_unique<testing::NiceMock<MockConfigurationPolicyProvider>>();
    platform_provider->SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    PolicyMap policies;
    policies.Set(key::kAuthServerAllowlist, POLICY_LEVEL_MANDATORY,
                 POLICY_SCOPE_MACHINE, POLICY_SOURCE_PLATFORM,
                 base::Value("https://managed.example/"), nullptr);
    if (policy_test_page_enabled_.has_value()) {
      policies.Set(key::kPolicyTestPageEnabled, POLICY_LEVEL_MANDATORY,
                   POLICY_SCOPE_MACHINE, POLICY_SOURCE_PLATFORM,
                   base::Value(*policy_test_page_enabled_), nullptr);
    }
    platform_provider->UpdateChromePolicy(policies);
    platform_provider_ = platform_provider.get();
    std::vector<std::unique_ptr<ConfigurationPolicyProvider>> providers;
    providers.push_back(std::move(platform_provider));
    if (create_test_provider_) {
      if (auto test_provider =
              LocalTestPolicyProvider::CreateIfAllowed(channel_)) {
        test_provider->set_active(false);
        SetLocalTestPolicyProviderForTesting(test_provider.get());
        providers.push_back(std::move(test_provider));
      }
    }
    return providers;
  }

 private:
  const bool create_test_provider_;
  const std::optional<bool> policy_test_page_enabled_;
  const version_info::Channel channel_;
  raw_ptr<MockConfigurationPolicyProvider> platform_provider_ = nullptr;
};

}  // namespace

class ChromeBrowserPolicyConnectorLocalTestPoliciesTest : public testing::Test {
 protected:
  void SetUp() override {
    LocalTestPolicyProvider::RegisterLocalStatePrefs(local_state_.registry());
  }

  void TearDown() override {
    if (connector_) {
      connector_->Shutdown();
    }
  }

  void CreateConnector(
      bool create_test_provider = true,
      std::optional<bool> policy_test_page_enabled = std::nullopt,
      version_info::Channel channel = version_info::Channel::DEV) {
    if (connector_) {
      connector_->Shutdown();
    }
    connector_ = std::make_unique<TestChromeBrowserPolicyConnector>(
        create_test_provider, policy_test_page_enabled, channel);
    connector_->GetPolicyService();
  }

  void ProcessPolicyUpdates() {
    task_environment_.GetMainThreadTaskRunner()->PostTask(
        FROM_HERE, task_environment_.QuitClosure());
    task_environment_.RunUntilQuit();
  }

  void ExpectAuthServerAllowlistPolicy(const std::string& expected) {
    const base::Value* value =
        connector_->GetPolicyService()
            ->GetPolicies(PolicyNamespace(POLICY_DOMAIN_CHROME, std::string()))
            .GetValue(key::kAuthServerAllowlist, base::Value::Type::STRING);
    ASSERT_TRUE(value);
    EXPECT_EQ(expected, value->GetString());
  }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple local_state_;
  std::unique_ptr<TestChromeBrowserPolicyConnector> connector_;
};

TEST_F(ChromeBrowserPolicyConnectorLocalTestPoliciesTest,
       MalformedPrefKeepsRealPolicies) {
  CreateConnector();
  auto* test_provider = static_cast<LocalTestPolicyProvider*>(
      connector_->local_test_policy_provider());
  ASSERT_TRUE(test_provider);
  ASSERT_FALSE(test_provider->is_active());

  for (const char* input : {"not-json", "{}", "[1]", "[{}]"}) {
    SCOPED_TRACE(input);
    local_state_.SetString(policy_prefs::kLocalTestPoliciesForNextStartup,
                           input);

    connector_->MaybeApplyLocalTestPolicies(&local_state_);
    connector_->platform_provider()->RefreshWithSamePolicies();
    ProcessPolicyUpdates();

    EXPECT_FALSE(local_state_.HasPrefPath(
        policy_prefs::kLocalTestPoliciesForNextStartup));
    EXPECT_FALSE(test_provider->is_active());
    EXPECT_TRUE(test_provider->GetPolicies().empty());
    ExpectAuthServerAllowlistPolicy("https://managed.example/");
  }
}

TEST_F(ChromeBrowserPolicyConnectorLocalTestPoliciesTest,
       MissingTestProviderConsumesPref) {
  CreateConnector(/*create_test_provider=*/false);
  ASSERT_FALSE(connector_->local_test_policy_provider());
  local_state_.SetString(policy_prefs::kLocalTestPoliciesForNextStartup,
                         kLocalTestPolicies);

  connector_->MaybeApplyLocalTestPolicies(&local_state_);
  ProcessPolicyUpdates();

  EXPECT_FALSE(
      local_state_.HasPrefPath(policy_prefs::kLocalTestPoliciesForNextStartup));
  ExpectAuthServerAllowlistPolicy("https://managed.example/");
}

TEST_F(ChromeBrowserPolicyConnectorLocalTestPoliciesTest,
       ValidPrefActivatesTestProvider) {
  CreateConnector();
  auto* test_provider = static_cast<LocalTestPolicyProvider*>(
      connector_->local_test_policy_provider());
  ASSERT_TRUE(test_provider);
  local_state_.SetString(policy_prefs::kLocalTestPoliciesForNextStartup,
                         kLocalTestPolicies);

  connector_->MaybeApplyLocalTestPolicies(&local_state_);
  ProcessPolicyUpdates();

  EXPECT_FALSE(
      local_state_.HasPrefPath(policy_prefs::kLocalTestPoliciesForNextStartup));
  EXPECT_TRUE(test_provider->is_active());
  EXPECT_EQ(kLocalTestPolicies, test_provider->GetPolicies());
  ExpectAuthServerAllowlistPolicy("https://test.example/");
}

// Tests that `PolicyTestPageEnabled` set to false blocks applying local test
// policies and still clears `kLocalTestPoliciesForNextStartup`.
TEST_F(ChromeBrowserPolicyConnectorLocalTestPoliciesTest,
       PolicyTestPageDisabledBlocksAndClearsPref) {
  CreateConnector(/*create_test_provider=*/true,
                  /*policy_test_page_enabled=*/false);
  LocalTestPolicyProvider* test_provider =
      static_cast<LocalTestPolicyProvider*>(
          connector_->local_test_policy_provider());
  ASSERT_TRUE(test_provider);
  ASSERT_FALSE(test_provider->is_active());
  local_state_.SetString(policy_prefs::kLocalTestPoliciesForNextStartup,
                         kLocalTestPolicies);

  connector_->MaybeApplyLocalTestPolicies(&local_state_);
  ProcessPolicyUpdates();

  EXPECT_FALSE(
      local_state_.HasPrefPath(policy_prefs::kLocalTestPoliciesForNextStartup));
  EXPECT_FALSE(test_provider->is_active());
  EXPECT_TRUE(test_provider->GetPolicies().empty());
  ExpectAuthServerAllowlistPolicy("https://managed.example/");
}

// Tests that reusing `local_state_` with `kLocalTestPoliciesForNextStartup`
// written on an allowed channel does not bypass channel restrictions on Stable
// or Beta, and clears the pref so switching back later does not apply it.
TEST_F(ChromeBrowserPolicyConnectorLocalTestPoliciesTest,
       ReusingUserDataDirAcrossChannelsRespectsChannelRestriction) {
  for (version_info::Channel disallowed_channel :
       {version_info::Channel::STABLE, version_info::Channel::BETA}) {
    SCOPED_TRACE(version_info::GetChannelString(disallowed_channel));
    local_state_.SetString(policy_prefs::kLocalTestPoliciesForNextStartup,
                           kLocalTestPolicies);

    CreateConnector(/*create_test_provider=*/true,
                    /*policy_test_page_enabled=*/std::nullopt,
                    disallowed_channel);
    EXPECT_FALSE(connector_->local_test_policy_provider());

    connector_->MaybeApplyLocalTestPolicies(&local_state_);
    ProcessPolicyUpdates();

    EXPECT_FALSE(local_state_.HasPrefPath(
        policy_prefs::kLocalTestPoliciesForNextStartup));
    ExpectAuthServerAllowlistPolicy("https://managed.example/");

    // Launching again on an allowed channel with the same `local_state_` must
    // not apply the previously cleared test policies.
    CreateConnector(/*create_test_provider=*/true,
                    /*policy_test_page_enabled=*/std::nullopt,
                    version_info::Channel::DEV);
    const auto* dev_test_provider = static_cast<const LocalTestPolicyProvider*>(
        connector_->local_test_policy_provider());
    ASSERT_TRUE(dev_test_provider);
    connector_->MaybeApplyLocalTestPolicies(&local_state_);
    ProcessPolicyUpdates();

    EXPECT_FALSE(dev_test_provider->is_active());
    ExpectAuthServerAllowlistPolicy("https://managed.example/");
  }
}

#if !BUILDFLAG(IS_CHROMEOS)
// HasMachineLevelPolicies() is not implemented on ChromeOS.
TEST(ChromeBrowserPolicyConnectorTest, HasMachineLevelPolicies) {
  base::test::TaskEnvironment env;
  MockConfigurationPolicyProvider provider;
  BrowserPolicyConnectorBase::SetPolicyProviderForTesting(&provider);

  ChromeBrowserPolicyConnector connector;
  EXPECT_FALSE(connector.HasMachineLevelPolicies());

  PolicyMap map;
  map.Set("test-policy", POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
          POLICY_SOURCE_PLATFORM, base::Value("hello"), nullptr);
  provider.UpdateChromePolicy(map);
  EXPECT_TRUE(connector.HasMachineLevelPolicies());
  BrowserPolicyConnectorBase::SetPolicyProviderForTesting(nullptr);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN)
namespace {

constexpr char kTestCachePrefName[] = "test.management_authority";

class TestManagementStatusProvider : public ManagementStatusProvider {
 public:
  TestManagementStatusProvider()
      : ManagementStatusProvider(kTestCachePrefName) {}

 protected:
  EnterpriseManagementAuthority FetchAuthority() override {
    return EnterpriseManagementAuthority::CLOUD_DOMAIN;
  }
};

}  // namespace

TEST(ChromeBrowserPolicyConnectorTest,
     RefreshManagementServiceCacheReloadsPlatformPoliciesOnChange) {
  base::test::TaskEnvironment env;
  TestingPrefServiceSimple prefs;
  prefs.registry()->RegisterIntegerPref(kTestCachePrefName,
                                        EnterpriseManagementAuthority::NONE);
  std::vector<std::unique_ptr<ManagementStatusProvider>> status_providers;
  status_providers.push_back(std::make_unique<TestManagementStatusProvider>());
  ManagementService management_service(std::move(status_providers));
  management_service.UsePrefServiceAsCache(&prefs);

  MockConfigurationPolicyProvider platform_provider;
  BrowserPolicyConnectorBase::SetPolicyProviderForTesting(&platform_provider);
  ChromeBrowserPolicyConnector connector;

  // Nothing is cached yet, so the refresh changes the trustworthiness.
  EXPECT_CALL(platform_provider, RefreshPolicies(testing::_));
  connector.RefreshManagementServiceCache(&management_service);
  env.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&platform_provider);

  // The trustworthiness doesn't change anymore.
  EXPECT_CALL(platform_provider, RefreshPolicies(testing::_)).Times(0);
  connector.RefreshManagementServiceCache(&management_service);
  env.RunUntilIdle();

  BrowserPolicyConnectorBase::SetPolicyProviderForTesting(nullptr);
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace policy
