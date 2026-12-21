// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/policy/browser_signin_policy_handler.h"

#include <memory>
#include <string>
#include <utility>

#include "base/test/metrics/histogram_tester.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/common/pref_names.h"
#include "components/policy/core/browser/policy_error_map.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/core/common/schema.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_value_map.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace policy {

class BrowserSigninPolicyHandlerTest : public testing::Test {
 protected:
  BrowserSigninPolicyHandler handler_{Schema()};
  PolicyMap policies_;
  PolicyErrorMap errors_;
  PrefValueMap prefs_;
  base::HistogramTester histogram_tester_;
};

TEST_F(BrowserSigninPolicyHandlerTest, UserScopeDisabledLogsMetric) {
  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                POLICY_SOURCE_CLOUD,
                base::Value(static_cast<int>(BrowserSigninMode::kDisabled)),
                nullptr);
  handler_.ApplyPolicySettings(policies_, &prefs_);

  histogram_tester_.ExpectUniqueSample(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue",
      BrowserSigninMode::kDisabled, 1);
}

TEST_F(BrowserSigninPolicyHandlerTest, UserScopeEnabledLogsMetric) {
  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                POLICY_SOURCE_CLOUD,
                base::Value(static_cast<int>(BrowserSigninMode::kEnabled)),
                nullptr);
  handler_.ApplyPolicySettings(policies_, &prefs_);

  histogram_tester_.ExpectUniqueSample(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue",
      BrowserSigninMode::kEnabled, 1);
}

TEST_F(BrowserSigninPolicyHandlerTest, UserScopeForcedLogsMetric) {
  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                POLICY_SOURCE_CLOUD,
                base::Value(static_cast<int>(BrowserSigninMode::kForced)),
                nullptr);
  handler_.ApplyPolicySettings(policies_, &prefs_);

  histogram_tester_.ExpectUniqueSample(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue",
      BrowserSigninMode::kForced, 1);
}

TEST_F(BrowserSigninPolicyHandlerTest, MachineScopeDoesNotLogMetric) {
  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY,
                POLICY_SCOPE_MACHINE, POLICY_SOURCE_PLATFORM,
                base::Value(static_cast<int>(BrowserSigninMode::kDisabled)),
                nullptr);
  handler_.ApplyPolicySettings(policies_, &prefs_);

  histogram_tester_.ExpectTotalCount(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue", 0);
}

TEST_F(BrowserSigninPolicyHandlerTest, EmptyPolicyDoesNotLogMetric) {
  handler_.ApplyPolicySettings(policies_, &prefs_);

  histogram_tester_.ExpectTotalCount(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue", 0);
}

TEST_F(BrowserSigninPolicyHandlerTest,
       UserScopeRepeatedApplyDoesNotOvercountMetric) {
  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                POLICY_SOURCE_CLOUD,
                base::Value(static_cast<int>(BrowserSigninMode::kDisabled)),
                nullptr);
  handler_.ApplyPolicySettings(policies_, &prefs_);
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue",
      BrowserSigninMode::kDisabled, 1);

  // Periodic policy refresh with same value should not record again.
  handler_.ApplyPolicySettings(policies_, &prefs_);
  histogram_tester_.ExpectTotalCount(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue", 1);

  // Changing the policy value should record the new value.
  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                POLICY_SOURCE_CLOUD,
                base::Value(static_cast<int>(BrowserSigninMode::kEnabled)),
                nullptr);
  handler_.ApplyPolicySettings(policies_, &prefs_);
  histogram_tester_.ExpectTotalCount(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue", 2);
  histogram_tester_.ExpectBucketCount(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue",
      BrowserSigninMode::kEnabled, 1);

  // Refreshing again with kEnabled should not record again.
  handler_.ApplyPolicySettings(policies_, &prefs_);
  histogram_tester_.ExpectTotalCount(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue", 2);

  // Switching to a platform user policy resets deduplication without
  // recording a sample, so returning to cloud user records again.
  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                POLICY_SOURCE_PLATFORM,
                base::Value(std::to_underlying(BrowserSigninMode::kEnabled)),
                /*external_data_fetcher=*/nullptr);
  handler_.ApplyPolicySettings(policies_, &prefs_);
  histogram_tester_.ExpectTotalCount(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue", 2);

  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                POLICY_SOURCE_CLOUD,
                base::Value(std::to_underlying(BrowserSigninMode::kEnabled)),
                /*external_data_fetcher=*/nullptr);
  handler_.ApplyPolicySettings(policies_, &prefs_);
  histogram_tester_.ExpectTotalCount(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue", 3);
  histogram_tester_.ExpectBucketCount(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue",
      BrowserSigninMode::kEnabled, 2);
}

TEST_F(BrowserSigninPolicyHandlerTest, UserScopeAddsWarning) {
  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                POLICY_SOURCE_CLOUD,
                base::Value(static_cast<int>(BrowserSigninMode::kDisabled)),
                nullptr);
  EXPECT_TRUE(handler_.CheckPolicySettings(policies_, &errors_));
  EXPECT_TRUE(errors_.HasError(key::kBrowserSignin));
  EXPECT_FALSE(errors_.HasFatalError(key::kBrowserSignin));
}

TEST_F(BrowserSigninPolicyHandlerTest, MachineScopeDoesNotAddWarning) {
  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY,
                POLICY_SCOPE_MACHINE, POLICY_SOURCE_PLATFORM,
                base::Value(static_cast<int>(BrowserSigninMode::kDisabled)),
                nullptr);
  EXPECT_TRUE(handler_.CheckPolicySettings(policies_, &errors_));
  EXPECT_FALSE(errors_.HasError(key::kBrowserSignin));
}

TEST_F(BrowserSigninPolicyHandlerTest,
       ApplyPolicySettingsStillAppliesWhenWarningPresent) {
  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                POLICY_SOURCE_CLOUD,
                base::Value(static_cast<int>(BrowserSigninMode::kDisabled)),
                nullptr);
  EXPECT_TRUE(handler_.CheckPolicySettings(policies_, &errors_));
  EXPECT_FALSE(errors_.HasFatalError(key::kBrowserSignin));

  handler_.ApplyPolicySettings(policies_, &prefs_);
  const base::Value* value = nullptr;
  EXPECT_TRUE(prefs_.GetValue(BUILDFLAG(IS_ANDROID)
                                  ? prefs::kSigninAllowed
                                  : prefs::kSigninAllowedOnNextStartup,
                              &value));
  ASSERT_TRUE(value);
  EXPECT_FALSE(value->GetBool());
}

TEST_F(BrowserSigninPolicyHandlerTest, UserScopeInvalidValueDoesNotAddWarning) {
  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                POLICY_SOURCE_CLOUD, base::Value(99), nullptr);
  EXPECT_FALSE(handler_.CheckPolicySettings(policies_, &errors_));
  EXPECT_TRUE(errors_.HasFatalError(key::kBrowserSignin));
}

struct NonCloudUserPolicyTestCase {
  std::string test_name;
  PolicyScope scope;
  PolicySource source;
  BrowserSigninMode mode;
};

class BrowserSigninPolicyHandlerNonCloudUserScopeTest
    : public BrowserSigninPolicyHandlerTest,
      public testing::WithParamInterface<NonCloudUserPolicyTestCase> {
 protected:
  PolicyScope policy_scope() const { return GetParam().scope; }
  PolicySource policy_source() const { return GetParam().source; }
  BrowserSigninMode policy_mode() const { return GetParam().mode; }
};

TEST_P(BrowserSigninPolicyHandlerNonCloudUserScopeTest,
       DoesNotAddWarningOrLogMetric) {
  policies_.Set(key::kBrowserSignin, POLICY_LEVEL_MANDATORY, policy_scope(),
                policy_source(), base::Value(std::to_underlying(policy_mode())),
                /*external_data_fetcher=*/nullptr);

  EXPECT_TRUE(handler_.CheckPolicySettings(policies_, &errors_));
  EXPECT_FALSE(errors_.HasError(key::kBrowserSignin));

  handler_.ApplyPolicySettings(policies_, &prefs_);
  histogram_tester_.ExpectTotalCount(
      "Enterprise.BrowserSignin.CloudUserScope.PolicyValue", 0);

  // Guard against `ApplyPolicySettings` returning early without touching prefs.
  bool signin_allowed = false;
  EXPECT_TRUE(prefs_.GetBoolean(BUILDFLAG(IS_ANDROID)
                                    ? prefs::kSigninAllowed
                                    : prefs::kSigninAllowedOnNextStartup,
                                &signin_allowed));
  EXPECT_EQ(policy_mode() != BrowserSigninMode::kDisabled, signin_allowed);

  if (policy_mode() == BrowserSigninMode::kForced) {
#if !BUILDFLAG(IS_CHROMEOS)
    bool force_browser_signin = false;
    EXPECT_TRUE(
        prefs_.GetBoolean(prefs::kForceBrowserSignin, &force_browser_signin));
    EXPECT_TRUE(force_browser_signin);
#endif
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    BrowserSigninPolicyHandlerNonCloudUserScopeTest,
    testing::Values(
        NonCloudUserPolicyTestCase{
            .test_name = "PlatformUserScope",
            .scope = POLICY_SCOPE_USER,
            .source = POLICY_SOURCE_PLATFORM,
            .mode = BrowserSigninMode::kForced,
        },
        NonCloudUserPolicyTestCase{
            .test_name = "MachineCloudScope",
            .scope = POLICY_SCOPE_MACHINE,
            .source = POLICY_SOURCE_CLOUD,
            .mode = BrowserSigninMode::kDisabled,
        }),
    [](const testing::TestParamInfo<NonCloudUserPolicyTestCase>& info) {
      return info.param.test_name;
    });

}  // namespace policy
