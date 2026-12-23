// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/broker_init.h"

#include <optional>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {
namespace {

constexpr char kConsumerWaitLatencyHistogram[] =
    "OptimizationGuide.OnDeviceModel.ModelBrokerConsumerWaitLatency";

TEST(BrokerInitTest, QueuesTasksUntilCompleteAndIgnoresSubsequentComplete) {
  base::test::TaskEnvironment task_environment;
  BrokerInit init;
  EXPECT_FALSE(init.is_complete());

  base::test::TestFuture<const on_device_model::Capabilities&> first_task;
  base::test::TestFuture<const on_device_model::Capabilities&> second_task;
  init.QueueTask(first_task.GetCallback());
  init.QueueTask(second_task.GetCallback());
  EXPECT_FALSE(init.is_complete());
  EXPECT_FALSE(first_task.IsReady());
  EXPECT_FALSE(second_task.IsReady());

  const on_device_model::Capabilities initial_capabilities{
      on_device_model::CapabilityFlags::kImageInput};
  init.Complete(initial_capabilities);
  EXPECT_TRUE(init.is_complete());
  // Queued tasks run asynchronously to avoid re-entrancy into Complete().
  EXPECT_FALSE(first_task.IsReady());
  EXPECT_FALSE(second_task.IsReady());
  EXPECT_EQ(first_task.Get(), initial_capabilities);
  EXPECT_EQ(second_task.Get(), initial_capabilities);

  // Subsequent Complete() calls are a no-op.
  init.Complete(on_device_model::Capabilities{
      on_device_model::CapabilityFlags::kAudioInput});

  base::test::TestFuture<const on_device_model::Capabilities&> post_init_task;
  init.QueueTask(post_init_task.GetCallback());
  EXPECT_TRUE(post_init_task.IsReady());
  EXPECT_EQ(post_init_task.Get(), initial_capabilities);
}

TEST(BrokerInitTest, RecordsConsumerWaitLatencyOnceForPreInitConsumerTask) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histogram_tester;
  BrokerInit init;

  // Non-consumer tasks must not start consumer wait telemetry.
  base::test::TestFuture<const on_device_model::Capabilities&> non_consumer;
  init.QueueTask(non_consumer.GetCallback());

  // First consumer task at t=5s; subsequent consumer task at t=9s must not
  // overwrite the wait timer.
  task_environment.FastForwardBy(base::Seconds(5));
  base::test::TestFuture<const on_device_model::Capabilities&> first_consumer;
  base::test::TestFuture<const on_device_model::Capabilities&> reentrant_task;
  init.QueueConsumerTask(base::BindOnce(
      [](BrokerInit* init,
         base::OnceCallback<void(const on_device_model::Capabilities&)>
             first_callback,
         base::OnceCallback<void(const on_device_model::Capabilities&)>
             reentrant_callback,
         const on_device_model::Capabilities& capabilities) {
        std::move(first_callback).Run(capabilities);
        init->QueueConsumerTask(std::move(reentrant_callback));
      },
      &init, first_consumer.GetCallback(), reentrant_task.GetCallback()));

  task_environment.FastForwardBy(base::Seconds(4));
  base::test::TestFuture<const on_device_model::Capabilities&> second_consumer;
  init.QueueConsumerTask(second_consumer.GetCallback());
  histogram_tester.ExpectTotalCount(kConsumerWaitLatencyHistogram, 0);

  task_environment.FastForwardBy(base::Seconds(11));
  const on_device_model::Capabilities initial_capabilities{
      on_device_model::CapabilityFlags::kImageInput};
  init.Complete(initial_capabilities);

  EXPECT_EQ(non_consumer.Get(), initial_capabilities);
  EXPECT_EQ(first_consumer.Get(), initial_capabilities);
  EXPECT_EQ(reentrant_task.Get(), initial_capabilities);
  EXPECT_EQ(second_consumer.Get(), initial_capabilities);
  histogram_tester.ExpectUniqueTimeSample(kConsumerWaitLatencyHistogram,
                                          base::Seconds(15), 1);

  // Subsequent Complete() and post-init consumer tasks must not emit again.
  task_environment.FastForwardBy(base::Seconds(5));
  init.Complete(initial_capabilities);
  base::test::TestFuture<const on_device_model::Capabilities&> post_init;
  init.QueueConsumerTask(post_init.GetCallback());
  EXPECT_EQ(post_init.Get(), initial_capabilities);
  histogram_tester.ExpectTotalCount(kConsumerWaitLatencyHistogram, 1);
}

TEST(BrokerInitTest, RecordsZeroConsumerWaitLatencyForPostInitConsumerTask) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histogram_tester;
  BrokerInit init;

  base::test::TestFuture<const on_device_model::Capabilities&> non_consumer;
  init.QueueTask(non_consumer.GetCallback());
  task_environment.FastForwardBy(base::Seconds(12));
  init.Complete({});
  EXPECT_FALSE(non_consumer.IsReady());
  EXPECT_TRUE(non_consumer.Wait());
  histogram_tester.ExpectTotalCount(kConsumerWaitLatencyHistogram, 0);

  task_environment.FastForwardBy(base::Seconds(5));
  base::test::TestFuture<const on_device_model::Capabilities&> first_consumer;
  init.QueueConsumerTask(first_consumer.GetCallback());
  EXPECT_TRUE(first_consumer.IsReady());
  histogram_tester.ExpectUniqueTimeSample(kConsumerWaitLatencyHistogram,
                                          base::Seconds(0), 1);
  EXPECT_EQ(histogram_tester.GetTotalSum(kConsumerWaitLatencyHistogram), 0);

  base::test::TestFuture<const on_device_model::Capabilities&> second_consumer;
  init.QueueConsumerTask(second_consumer.GetCallback());
  EXPECT_TRUE(second_consumer.IsReady());
  histogram_tester.ExpectTotalCount(kConsumerWaitLatencyHistogram, 1);
}

TEST(BrokerInitTest,
     RecordsZeroConsumerWaitLatencyForReentrantConsumerFromNonConsumerTask) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histogram_tester;
  BrokerInit init;

  base::test::TestFuture<const on_device_model::Capabilities&> reentrant_task;
  init.QueueTask(base::BindOnce(
      [](BrokerInit* init,
         base::OnceCallback<void(const on_device_model::Capabilities&)>
             callback,
         const on_device_model::Capabilities&) {
        init->QueueConsumerTask(std::move(callback));
      },
      &init, reentrant_task.GetCallback()));

  task_environment.FastForwardBy(base::Seconds(10));
  const on_device_model::Capabilities initial_capabilities{
      on_device_model::CapabilityFlags::kAudioInput};
  init.Complete(initial_capabilities);

  EXPECT_EQ(reentrant_task.Get(), initial_capabilities);
  histogram_tester.ExpectUniqueTimeSample(kConsumerWaitLatencyHistogram,
                                          base::Seconds(0), 1);
}

TEST(BrokerInitTest, DoesNotRecordConsumerWaitLatencyIfDestroyedBeforeInit) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histogram_tester;
  std::optional<BrokerInit> init(std::in_place);

  base::test::TestFuture<const on_device_model::Capabilities&> consumer_task;
  init->QueueConsumerTask(consumer_task.GetCallback());
  task_environment.FastForwardBy(base::Seconds(10));
  init.reset();

  EXPECT_FALSE(consumer_task.IsReady());
  histogram_tester.ExpectTotalCount(kConsumerWaitLatencyHistogram, 0);
}

TEST(BrokerInitTest, PreservesFifoOrderAcrossPendingFlushAndReentrantTasks) {
  base::test::TaskEnvironment task_environment;
  BrokerInit init;
  std::vector<int> order;

  init.QueueTask(
      base::BindLambdaForTesting([&](const on_device_model::Capabilities&) {
        order.push_back(1);
        init.QueueTask(base::BindLambdaForTesting(
            [&](const on_device_model::Capabilities&) { order.push_back(4); }));
      }));
  init.QueueTask(base::BindLambdaForTesting(
      [&](const on_device_model::Capabilities&) { order.push_back(2); }));

  init.Complete({});
  // Tasks queued after Complete() but before the flush runs stay behind
  // previously queued tasks.
  init.QueueTask(base::BindLambdaForTesting(
      [&](const on_device_model::Capabilities&) { order.push_back(3); }));
  EXPECT_TRUE(order.empty());

  task_environment.RunUntilIdle();
  EXPECT_EQ(order, (std::vector<int>{1, 2, 3, 4}));

  // Once the flush finishes, newly queued tasks run immediately.
  init.QueueTask(base::BindLambdaForTesting(
      [&](const on_device_model::Capabilities&) { order.push_back(5); }));
  EXPECT_EQ(order, (std::vector<int>{1, 2, 3, 4, 5}));
}

TEST(BrokerInitTest, DestructionBeforeFlushCancelsPendingTasks) {
  base::test::TaskEnvironment task_environment;
  std::optional<BrokerInit> init(std::in_place);
  bool ran = false;

  init->QueueTask(base::BindLambdaForTesting(
      [&](const on_device_model::Capabilities&) { ran = true; }));
  init->Complete({});
  init.reset();

  task_environment.RunUntilIdle();
  EXPECT_FALSE(ran);
}

TEST(BrokerInitTest, DestructionDuringFlushStopsSafely) {
  base::test::TaskEnvironment task_environment;
  std::optional<BrokerInit> init(std::in_place);
  std::vector<int> order;

  init->QueueTask(
      base::BindLambdaForTesting([&](const on_device_model::Capabilities&) {
        order.push_back(1);
        init.reset();
      }));
  init->QueueTask(base::BindLambdaForTesting(
      [&](const on_device_model::Capabilities&) { order.push_back(2); }));

  init->Complete({});
  task_environment.RunUntilIdle();
  EXPECT_EQ(order, (std::vector<int>{1}));
}

}  // namespace
}  // namespace optimization_guide
