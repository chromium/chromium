// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/connectors/core/connectors_internals_utils.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/strings/stringprintf.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/enterprise/browser/reporting/common_pref_names.h"
#include "components/enterprise/browser/reporting/report_request.h"
#include "components/enterprise/browser/reporting/report_type.h"
#include "components/enterprise/browser/reporting/report_util.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/device_trust/core/common_types.h"  // nogncheck
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENTERPRISE_PROXY)
#include "components/enterprise/net/core/mock_enterprise_proxy_service.h"
#include "components/policy/core/common/mock_policy_service.h"
#include "components/policy/core/common/policy_map.h"
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
#include "base/test/scoped_feature_list.h"
#include "components/enterprise/net/core/features.h"  // nogncheck
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/platform_management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
#endif

namespace enterprise_connectors::utils {

namespace {

#if BUILDFLAG(ENTERPRISE_PROXY)
using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;

base::DictValue CreatePvdPolicy(const std::string& pvd_id) {
  base::DictValue policy;
  policy.Set("pvd_id", pvd_id);
  return policy;
}

base::DictValue CreateFetchedConfig(const std::string& identifier) {
  base::DictValue config;
  config.Set("identifier", identifier);
  return config;
}
#endif  // BUILDFLAG(ENTERPRISE_PROXY)

class ConnectorsInternalsUtilsTest : public testing::Test {
 public:
  ConnectorsInternalsUtilsTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

 protected:
  base::test::TaskEnvironment task_environment_;
#if BUILDFLAG(ENTERPRISE_PROXY) &&                                    \
    (BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
     BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS))
  policy::ScopedManagementServiceOverrideForTesting management_override_{
      policy::PlatformManagementService::GetInstance(),
      policy::EnterpriseManagementAuthority::NONE};
#endif  // BUILDFLAG(ENTERPRISE_PROXY) && (BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) ||
        // BUILDFLAG(IS_IOS))
};

TEST_F(ConnectorsInternalsUtilsTest, GetStringFromTimestamp) {
  EXPECT_EQ(GetStringFromTimestamp(base::Time()), std::string());

  base::Time time = base::Time::FromSecondsSinceUnixEpoch(1700000000);
  EXPECT_FALSE(GetStringFromTimestamp(time).empty());
}

TEST_F(ConnectorsInternalsUtilsTest, ConvertPolicyLevelToString) {
  EXPECT_EQ(ConvertPolicyLevelToString(DTCPolicyLevel::kBrowser),
            kBrowserLevel);
  EXPECT_EQ(ConvertPolicyLevelToString(DTCPolicyLevel::kUser), kUserLevel);
}

TEST_F(ConnectorsInternalsUtilsTest, GetPolicyEnabledLevels_NullService) {
  EXPECT_TRUE(GetPolicyEnabledLevels(nullptr).empty());
}

TEST_F(ConnectorsInternalsUtilsTest, CreateUnsupportedDeviceTrustState) {
  auto state = CreateUnsupportedDeviceTrustState();
  ASSERT_TRUE(state);
  EXPECT_FALSE(state->is_enabled);
  EXPECT_TRUE(state->policy_enabled_levels.empty());
  ASSERT_TRUE(state->key_info);
  EXPECT_EQ(
      state->key_info->is_key_manager_initialized,
      connectors_internals::mojom::KeyManagerInitializedValue::UNSUPPORTED);
  EXPECT_TRUE(state->signals_json.empty());
  EXPECT_FALSE(state->consent_metadata);
}

TEST_F(ConnectorsInternalsUtilsTest, CreateDeviceTrustStateWithNoKey) {
  std::vector<std::string> levels = {"Browser"};
  std::string signals_json = "{\"test\": 1}";
  auto state = CreateDeviceTrustStateWithNoKey(
      /*is_device_trust_enabled=*/true, levels, signals_json,
      /*consent_metadata=*/nullptr);
  ASSERT_TRUE(state);
  EXPECT_TRUE(state->is_enabled);
  EXPECT_EQ(state->policy_enabled_levels, levels);
  ASSERT_TRUE(state->key_info);
  EXPECT_EQ(state->key_info->is_key_manager_initialized,
            connectors_internals::mojom::KeyManagerInitializedValue::NO_KEY);
  EXPECT_EQ(state->signals_json, signals_json);
  EXPECT_FALSE(state->consent_metadata);

  auto state_with_consent = CreateDeviceTrustStateWithNoKey(
      /*is_device_trust_enabled=*/true, levels, signals_json,
      connectors_internals::mojom::ConsentMetadata::New(
          /*can_collect_signals=*/true, /*consent_received=*/false));
  ASSERT_TRUE(state_with_consent);
  ASSERT_TRUE(state_with_consent->consent_metadata);
  EXPECT_TRUE(state_with_consent->consent_metadata->can_collect_signals);
  EXPECT_FALSE(state_with_consent->consent_metadata->consent_received);
}

TEST_F(ConnectorsInternalsUtilsTest, CreateSignalsReportingState_WithPrefs) {
  TestingPrefServiceSimple prefs;
  prefs.registry()->RegisterTimePref(
      enterprise_reporting::kLastSignalsUploadAttemptTimestamp, base::Time());
  prefs.registry()->RegisterTimePref(
      enterprise_reporting::kLastSignalsUploadSucceededTimestamp, base::Time());
  prefs.registry()->RegisterStringPref(
      enterprise_reporting::kLastSignalsUploadSucceededConfig, std::string());

  base::Time attempt_time = base::Time::FromSecondsSinceUnixEpoch(1700000000);
  base::Time success_time = base::Time::FromSecondsSinceUnixEpoch(1700000100);
  prefs.SetTime(enterprise_reporting::kLastSignalsUploadAttemptTimestamp,
                attempt_time);
  prefs.SetTime(enterprise_reporting::kLastSignalsUploadSucceededTimestamp,
                success_time);
  prefs.SetString(enterprise_reporting::kLastSignalsUploadSucceededConfig,
                  "test_config");

  auto state =
      CreateSignalsReportingState(&prefs, /*report_scheduler=*/nullptr,
                                  /*can_collect_all_signals=*/true,
                                  /*error_info=*/"Scheduler not ready");

  ASSERT_TRUE(state);
  ASSERT_TRUE(state->error_info.has_value());
  EXPECT_EQ(*state->error_info, "Scheduler not ready");
  EXPECT_FALSE(state->status_report_enabled);
  EXPECT_FALSE(state->signals_report_enabled);
  EXPECT_TRUE(state->can_collect_all_fields);
  EXPECT_EQ(state->last_signals_upload_config, "test_config");
  EXPECT_FALSE(state->last_upload_attempt_timestamp.empty());
  EXPECT_FALSE(state->last_upload_success_timestamp.empty());

  // Without a scheduler, there are no uploaded signals to show.
  EXPECT_FALSE(state->signals);
}

TEST_F(ConnectorsInternalsUtilsTest, ProcessReportGenerationResult_Success) {
  auto request = std::make_unique<enterprise_reporting::ReportRequest>(
      enterprise_reporting::ReportType::kProfileReport);
  auto* profile_info = request->GetChromeProfileReportRequest()
                           .mutable_browser_report()
                           ->add_chrome_user_profile_infos();
  profile_info->mutable_profile_signals_report();
  profile_info->add_chrome_policies()->set_name("Policy");

  enterprise_reporting::ReportRequestQueue queue;
  queue.push(std::move(request));
  auto [error_info, signals] =
      ProcessReportGenerationResult(base::ok(std::move(queue)));

  EXPECT_FALSE(error_info.has_value());
  ASSERT_TRUE(signals.has_value());
  EXPECT_EQ(signals->FindInt("certificates_count"), 0);
  EXPECT_EQ(signals->FindStr("chrome_policies"),
            "[1 policy collected but omitted for readability]");
}

TEST_F(ConnectorsInternalsUtilsTest, ProcessReportGenerationResult_Error) {
  auto result = base::unexpected(
      enterprise_reporting::ReportGenerationError::kProfileEmptyReport);
  auto [error_info, signals] = ProcessReportGenerationResult(std::move(result));

  ASSERT_TRUE(error_info.has_value());
  EXPECT_EQ(*error_info,
            base::StringPrintf(
                "Report generation failed with error code: %d",
                static_cast<int>(enterprise_reporting::ReportGenerationError::
                                     kProfileEmptyReport)));
  EXPECT_FALSE(signals.has_value());
}

TEST_F(ConnectorsInternalsUtilsTest, ProcessReportGenerationResult_EmptyQueue) {
  enterprise_reporting::ReportRequestQueue queue;
  auto result = base::ok(std::move(queue));
  auto [error_info, signals] = ProcessReportGenerationResult(std::move(result));

  ASSERT_TRUE(error_info.has_value());
  EXPECT_EQ(*error_info, "Report generator returned an empty queue.");
  EXPECT_FALSE(signals.has_value());
}

#if BUILDFLAG(ENTERPRISE_PROXY)
TEST_F(ConnectorsInternalsUtilsTest, GetProvisioningDomainState_NullService) {
  auto state = GetProvisioningDomainState(nullptr);
  EXPECT_TRUE(state->pvd_configs.empty());
  EXPECT_FALSE(state->affiliation_info);
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(ConnectorsInternalsUtilsTest,
       GetProvisioningDomainState_AffiliationInfoNullOnChromeOS) {
  policy::PolicyMap policy_map;
  NiceMock<policy::MockPolicyService> policy_service;
  ON_CALL(policy_service, GetPolicies(_)).WillByDefault(ReturnRef(policy_map));

  auto state = GetProvisioningDomainState(nullptr, &policy_service);
  EXPECT_TRUE(state->pvd_configs.empty());
  EXPECT_FALSE(state->affiliation_info);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
TEST_F(ConnectorsInternalsUtilsTest,
       GetProvisioningDomainState_AffiliationNotConfigured) {
  policy::PolicyMap policy_map;
  NiceMock<policy::MockPolicyService> policy_service;
  ON_CALL(policy_service, GetPolicies(_)).WillByDefault(ReturnRef(policy_map));

  auto state = GetProvisioningDomainState(nullptr, &policy_service);
  EXPECT_TRUE(state->pvd_configs.empty());
  ASSERT_TRUE(state->affiliation_info);
  EXPECT_EQ(state->affiliation_info->device_management_type,
            connectors_internals::mojom::DeviceManagementType::kNone);
  EXPECT_FALSE(state->affiliation_info->is_user_affiliated);
  EXPECT_EQ(state->affiliation_info->enable_proxy_override_rules_for_all_users,
            connectors_internals::mojom::
                EnableProxyOverrideRulesForAllUsersState::kNotSet);
  EXPECT_EQ(
      state->affiliation_info->policy_scope,
      connectors_internals::mojom::ProvisioningDomainPolicyScope::kNotSet);
  EXPECT_EQ(state->affiliation_info->effective_status,
            connectors_internals::mojom::ProvisioningDomainPolicyStatus::
                kNotConfigured);
}

TEST_F(ConnectorsInternalsUtilsTest,
       GetProvisioningDomainState_RecommendedPvdPolicyIgnored) {
  policy::PolicyMap policy_map;
  policy_map.SetDeviceAffiliationIds({"device_id"});
  policy_map.SetUserAffiliationIds({"other_user_id"});
  base::ListValue pvd_list;
  pvd_list.Append(CreatePvdPolicy("domain1.example.com"));
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_RECOMMENDED, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(std::move(pvd_list)),
                 nullptr);

  NiceMock<policy::MockPolicyService> policy_service;
  ON_CALL(policy_service, GetPolicies(_)).WillByDefault(ReturnRef(policy_map));

  auto state = GetProvisioningDomainState(nullptr, &policy_service);
  ASSERT_TRUE(state->affiliation_info);
  EXPECT_EQ(
      state->affiliation_info->policy_scope,
      connectors_internals::mojom::ProvisioningDomainPolicyScope::kNotSet);
  EXPECT_EQ(state->affiliation_info->effective_status,
            connectors_internals::mojom::ProvisioningDomainPolicyStatus::
                kNotConfigured);
}

TEST_F(ConnectorsInternalsUtilsTest,
       GetProvisioningDomainState_CbcmBlockedUnaffiliatedUser) {
  policy::PolicyMap policy_map;
  policy_map.SetDeviceAffiliationIds({"device_id"});
  policy_map.SetUserAffiliationIds({"other_user_id"});
  base::ListValue pvd_list;
  pvd_list.Append(CreatePvdPolicy("domain1.example.com"));
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(std::move(pvd_list)),
                 nullptr);

  NiceMock<policy::MockPolicyService> policy_service;
  ON_CALL(policy_service, GetPolicies(_)).WillByDefault(ReturnRef(policy_map));

  auto state = GetProvisioningDomainState(nullptr, &policy_service);
  ASSERT_TRUE(state->affiliation_info);
  EXPECT_EQ(state->affiliation_info->device_management_type,
            connectors_internals::mojom::DeviceManagementType::kCbcm);
  EXPECT_FALSE(state->affiliation_info->is_user_affiliated);
  EXPECT_EQ(state->affiliation_info->enable_proxy_override_rules_for_all_users,
            connectors_internals::mojom::
                EnableProxyOverrideRulesForAllUsersState::kNotSet);
  EXPECT_EQ(state->affiliation_info->policy_scope,
            connectors_internals::mojom::ProvisioningDomainPolicyScope::kUser);
  EXPECT_EQ(state->affiliation_info->effective_status,
            connectors_internals::mojom::ProvisioningDomainPolicyStatus::
                kBlockedUnaffiliatedUser);
}

TEST_F(ConnectorsInternalsUtilsTest,
       GetProvisioningDomainState_EnableProxyOverrideRulesForAllUsers) {
  policy::PolicyMap policy_map;
  policy_map.SetDeviceAffiliationIds({"device_id"});
  policy_map.SetUserAffiliationIds({"other_user_id"});
  base::ListValue pvd_list;
  pvd_list.Append(CreatePvdPolicy("domain1.example.com"));
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(std::move(pvd_list)),
                 nullptr);

  NiceMock<policy::MockPolicyService> policy_service;
  ON_CALL(policy_service, GetPolicies(_)).WillByDefault(ReturnRef(policy_map));

  // Machine-scoped value 1 -> kEnabled, policy allowed.
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(1), nullptr);
  auto state = GetProvisioningDomainState(nullptr, &policy_service);
  ASSERT_TRUE(state->affiliation_info);
  EXPECT_EQ(state->affiliation_info->enable_proxy_override_rules_for_all_users,
            connectors_internals::mojom::
                EnableProxyOverrideRulesForAllUsersState::kEnabled);
  EXPECT_EQ(
      state->affiliation_info->effective_status,
      connectors_internals::mojom::ProvisioningDomainPolicyStatus::kAllowed);

  // Machine-scoped value 0 -> kDisabled, policy blocked.
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(0), nullptr);
  state = GetProvisioningDomainState(nullptr, &policy_service);
  ASSERT_TRUE(state->affiliation_info);
  EXPECT_EQ(state->affiliation_info->enable_proxy_override_rules_for_all_users,
            connectors_internals::mojom::
                EnableProxyOverrideRulesForAllUsersState::kDisabled);
  EXPECT_EQ(state->affiliation_info->effective_status,
            connectors_internals::mojom::ProvisioningDomainPolicyStatus::
                kBlockedUnaffiliatedUser);

  // User-scoped value 1 -> kIgnored, policy blocked.
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(1), nullptr);
  state = GetProvisioningDomainState(nullptr, &policy_service);
  ASSERT_TRUE(state->affiliation_info);
  EXPECT_EQ(state->affiliation_info->enable_proxy_override_rules_for_all_users,
            connectors_internals::mojom::
                EnableProxyOverrideRulesForAllUsersState::kIgnored);
  EXPECT_EQ(state->affiliation_info->effective_status,
            connectors_internals::mojom::ProvisioningDomainPolicyStatus::
                kBlockedUnaffiliatedUser);

  // Machine-scoped out-of-range value 2 -> kIgnored, policy blocked.
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(2), nullptr);
  state = GetProvisioningDomainState(nullptr, &policy_service);
  ASSERT_TRUE(state->affiliation_info);
  EXPECT_EQ(state->affiliation_info->enable_proxy_override_rules_for_all_users,
            connectors_internals::mojom::
                EnableProxyOverrideRulesForAllUsersState::kIgnored);
  EXPECT_EQ(state->affiliation_info->effective_status,
            connectors_internals::mojom::ProvisioningDomainPolicyStatus::
                kBlockedUnaffiliatedUser);

  // Machine-scoped recommended level value 1 -> kIgnored, mandatory policy
  // blocked.
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_RECOMMENDED, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(1), nullptr);
  state = GetProvisioningDomainState(nullptr, &policy_service);
  ASSERT_TRUE(state->affiliation_info);
  EXPECT_EQ(state->affiliation_info->enable_proxy_override_rules_for_all_users,
            connectors_internals::mojom::
                EnableProxyOverrideRulesForAllUsersState::kIgnored);
  EXPECT_EQ(state->affiliation_info->effective_status,
            connectors_internals::mojom::ProvisioningDomainPolicyStatus::
                kBlockedUnaffiliatedUser);

  // Machine-scoped non-integer value -> kIgnored, policy blocked.
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value("1"), nullptr);
  state = GetProvisioningDomainState(nullptr, &policy_service);
  ASSERT_TRUE(state->affiliation_info);
  EXPECT_EQ(state->affiliation_info->enable_proxy_override_rules_for_all_users,
            connectors_internals::mojom::
                EnableProxyOverrideRulesForAllUsersState::kIgnored);
  EXPECT_EQ(state->affiliation_info->effective_status,
            connectors_internals::mojom::ProvisioningDomainPolicyStatus::
                kBlockedUnaffiliatedUser);
}

TEST_F(ConnectorsInternalsUtilsTest,
       GetProvisioningDomainState_AffiliatedUserAndMachineScope) {
  policy::PolicyMap policy_map;
  policy_map.SetDeviceAffiliationIds({"shared_id"});
  policy_map.SetUserAffiliationIds({"shared_id"});
  base::ListValue pvd_list;
  pvd_list.Append(CreatePvdPolicy("domain1.example.com"));
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(pvd_list.Clone()),
                 nullptr);

  NiceMock<policy::MockPolicyService> policy_service;
  ON_CALL(policy_service, GetPolicies(_)).WillByDefault(ReturnRef(policy_map));

  // Affiliated user at user scope is allowed.
  auto state = GetProvisioningDomainState(nullptr, &policy_service);
  ASSERT_TRUE(state->affiliation_info);
  EXPECT_TRUE(state->affiliation_info->is_user_affiliated);
  EXPECT_EQ(state->affiliation_info->policy_scope,
            connectors_internals::mojom::ProvisioningDomainPolicyScope::kUser);
  EXPECT_EQ(
      state->affiliation_info->effective_status,
      connectors_internals::mojom::ProvisioningDomainPolicyStatus::kAllowed);

  // Unaffiliated user with machine-scoped policy is allowed.
  policy_map.SetUserAffiliationIds({"other_user_id"});
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(std::move(pvd_list)),
                 nullptr);
  state = GetProvisioningDomainState(nullptr, &policy_service);
  ASSERT_TRUE(state->affiliation_info);
  EXPECT_FALSE(state->affiliation_info->is_user_affiliated);
  EXPECT_EQ(
      state->affiliation_info->policy_scope,
      connectors_internals::mojom::ProvisioningDomainPolicyScope::kMachine);
  EXPECT_EQ(
      state->affiliation_info->effective_status,
      connectors_internals::mojom::ProvisioningDomainPolicyStatus::kAllowed);
}

TEST_F(ConnectorsInternalsUtilsTest,
       GetProvisioningDomainState_PlatformManagement) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      policy::PlatformManagementService::GetInstance(),
      policy::EnterpriseManagementAuthority::CLOUD);
  policy::PolicyMap policy_map;
  policy_map.SetUserAffiliationIds({"user_id"});
  base::ListValue pvd_list;
  pvd_list.Append(CreatePvdPolicy("domain1.example.com"));
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(std::move(pvd_list)),
                 nullptr);

  NiceMock<policy::MockPolicyService> policy_service;
  ON_CALL(policy_service, GetPolicies(_)).WillByDefault(ReturnRef(policy_map));

  // Feature enabled: platform management alone enforces affiliation.
  {
    base::test::ScopedFeatureList feature_list(
        enterprise_net::kEnforceProxyAffiliationOnPlatformManagedDevices);
    auto state = GetProvisioningDomainState(nullptr, &policy_service);
    ASSERT_TRUE(state->affiliation_info);
    EXPECT_EQ(state->affiliation_info->device_management_type,
              connectors_internals::mojom::DeviceManagementType::kPlatform);
    EXPECT_EQ(state->affiliation_info->effective_status,
              connectors_internals::mojom::ProvisioningDomainPolicyStatus::
                  kBlockedUnaffiliatedUser);

    // Combined CBCM + Platform/EMM.
    policy_map.SetDeviceAffiliationIds({"device_id"});
    state = GetProvisioningDomainState(nullptr, &policy_service);
    ASSERT_TRUE(state->affiliation_info);
    EXPECT_EQ(
        state->affiliation_info->device_management_type,
        connectors_internals::mojom::DeviceManagementType::kCbcmAndPlatform);
    EXPECT_EQ(state->affiliation_info->effective_status,
              connectors_internals::mojom::ProvisioningDomainPolicyStatus::
                  kBlockedUnaffiliatedUser);
  }

  // Feature disabled: platform management does not enforce affiliation unless
  // CBCM device affiliation IDs are also present.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        enterprise_net::kEnforceProxyAffiliationOnPlatformManagedDevices);

    policy_map.SetDeviceAffiliationIds({});
    auto state = GetProvisioningDomainState(nullptr, &policy_service);
    ASSERT_TRUE(state->affiliation_info);
    EXPECT_EQ(state->affiliation_info->device_management_type,
              connectors_internals::mojom::DeviceManagementType::
                  kPlatformNotEnforced);
    EXPECT_EQ(
        state->affiliation_info->effective_status,
        connectors_internals::mojom::ProvisioningDomainPolicyStatus::kAllowed);

    policy_map.SetDeviceAffiliationIds({"device_id"});
    state = GetProvisioningDomainState(nullptr, &policy_service);
    ASSERT_TRUE(state->affiliation_info);
    EXPECT_EQ(state->affiliation_info->device_management_type,
              connectors_internals::mojom::DeviceManagementType::kCbcm);
    EXPECT_EQ(state->affiliation_info->effective_status,
              connectors_internals::mojom::ProvisioningDomainPolicyStatus::
                  kBlockedUnaffiliatedUser);
  }
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

TEST_F(ConnectorsInternalsUtilsTest, GetProvisioningDomainState_Success) {
  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;

  const char kDebugInfo[] = R"({
    "domains": [
      {
        "policy": {
          "pvd_id": "domain1.example.com",
          "endpoints": [
            {"url": "https://proxy1.example.com", "weight": 100}
          ]
        },
        "fetched_config": {
          "identifier": "domain1.example.com",
          "expires": "Wed, 21 Oct 2026 07:28:00 GMT",
          "routes": ["route1", "route2"]
        }
      }
    ]
  })";

  std::optional<base::DictValue> debug_info =
      base::JSONReader::ReadDict(kDebugInfo, base::JSON_PARSE_RFC);
  ASSERT_TRUE(debug_info.has_value());

  EXPECT_CALL(mock_service, GetDebugInfo())
      .WillOnce(Return(std::move(debug_info).value()));

  auto state = GetProvisioningDomainState(&mock_service);

  ASSERT_EQ(state->pvd_configs.size(), 1u);
  EXPECT_EQ(state->pvd_configs[0]->pvd_id, "domain1.example.com");
  ASSERT_TRUE(state->pvd_configs[0]->expiration_time.has_value());
  base::Time expected_time;
  ASSERT_TRUE(
      base::Time::FromString("Wed, 21 Oct 2026 07:28:00 GMT", &expected_time));
  EXPECT_EQ(state->pvd_configs[0]->expiration_time.value(), expected_time);
}

TEST_F(ConnectorsInternalsUtilsTest,
       GetProvisioningDomainState_IncludesLastFailure) {
  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;

  const char kDebugInfo[] = R"({
    "domains": [
      {
        "policy": {
          "pvd_id": "domain1.example.com"
        },
        "fetched_config": {
          "identifier": "domain1.example.com",
          "state": "FailedTransient"
        },
        "last_failure": {
          "failure_reason": "HttpError",
          "http_response_code": 503
        }
      }
    ]
  })";

  std::optional<base::DictValue> debug_info =
      base::JSONReader::ReadDict(kDebugInfo, base::JSON_PARSE_RFC);
  ASSERT_TRUE(debug_info.has_value());

  EXPECT_CALL(mock_service, GetDebugInfo())
      .WillOnce(Return(std::move(debug_info).value()));

  auto state = GetProvisioningDomainState(&mock_service);

  ASSERT_EQ(state->pvd_configs.size(), 1u);
  EXPECT_EQ(state->pvd_configs[0]->pvd_id, "domain1.example.com");

  std::optional<base::DictValue> routes_dict = base::JSONReader::ReadDict(
      state->pvd_configs[0]->routes_json, base::JSON_PARSE_RFC);
  ASSERT_TRUE(routes_dict.has_value());
  EXPECT_EQ(routes_dict->FindStr("state"), "FailedTransient");
  EXPECT_EQ(routes_dict->FindStrByDottedPath("last_failure.failure_reason"),
            "HttpError");
  EXPECT_EQ(routes_dict->FindIntByDottedPath("last_failure.http_response_code"),
            503);
}

TEST_F(ConnectorsInternalsUtilsTest, GetProvisioningDomainState_EdgeCases) {
  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  base::DictValue debug_info;
  base::ListValue domains;

  // Non-dict entry (should be skipped)
  domains.Append("not a dict");

  // No policy.pvd_id, fallback to fetched_config.identifier
  base::DictValue domain2;
  domain2.Set("fetched_config", CreateFetchedConfig("fallback_id_2"));
  domains.Append(std::move(domain2));

  // Empty policy.pvd_id, fallback to fetched_config.identifier
  base::DictValue domain3;
  domain3.Set("policy", CreatePvdPolicy(""));
  domain3.Set("fetched_config", CreateFetchedConfig("fallback_id_3"));
  domains.Append(std::move(domain3));

  // Neither available
  base::DictValue domain4;
  domains.Append(std::move(domain4));

  // Both available, prefers policy.pvd_id
  base::DictValue domain5;
  domain5.Set("policy", CreatePvdPolicy("preferred_id"));
  domain5.Set("fetched_config", CreateFetchedConfig("ignored_id"));
  domains.Append(std::move(domain5));

  debug_info.Set("domains", std::move(domains));

  EXPECT_CALL(mock_service, GetDebugInfo())
      .WillOnce(Return(std::move(debug_info)));

  auto state = GetProvisioningDomainState(&mock_service);

  ASSERT_EQ(state->pvd_configs.size(), 4u);
  EXPECT_EQ(state->pvd_configs[0]->pvd_id, "fallback_id_2");
  EXPECT_EQ(state->pvd_configs[1]->pvd_id, "fallback_id_3");
  EXPECT_EQ(state->pvd_configs[2]->pvd_id, "");
  EXPECT_EQ(state->pvd_configs[3]->pvd_id, "preferred_id");
}
#endif  // BUILDFLAG(ENTERPRISE_PROXY)

}  // namespace

}  // namespace enterprise_connectors::utils
