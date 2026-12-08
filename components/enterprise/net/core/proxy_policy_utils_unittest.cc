// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/proxy_policy_utils.h"

#include "build/build_config.h"

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "components/enterprise/net/core/features.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/platform_management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "testing/gtest/include/gtest/gtest.h"
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

namespace enterprise_net {

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

namespace {

class ProxyPolicyUtilsTest : public testing::Test {
 protected:
  policy::ScopedManagementServiceOverrideForTesting
      scoped_management_service_override_{
          policy::PlatformManagementService::GetInstance(),
          policy::EnterpriseManagementAuthority::NONE};
};

TEST_F(ProxyPolicyUtilsTest, EnableProxyOverrideRulesForAllUsers_NotSet) {
  policy::PolicyMap policy_map;
  EXPECT_EQ(GetEnableProxyOverrideRulesForAllUsersState(policy_map),
            EnableProxyOverrideRulesForAllUsersState::kNotSet);
  EXPECT_FALSE(IsUnaffiliatedUserProxyPolicyAllowed(policy_map));
}

TEST_F(ProxyPolicyUtilsTest, EnableProxyOverrideRulesForAllUsers_Disabled) {
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(0), nullptr);
  EXPECT_EQ(GetEnableProxyOverrideRulesForAllUsersState(policy_map),
            EnableProxyOverrideRulesForAllUsersState::kDisabled);
  EXPECT_FALSE(IsUnaffiliatedUserProxyPolicyAllowed(policy_map));
}

TEST_F(ProxyPolicyUtilsTest, EnableProxyOverrideRulesForAllUsers_Enabled) {
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(1), nullptr);
  EXPECT_EQ(GetEnableProxyOverrideRulesForAllUsersState(policy_map),
            EnableProxyOverrideRulesForAllUsersState::kEnabled);
  EXPECT_TRUE(IsUnaffiliatedUserProxyPolicyAllowed(policy_map));
}

TEST_F(ProxyPolicyUtilsTest,
       EnableProxyOverrideRulesForAllUsers_UserScopeIgnored) {
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(1), nullptr);
  EXPECT_EQ(GetEnableProxyOverrideRulesForAllUsersState(policy_map),
            EnableProxyOverrideRulesForAllUsersState::kIgnored);
  EXPECT_FALSE(IsUnaffiliatedUserProxyPolicyAllowed(policy_map));
}

TEST_F(ProxyPolicyUtilsTest,
       EnableProxyOverrideRulesForAllUsers_RecommendedLevelIgnored) {
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_RECOMMENDED, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(1), nullptr);
  EXPECT_EQ(GetEnableProxyOverrideRulesForAllUsersState(policy_map),
            EnableProxyOverrideRulesForAllUsersState::kIgnored);
  EXPECT_FALSE(IsUnaffiliatedUserProxyPolicyAllowed(policy_map));
}

TEST_F(ProxyPolicyUtilsTest,
       EnableProxyOverrideRulesForAllUsers_NonIntegerIgnored) {
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value("1"), nullptr);
  EXPECT_EQ(GetEnableProxyOverrideRulesForAllUsersState(policy_map),
            EnableProxyOverrideRulesForAllUsersState::kIgnored);
  EXPECT_FALSE(IsUnaffiliatedUserProxyPolicyAllowed(policy_map));

  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(true), nullptr);
  EXPECT_EQ(GetEnableProxyOverrideRulesForAllUsersState(policy_map),
            EnableProxyOverrideRulesForAllUsersState::kIgnored);
  EXPECT_FALSE(IsUnaffiliatedUserProxyPolicyAllowed(policy_map));
}

TEST_F(ProxyPolicyUtilsTest,
       EnableProxyOverrideRulesForAllUsers_OutOfRangeIgnored) {
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(-1), nullptr);
  EXPECT_EQ(GetEnableProxyOverrideRulesForAllUsersState(policy_map),
            EnableProxyOverrideRulesForAllUsersState::kIgnored);
  EXPECT_FALSE(IsUnaffiliatedUserProxyPolicyAllowed(policy_map));

  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(2), nullptr);
  EXPECT_EQ(GetEnableProxyOverrideRulesForAllUsersState(policy_map),
            EnableProxyOverrideRulesForAllUsersState::kIgnored);
  EXPECT_FALSE(IsUnaffiliatedUserProxyPolicyAllowed(policy_map));
}

TEST_F(ProxyPolicyUtilsTest, DeviceManagementType_NoneAndCbcm) {
  policy::PolicyMap policy_map;
  EXPECT_EQ(GetDeviceManagementType(policy_map), DeviceManagementType::kNone);
  EXPECT_FALSE(IsDeviceManaged(policy_map));

  policy_map.SetDeviceAffiliationIds({"device_id"});
  EXPECT_EQ(GetDeviceManagementType(policy_map), DeviceManagementType::kCbcm);
  EXPECT_TRUE(IsDeviceManaged(policy_map));
}

TEST_F(ProxyPolicyUtilsTest, DeviceManagementType_PlatformEnforced) {
  base::test::ScopedFeatureList feature_list(
      kEnforceProxyAffiliationOnPlatformManagedDevices);
  policy::ScopedManagementServiceOverrideForTesting platform_managed(
      policy::PlatformManagementService::GetInstance(),
      policy::EnterpriseManagementAuthority::CLOUD);

  policy::PolicyMap policy_map;
  EXPECT_EQ(GetDeviceManagementType(policy_map),
            DeviceManagementType::kPlatform);
  EXPECT_TRUE(IsDeviceManaged(policy_map));

  policy_map.SetDeviceAffiliationIds({"device_id"});
  EXPECT_EQ(GetDeviceManagementType(policy_map),
            DeviceManagementType::kCbcmAndPlatform);
  EXPECT_TRUE(IsDeviceManaged(policy_map));
}

TEST_F(ProxyPolicyUtilsTest, DeviceManagementType_PlatformNotEnforced) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      kEnforceProxyAffiliationOnPlatformManagedDevices);
  policy::ScopedManagementServiceOverrideForTesting platform_managed(
      policy::PlatformManagementService::GetInstance(),
      policy::EnterpriseManagementAuthority::CLOUD);

  policy::PolicyMap policy_map;
  EXPECT_EQ(GetDeviceManagementType(policy_map),
            DeviceManagementType::kPlatformNotEnforced);
  EXPECT_FALSE(IsDeviceManaged(policy_map));

  policy_map.SetDeviceAffiliationIds({"device_id"});
  EXPECT_EQ(GetDeviceManagementType(policy_map), DeviceManagementType::kCbcm);
  EXPECT_TRUE(IsDeviceManaged(policy_map));
}

TEST_F(ProxyPolicyUtilsTest, DeviceManagementType_LowTrustPlatformIgnored) {
  base::test::ScopedFeatureList feature_list(
      kEnforceProxyAffiliationOnPlatformManagedDevices);
  policy::ScopedManagementServiceOverrideForTesting computer_local(
      policy::PlatformManagementService::GetInstance(),
      policy::EnterpriseManagementAuthority::COMPUTER_LOCAL);

  policy::PolicyMap policy_map;
  EXPECT_EQ(GetDeviceManagementType(policy_map), DeviceManagementType::kNone);
  EXPECT_FALSE(IsDeviceManaged(policy_map));
}

TEST_F(ProxyPolicyUtilsTest, DeviceManagementType_DefaultFeatureState) {
  policy::ScopedManagementServiceOverrideForTesting platform_managed(
      policy::PlatformManagementService::GetInstance(),
      policy::EnterpriseManagementAuthority::CLOUD);

  policy::PolicyMap policy_map;
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  EXPECT_EQ(GetDeviceManagementType(policy_map),
            DeviceManagementType::kPlatform);
  EXPECT_TRUE(IsDeviceManaged(policy_map));
#else
  EXPECT_EQ(GetDeviceManagementType(policy_map),
            DeviceManagementType::kPlatformNotEnforced);
  EXPECT_FALSE(IsDeviceManaged(policy_map));
#endif
}

}  // namespace

#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

}  // namespace enterprise_net
