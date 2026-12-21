// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/test/run_until.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/performance_manager/policies/memory_saver_mode_policy.h"
#include "chrome/browser/performance_manager/policies/page_discarding_helper.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_performance_tuning_manager.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/performance_manager/public/decorators/process_metrics_decorator.h"
#endif

namespace policy {

class HighEfficiencyModeEnabledPolicyBrowserTest : public PolicyTest {
 protected:
  void SetHighEfficiencyModeEnabledPolicy(std::optional<bool> enabled) {
    PolicyMap policies;
    if (enabled.has_value()) {
      policies.Set(key::kHighEfficiencyModeEnabled, POLICY_LEVEL_MANDATORY,
                   POLICY_SCOPE_MACHINE, POLICY_SOURCE_CLOUD,
                   base::Value(*enabled), nullptr);
    }
    UpdateProviderPolicy(policies);
  }
};

IN_PROC_BROWSER_TEST_F(HighEfficiencyModeEnabledPolicyBrowserTest,
                       DynamicPolicyControlsMemorySaverMode) {
  ASSERT_TRUE(performance_manager::user_tuning::UserPerformanceTuningManager::
                  HasInstance());
  auto* tuning_manager = performance_manager::user_tuning::
      UserPerformanceTuningManager::GetInstance();
  auto* policy =
      performance_manager::policies::MemorySaverModePolicy::GetInstance();
  ASSERT_TRUE(policy);
  EXPECT_TRUE(performance_manager::policies::PageDiscardingHelper::GetFromGraph(
      performance_manager::PerformanceManager::GetGraph()));

#if BUILDFLAG(IS_ANDROID)
  auto* decorator = performance_manager::ProcessMetricsDecorator::GetFromGraph(
      performance_manager::PerformanceManager::GetGraph());
  ASSERT_TRUE(decorator);
  EXPECT_FALSE(decorator->IsTimerRunningForTesting());
#endif

  EXPECT_FALSE(tuning_manager->IsMemorySaverModeManaged());
  EXPECT_FALSE(tuning_manager->IsMemorySaverModeActive());
  EXPECT_FALSE(policy->IsMemorySaverDiscardingEnabled());

  SetHighEfficiencyModeEnabledPolicy(true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return tuning_manager->IsMemorySaverModeManaged() &&
           tuning_manager->IsMemorySaverModeActive() &&
           policy->IsMemorySaverDiscardingEnabled();
  }));

  SetHighEfficiencyModeEnabledPolicy(false);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return tuning_manager->IsMemorySaverModeManaged() &&
           !tuning_manager->IsMemorySaverModeActive() &&
           !policy->IsMemorySaverDiscardingEnabled();
  }));

  SetHighEfficiencyModeEnabledPolicy(std::nullopt);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !tuning_manager->IsMemorySaverModeManaged() &&
           !tuning_manager->IsMemorySaverModeActive() &&
           !policy->IsMemorySaverDiscardingEnabled();
  }));
}

class HighEfficiencyModeEnabledAtStartupPolicyBrowserTest : public PolicyTest {
 protected:
  void SetUpInProcessBrowserTestFixture() override {
    PolicyTest::SetUpInProcessBrowserTestFixture();
    PolicyMap policies;
    policies.Set(key::kHighEfficiencyModeEnabled, POLICY_LEVEL_MANDATORY,
                 POLICY_SCOPE_MACHINE, POLICY_SOURCE_CLOUD, base::Value(true),
                 nullptr);
    UpdateProviderPolicy(policies);
  }
};

IN_PROC_BROWSER_TEST_F(HighEfficiencyModeEnabledAtStartupPolicyBrowserTest,
                       EnabledAtStartup) {
  ASSERT_TRUE(performance_manager::user_tuning::UserPerformanceTuningManager::
                  HasInstance());
  auto* tuning_manager = performance_manager::user_tuning::
      UserPerformanceTuningManager::GetInstance();
  auto* policy =
      performance_manager::policies::MemorySaverModePolicy::GetInstance();
  ASSERT_TRUE(policy);
  EXPECT_TRUE(tuning_manager->IsMemorySaverModeManaged());
  EXPECT_TRUE(tuning_manager->IsMemorySaverModeActive());
  EXPECT_TRUE(policy->IsMemorySaverDiscardingEnabled());
}

}  // namespace policy
