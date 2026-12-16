// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/policy_utils.h"

#include <string>

#include "base/values.h"
#include "build/build_config.h"
#include "components/policy/core/common/mock_policy_service.h"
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

namespace policy::utils {
namespace {

// Tests that `IsPolicyTestingEnabled()` allows Canary, Dev, Default, and iOS
// Beta channels, and blocks Stable (and non-iOS Beta) even in debug builds.
TEST(PolicyUtilsTest, IsPolicyTestingEnabledChannelGating) {
  TestingPrefServiceSimple prefs;
  prefs.registry()->RegisterBooleanPref(policy_prefs::kPolicyTestPageEnabled,
                                        true);

  for (version_info::Channel channel :
       {version_info::Channel::CANARY, version_info::Channel::DEV,
        version_info::Channel::DEFAULT}) {
    SCOPED_TRACE(version_info::GetChannelString(channel));
    EXPECT_TRUE(IsPolicyTestingEnabled(/*pref_service=*/nullptr, channel));
    EXPECT_TRUE(IsPolicyTestingEnabled(&prefs, channel));
  }

  EXPECT_FALSE(IsPolicyTestingEnabled(/*pref_service=*/nullptr,
                                      version_info::Channel::STABLE));
  EXPECT_FALSE(IsPolicyTestingEnabled(&prefs, version_info::Channel::STABLE));

  EXPECT_EQ(static_cast<bool>(BUILDFLAG(IS_IOS)),
            IsPolicyTestingEnabled(/*pref_service=*/nullptr,
                                   version_info::Channel::BETA));
  EXPECT_EQ(static_cast<bool>(BUILDFLAG(IS_IOS)),
            IsPolicyTestingEnabled(&prefs, version_info::Channel::BETA));
}

// Tests that `IsPolicyTestPageDisabledByPolicy()` returns true only when
// `PolicyTestPageEnabled` is explicitly set to false in Chrome policies.
TEST(PolicyUtilsTest, IsPolicyTestPageDisabledByPolicy) {
  PolicyMap chrome_policies;
  testing::NiceMock<MockPolicyService> policy_service;
  ON_CALL(policy_service,
          GetPolicies(PolicyNamespace(POLICY_DOMAIN_CHROME, std::string())))
      .WillByDefault(testing::ReturnRef(chrome_policies));

  EXPECT_FALSE(IsPolicyTestPageDisabledByPolicy(policy_service));

  chrome_policies.Set(key::kPolicyTestPageEnabled, POLICY_LEVEL_MANDATORY,
                      POLICY_SCOPE_MACHINE, POLICY_SOURCE_PLATFORM,
                      base::Value(true), nullptr);
  EXPECT_FALSE(IsPolicyTestPageDisabledByPolicy(policy_service));

  chrome_policies.Set(key::kPolicyTestPageEnabled, POLICY_LEVEL_MANDATORY,
                      POLICY_SCOPE_MACHINE, POLICY_SOURCE_PLATFORM,
                      base::Value(false), nullptr);
  EXPECT_TRUE(IsPolicyTestPageDisabledByPolicy(policy_service));
}

}  // namespace
}  // namespace policy::utils
