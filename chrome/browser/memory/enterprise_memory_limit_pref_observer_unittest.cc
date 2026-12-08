// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/memory/enterprise_memory_limit_pref_observer.h"

#include <memory>

#include "base/byte_size.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/mock_callback.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/common/pref_names.h"
#include "components/memory_pressure/multi_source_memory_pressure_monitor.h"
#include "components/performance_manager/public/decorators/process_metrics_decorator.h"
#include "components/performance_manager/public/graph/graph.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/performance_manager/test_support/graph_impl.h"
#include "components/performance_manager/test_support/test_harness_helper.h"
#include "components/prefs/testing_pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_source.h"
#include "chrome/browser/resource_coordinator/utils.h"
#endif

namespace memory {

namespace {

class EnterpriseMemoryLimitPrefObserverTest : public testing::Test {
 protected:
  void SetUp() override {
    EnterpriseMemoryLimitPrefObserver::RegisterPrefs(pref_service_.registry());
    pm_helper_.SetUp();
    performance_manager::PerformanceManager::GetGraph()->PassToGraph(
        std::make_unique<performance_manager::ProcessMetricsDecorator>());
  }

  void TearDown() override { pm_helper_.TearDown(); }

#if !BUILDFLAG(IS_ANDROID)
  bool IsEnterprisePolicyFlagSet() const {
    return resource_coordinator::GetTabLifecycleUnitSource()
        ->memory_limit_enterprise_policy();
  }
#endif

  content::BrowserTaskEnvironment task_environment_;
  performance_manager::PerformanceManagerTestHarnessHelper pm_helper_;
  memory_pressure::MultiSourceMemoryPressureMonitor monitor_;
  TestingPrefServiceSimple pref_service_;
};

TEST(EnterpriseMemoryLimitPrefObserverSupportTest, PlatformIsSupported) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  EXPECT_TRUE(EnterpriseMemoryLimitPrefObserver::PlatformIsSupported());
#else
  EXPECT_FALSE(EnterpriseMemoryLimitPrefObserver::PlatformIsSupported());
#endif
}

TEST_F(EnterpriseMemoryLimitPrefObserverTest,
       TracksManagedPreferenceLifecycle) {
  auto observer =
      std::make_unique<EnterpriseMemoryLimitPrefObserver>(&pref_service_);
  EXPECT_FALSE(observer->IsRunningForTesting());
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_FALSE(IsEnterprisePolicyFlagSet());
#endif

  // A non-managed user pref must not start the enterprise memory evaluator.
  pref_service_.SetUserPref(prefs::kTotalMemoryLimitMb, base::Value(2048));
  EXPECT_FALSE(observer->IsRunningForTesting());
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_FALSE(IsEnterprisePolicyFlagSet());
#endif

  // Setting a managed pref starts the evaluator and publishes the limit.
  pref_service_.SetManagedPref(prefs::kTotalMemoryLimitMb, base::Value(2048));
  EXPECT_TRUE(observer->IsRunningForTesting());
  EXPECT_EQ(observer->GetLimitMbForTesting(), 2048u);
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(IsEnterprisePolicyFlagSet());
#endif

  // Values below 1024 MiB are clamped up to 1024 MiB.
  pref_service_.SetManagedPref(prefs::kTotalMemoryLimitMb, base::Value(512));
  EXPECT_TRUE(observer->IsRunningForTesting());
  EXPECT_EQ(observer->GetLimitMbForTesting(), 1024u);
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(IsEnterprisePolicyFlagSet());
#endif

  // Dynamic policy refreshes update the threshold without stopping.
  pref_service_.SetManagedPref(prefs::kTotalMemoryLimitMb, base::Value(4096));
  EXPECT_TRUE(observer->IsRunningForTesting());
  EXPECT_EQ(observer->GetLimitMbForTesting(), 4096u);

  // Removing the managed pref stops the evaluator and clears the policy flag.
  pref_service_.RemoveManagedPref(prefs::kTotalMemoryLimitMb);
  EXPECT_FALSE(observer->IsRunningForTesting());
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_FALSE(IsEnterprisePolicyFlagSet());
#endif

  // Destroying the observer while active stops the evaluator and resets state.
  pref_service_.SetManagedPref(prefs::kTotalMemoryLimitMb, base::Value(1536));
  EXPECT_TRUE(observer->IsRunningForTesting());
  observer.reset();
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_FALSE(IsEnterprisePolicyFlagSet());
#endif
}

TEST_F(EnterpriseMemoryLimitPrefObserverTest,
       ClearingPolicyWhileCriticalClearsMemoryPressure) {
  base::MockCallback<
      memory_pressure::MultiSourceMemoryPressureMonitor::DispatchCallback>
      dispatch_callback;
  monitor_.SetDispatchCallbackForTesting(dispatch_callback.Get());

  EnterpriseMemoryLimitPrefObserver observer(&pref_service_);
  pref_service_.SetManagedPref(prefs::kTotalMemoryLimitMb, base::Value(1024));
  ASSERT_TRUE(observer.IsRunningForTesting());

  auto* const graph = performance_manager::PerformanceManager::GetGraph();
  base::WeakPtr<performance_manager::ProcessNode> browser_process_node =
      performance_manager::PerformanceManager::
          GetProcessNodeForBrowserProcess();
  ASSERT_TRUE(browser_process_node);
  auto* const browser_proc = performance_manager::ProcessNodeImpl::FromNode(
      browser_process_node.get());
#if BUILDFLAG(IS_LINUX)
  browser_proc->set_private_footprint(base::MiB(1536));
#else
  browser_proc->set_resident_set(base::MiB(1536));
#endif

  // Exceeding the limit transitions memory pressure to CRITICAL.
  EXPECT_CALL(dispatch_callback, Run(base::MEMORY_PRESSURE_LEVEL_CRITICAL));
  performance_manager::SystemNodeImpl::FromNode(graph->GetSystemNode())
      ->OnProcessMemoryMetricsAvailable();
  {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
  EXPECT_EQ(monitor_.aggregator_for_testing()->EvaluateVotesForTesting(),
            base::MEMORY_PRESSURE_LEVEL_CRITICAL);
  testing::Mock::VerifyAndClearExpectations(&dispatch_callback);

  // Clearing the policy while CRITICAL resets the vote and notifies NONE.
  EXPECT_CALL(dispatch_callback, Run(base::MEMORY_PRESSURE_LEVEL_NONE));
  pref_service_.RemoveManagedPref(prefs::kTotalMemoryLimitMb);
  EXPECT_FALSE(observer.IsRunningForTesting());
  EXPECT_EQ(monitor_.aggregator_for_testing()->EvaluateVotesForTesting(),
            base::MEMORY_PRESSURE_LEVEL_NONE);
  testing::Mock::VerifyAndClearExpectations(&dispatch_callback);

  // Stopping while already NONE must not spuriously dispatch NONE.
  EXPECT_CALL(dispatch_callback, Run(testing::_)).Times(0);
  pref_service_.SetManagedPref(prefs::kTotalMemoryLimitMb, base::Value(1024));
  ASSERT_TRUE(observer.IsRunningForTesting());
  pref_service_.RemoveManagedPref(prefs::kTotalMemoryLimitMb);
  EXPECT_FALSE(observer.IsRunningForTesting());
  EXPECT_EQ(monitor_.aggregator_for_testing()->EvaluateVotesForTesting(),
            base::MEMORY_PRESSURE_LEVEL_NONE);
}

}  // namespace

}  // namespace memory
