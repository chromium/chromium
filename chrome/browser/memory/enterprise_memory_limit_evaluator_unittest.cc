// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/memory/enterprise_memory_limit_evaluator.h"

#include <memory>
#include <utility>

#include "base/byte_size.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/memory_pressure/multi_source_memory_pressure_monitor.h"
#include "components/performance_manager/public/decorators/process_metrics_decorator.h"
#include "components/performance_manager/test_support/graph_test_harness.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace memory {

using memory_pressure::MultiSourceMemoryPressureMonitor;

class EnterpriseMemoryLimitEvaluatorGraphTest
    : public performance_manager::GraphTestHarness {};

TEST(EnterpriseMemoryLimitEvaluatorTest, OnProcessMemoryMetricsAvailable) {
  base::test::TaskEnvironment task_environment;

  MultiSourceMemoryPressureMonitor monitor;
  base::MockCallback<MultiSourceMemoryPressureMonitor::DispatchCallback>
      dispatch_callback;
  monitor.SetDispatchCallbackForTesting(dispatch_callback.Get());

  EXPECT_CALL(dispatch_callback, Run(base::MEMORY_PRESSURE_LEVEL_CRITICAL));

  EnterpriseMemoryLimitEvaluator evaluator(monitor.CreateVoter());
  evaluator.SetMemoryLimitMb(1);
  auto observer = evaluator.StartForTesting();

  observer->OnProcessMemoryMetricsAvailableForTesting(1025);
  EXPECT_EQ(monitor.aggregator_for_testing()->EvaluateVotesForTesting(),
            base::MEMORY_PRESSURE_LEVEL_CRITICAL);
  testing::Mock::VerifyAndClearExpectations(&dispatch_callback);

  // MEMORY_PRESSURE_LEVEL_NONE should trigger dispatch callback.
  EXPECT_CALL(dispatch_callback, Run(base::MEMORY_PRESSURE_LEVEL_NONE));

  observer->OnProcessMemoryMetricsAvailableForTesting(1023);
  testing::Mock::VerifyAndClearExpectations(&dispatch_callback);
  EXPECT_EQ(monitor.aggregator_for_testing()->EvaluateVotesForTesting(),
            base::MEMORY_PRESSURE_LEVEL_NONE);

  // An additional MEMORY_PRESSURE_LEVEL_NONE notification should not trigger
  // another dispatch.
  EXPECT_CALL(dispatch_callback, Run(base::MEMORY_PRESSURE_LEVEL_NONE))
      .Times(0);

  observer->OnProcessMemoryMetricsAvailableForTesting(1023);
  testing::Mock::VerifyAndClearExpectations(&dispatch_callback);
  EXPECT_EQ(monitor.aggregator_for_testing()->EvaluateVotesForTesting(),
            base::MEMORY_PRESSURE_LEVEL_NONE);

  evaluator.StopForTesting();
}

TEST_F(EnterpriseMemoryLimitEvaluatorGraphTest,
       AggregatesProcessMemoryMetrics) {
  graph()->PassToGraph(
      std::make_unique<performance_manager::ProcessMetricsDecorator>());

  MultiSourceMemoryPressureMonitor monitor;
  base::MockCallback<MultiSourceMemoryPressureMonitor::DispatchCallback>
      dispatch_callback;
  monitor.SetDispatchCallbackForTesting(dispatch_callback.Get());

  EnterpriseMemoryLimitEvaluator evaluator(monitor.CreateVoter());
  evaluator.SetMemoryLimitMb(1);
  auto observer = evaluator.StartForTesting();
  auto* observer_ptr = observer.get();
  graph()->PassToGraph(std::move(observer));

  auto process1 = CreateRendererProcessNode();
  auto process2 = CreateRendererProcessNode();

  auto emit_and_flush_metrics = [&]() {
    GetSystemNode()->OnProcessMemoryMetricsAvailable();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  };

#if BUILDFLAG(IS_LINUX)
  // Large shared VmRSS should not trigger critical pressure when private
  // footprint stays below the 1 MiB (1024 KiB) limit.
  process1->set_resident_set(base::MiB(4));
  process2->set_resident_set(base::MiB(4));
  process1->set_private_footprint(base::KiB(500));
  process2->set_private_footprint(base::KiB(500));
#else
  process1->set_resident_set(base::KiB(500));
  process2->set_resident_set(base::KiB(500));
#endif
  EXPECT_CALL(dispatch_callback, Run(testing::_)).Times(0);
  emit_and_flush_metrics();
  EXPECT_EQ(monitor.aggregator_for_testing()->EvaluateVotesForTesting(),
            base::MEMORY_PRESSURE_LEVEL_NONE);
  testing::Mock::VerifyAndClearExpectations(&dispatch_callback);

  // Exceeding 1024 KiB across processes votes critical pressure.
#if BUILDFLAG(IS_LINUX)
  process2->set_private_footprint(base::KiB(600));
#else
  process2->set_resident_set(base::KiB(600));
#endif
  EXPECT_CALL(dispatch_callback, Run(base::MEMORY_PRESSURE_LEVEL_CRITICAL));
  emit_and_flush_metrics();
  EXPECT_EQ(monitor.aggregator_for_testing()->EvaluateVotesForTesting(),
            base::MEMORY_PRESSURE_LEVEL_CRITICAL);
  testing::Mock::VerifyAndClearExpectations(&dispatch_callback);

  // Dropping back below the limit returns the vote to none.
#if BUILDFLAG(IS_LINUX)
  process2->set_private_footprint(base::KiB(400));
#else
  process2->set_resident_set(base::KiB(400));
#endif
  EXPECT_CALL(dispatch_callback, Run(base::MEMORY_PRESSURE_LEVEL_NONE));
  emit_and_flush_metrics();
  EXPECT_EQ(monitor.aggregator_for_testing()->EvaluateVotesForTesting(),
            base::MEMORY_PRESSURE_LEVEL_NONE);
  testing::Mock::VerifyAndClearExpectations(&dispatch_callback);

  evaluator.StopForTesting();
  graph()->TakeFromGraph(observer_ptr);
}

}  // namespace memory
