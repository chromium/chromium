// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/enterprise_companion/enterprise_companion_client.h"

#include <atomic>
#include <memory>
#include <vector>

#include "base/memory/raw_ref.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "chrome/enterprise_companion/ipc_support.h"
#include "chrome/enterprise_companion/mojom/enterprise_companion.mojom.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/platform/platform_channel_endpoint.h"
#include "mojo/public/cpp/system/isolated_connection.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_companion {
namespace {

// Thread-safe TickClock that adds a configurable offset on top of an
// underlying TickClock, allowing worker-thread callbacks to simulate blocking
// work without calling TaskEnvironment methods off the main thread.
class OffsetTickClock : public base::TickClock {
 public:
  explicit OffsetTickClock(const base::TickClock* base_clock)
      : base_clock_(raw_ref<const base::TickClock>::from_ptr(base_clock)) {}

  base::TimeTicks NowTicks() const override {
    base::AutoLock lock(lock_);
    return base_clock_->NowTicks() + offset_;
  }

  void Advance(base::TimeDelta delta) {
    base::AutoLock lock(lock_);
    offset_ += delta;
  }

 private:
  const raw_ref<const base::TickClock> base_clock_;
  mutable base::Lock lock_;
  base::TimeDelta offset_ GUARDED_BY(lock_);
};

class EnterpriseCompanionClientTest : public ::testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  ScopedIPCSupportWrapper ipc_support_;
};

TEST_F(EnterpriseCompanionClientTest, TimeoutClampsRetryDelayWithoutOvershoot) {
  constexpr base::TimeDelta kTimeout = base::Milliseconds(100);
  const base::TickClock* clock = task_environment_.GetMockTickClock();
  const base::TimeTicks start = clock->NowTicks();
  base::Lock attempt_times_lock;
  std::vector<base::TimeDelta> attempt_times;
  std::atomic<int> launch_attempts = 0;

  base::test::TestFuture<std::unique_ptr<mojo::IsolatedConnection>,
                         mojo::Remote<mojom::EnterpriseCompanion>>
      future;
  ConnectAndLaunchServerForTesting(
      clock, kTimeout,
      base::BindLambdaForTesting([&]() -> mojo::PlatformChannelEndpoint {
        base::AutoLock lock(attempt_times_lock);
        attempt_times.push_back(clock->NowTicks() - start);
        return {};
      }),
      base::BindLambdaForTesting([&]() {
        launch_attempts.fetch_add(1, std::memory_order_relaxed);
        return true;
      }),
      future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>(), nullptr);
  EXPECT_FALSE(future.Get<1>().is_bound());
  // Verify no further retry tasks remain scheduled after timing out.
  task_environment_.FastForwardUntilNoTasksRemain();
  // Backoff delays are 0ms (tries=0), 30ms (tries=1), 60ms (tries=2), then
  // clamped from 90ms down to 10ms (remaining budget to 100ms), completing at
  // exactly `kTimeout` with 5 connect attempts and 1 launch.
  EXPECT_EQ(clock->NowTicks() - start, kTimeout);
  EXPECT_EQ(launch_attempts.load(std::memory_order_relaxed), 1);
  base::AutoLock lock(attempt_times_lock);
  EXPECT_EQ(attempt_times, (std::vector<base::TimeDelta>{
                               base::Milliseconds(0), base::Milliseconds(0),
                               base::Milliseconds(30), base::Milliseconds(90),
                               base::Milliseconds(100)}));
}

TEST_F(EnterpriseCompanionClientTest, LaunchFailureReturnsImmediately) {
  constexpr base::TimeDelta kTimeout = base::Seconds(10);
  const base::TickClock* clock = task_environment_.GetMockTickClock();
  const base::TimeTicks start = clock->NowTicks();
  std::atomic<int> connect_attempts = 0;
  std::atomic<int> launch_attempts = 0;

  base::test::TestFuture<std::unique_ptr<mojo::IsolatedConnection>,
                         mojo::Remote<mojom::EnterpriseCompanion>>
      future;
  ConnectAndLaunchServerForTesting(
      clock, kTimeout,
      base::BindLambdaForTesting([&]() -> mojo::PlatformChannelEndpoint {
        connect_attempts.fetch_add(1, std::memory_order_relaxed);
        return {};
      }),
      base::BindLambdaForTesting([&]() {
        launch_attempts.fetch_add(1, std::memory_order_relaxed);
        return false;
      }),
      future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>(), nullptr);
  EXPECT_FALSE(future.Get<1>().is_bound());
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(clock->NowTicks() - start, base::TimeDelta());
  EXPECT_EQ(connect_attempts.load(std::memory_order_relaxed), 1);
  EXPECT_EQ(launch_attempts.load(std::memory_order_relaxed), 1);
}

TEST_F(EnterpriseCompanionClientTest, SucceedsOnFinalAttemptAtDeadline) {
  constexpr base::TimeDelta kTimeout = base::Milliseconds(100);
  const base::TickClock* clock = task_environment_.GetMockTickClock();
  const base::TimeTicks start = clock->NowTicks();
  mojo::PlatformChannel channel;
  std::atomic<int> connect_attempts = 0;
  std::atomic<int> launch_attempts = 0;

  base::test::TestFuture<std::unique_ptr<mojo::IsolatedConnection>,
                         mojo::Remote<mojom::EnterpriseCompanion>>
      future;
  ConnectAndLaunchServerForTesting(
      clock, kTimeout,
      base::BindLambdaForTesting([&]() -> mojo::PlatformChannelEndpoint {
        if (connect_attempts.fetch_add(1, std::memory_order_relaxed) == 4) {
          return channel.TakeRemoteEndpoint();
        }
        return {};
      }),
      base::BindLambdaForTesting([&]() {
        launch_attempts.fetch_add(1, std::memory_order_relaxed);
        return true;
      }),
      future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_NE(future.Get<0>(), nullptr);
  EXPECT_TRUE(future.Get<1>().is_bound());
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(clock->NowTicks() - start, kTimeout);
  EXPECT_EQ(launch_attempts.load(std::memory_order_relaxed), 1);
  EXPECT_EQ(connect_attempts.load(std::memory_order_relaxed), 5);
}

TEST_F(EnterpriseCompanionClientTest,
       SucceedsOnClampedFinalAttemptDespiteTimerSlack) {
  constexpr base::TimeDelta kTimeout = base::Milliseconds(100);
  const base::TickClock* clock = task_environment_.GetMockTickClock();
  const base::TimeTicks start = clock->NowTicks();
  mojo::PlatformChannel channel;
  base::Lock attempt_times_lock;
  std::vector<base::TimeDelta> attempt_times;
  std::atomic<int> connect_attempts = 0;
  std::atomic<int> launch_attempts = 0;

  base::test::TestFuture<std::unique_ptr<mojo::IsolatedConnection>,
                         mojo::Remote<mojom::EnterpriseCompanion>>
      future;
  ConnectAndLaunchServerForTesting(
      clock, kTimeout,
      base::BindLambdaForTesting([&]() -> mojo::PlatformChannelEndpoint {
        {
          base::AutoLock lock(attempt_times_lock);
          attempt_times.push_back(clock->NowTicks() - start);
        }
        if (connect_attempts.fetch_add(1, std::memory_order_relaxed) == 4) {
          return channel.TakeRemoteEndpoint();
        }
        return {};
      }),
      base::BindLambdaForTesting([&]() {
        launch_attempts.fetch_add(1, std::memory_order_relaxed);
        return true;
      }),
      future.GetCallback());

  // Advance past the 90ms retry (which schedules the clamped 10ms retry for
  // 100ms), then jump the clock directly to 101ms to simulate real-clock timer
  // slack waking the final retry slightly after `deadline`.
  task_environment_.FastForwardBy(base::Milliseconds(95));
  ASSERT_FALSE(future.IsReady());
  EXPECT_EQ(connect_attempts.load(std::memory_order_relaxed), 4);
  task_environment_.AdvanceClock(base::Milliseconds(6));

  ASSERT_TRUE(future.Wait());
  EXPECT_NE(future.Get<0>(), nullptr);
  EXPECT_TRUE(future.Get<1>().is_bound());
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(clock->NowTicks() - start, base::Milliseconds(101));
  EXPECT_EQ(launch_attempts.load(std::memory_order_relaxed), 1);
  EXPECT_EQ(connect_attempts.load(std::memory_order_relaxed), 5);
  base::AutoLock lock(attempt_times_lock);
  EXPECT_EQ(attempt_times, (std::vector<base::TimeDelta>{
                               base::Milliseconds(0), base::Milliseconds(0),
                               base::Milliseconds(30), base::Milliseconds(90),
                               base::Milliseconds(101)}));
}

TEST_F(EnterpriseCompanionClientTest,
       StopsAfterClampedFinalAttemptFailsDespiteTimerSlack) {
  constexpr base::TimeDelta kTimeout = base::Milliseconds(100);
  const base::TickClock* clock = task_environment_.GetMockTickClock();
  const base::TimeTicks start = clock->NowTicks();
  std::atomic<int> connect_attempts = 0;
  std::atomic<int> launch_attempts = 0;

  base::test::TestFuture<std::unique_ptr<mojo::IsolatedConnection>,
                         mojo::Remote<mojom::EnterpriseCompanion>>
      future;
  ConnectAndLaunchServerForTesting(
      clock, kTimeout,
      base::BindLambdaForTesting([&]() -> mojo::PlatformChannelEndpoint {
        connect_attempts.fetch_add(1, std::memory_order_relaxed);
        return {};
      }),
      base::BindLambdaForTesting([&]() {
        launch_attempts.fetch_add(1, std::memory_order_relaxed);
        return true;
      }),
      future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(95));
  ASSERT_FALSE(future.IsReady());
  EXPECT_EQ(connect_attempts.load(std::memory_order_relaxed), 4);
  task_environment_.AdvanceClock(base::Milliseconds(6));

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>(), nullptr);
  EXPECT_FALSE(future.Get<1>().is_bound());
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(clock->NowTicks() - start, base::Milliseconds(101));
  EXPECT_EQ(launch_attempts.load(std::memory_order_relaxed), 1);
  EXPECT_EQ(connect_attempts.load(std::memory_order_relaxed), 5);
}

TEST_F(EnterpriseCompanionClientTest,
       SlowLaunchExhaustingTimeoutDoesNotScheduleRetry) {
  constexpr base::TimeDelta kTimeout = base::Milliseconds(100);
  const base::TickClock* mock_clock = task_environment_.GetMockTickClock();
  const base::TimeTicks mock_start = mock_clock->NowTicks();
  OffsetTickClock clock(mock_clock);
  std::atomic<int> connect_attempts = 0;
  std::atomic<int> launch_attempts = 0;

  base::test::TestFuture<std::unique_ptr<mojo::IsolatedConnection>,
                         mojo::Remote<mojom::EnterpriseCompanion>>
      future;
  ConnectAndLaunchServerForTesting(
      &clock, kTimeout,
      base::BindLambdaForTesting([&]() -> mojo::PlatformChannelEndpoint {
        connect_attempts.fetch_add(1, std::memory_order_relaxed);
        return {};
      }),
      base::BindLambdaForTesting([&]() {
        launch_attempts.fetch_add(1, std::memory_order_relaxed);
        clock.Advance(kTimeout + base::Milliseconds(50));
        return true;
      }),
      future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>(), nullptr);
  EXPECT_FALSE(future.Get<1>().is_bound());
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(mock_clock->NowTicks() - mock_start, base::TimeDelta());
  EXPECT_EQ(launch_attempts.load(std::memory_order_relaxed), 1);
  EXPECT_EQ(connect_attempts.load(std::memory_order_relaxed), 2);
}

TEST_F(EnterpriseCompanionClientTest,
       SlowInitialConnectExhaustingTimeoutSkipsLaunch) {
  constexpr base::TimeDelta kTimeout = base::Milliseconds(100);
  const base::TickClock* mock_clock = task_environment_.GetMockTickClock();
  const base::TimeTicks mock_start = mock_clock->NowTicks();
  OffsetTickClock clock(mock_clock);
  std::atomic<int> connect_attempts = 0;
  std::atomic<int> launch_attempts = 0;

  base::test::TestFuture<std::unique_ptr<mojo::IsolatedConnection>,
                         mojo::Remote<mojom::EnterpriseCompanion>>
      future;
  ConnectAndLaunchServerForTesting(
      &clock, kTimeout,
      base::BindLambdaForTesting([&]() -> mojo::PlatformChannelEndpoint {
        connect_attempts.fetch_add(1, std::memory_order_relaxed);
        clock.Advance(kTimeout);
        return {};
      }),
      base::BindLambdaForTesting([&]() {
        launch_attempts.fetch_add(1, std::memory_order_relaxed);
        return true;
      }),
      future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>(), nullptr);
  EXPECT_FALSE(future.Get<1>().is_bound());
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(mock_clock->NowTicks() - mock_start, base::TimeDelta());
  EXPECT_EQ(connect_attempts.load(std::memory_order_relaxed), 1);
  EXPECT_EQ(launch_attempts.load(std::memory_order_relaxed), 0);
}

TEST_F(EnterpriseCompanionClientTest,
       ZeroTimeoutReturnsImmediatelyWithoutConnecting) {
  const base::TickClock* clock = task_environment_.GetMockTickClock();
  const base::TimeTicks start = clock->NowTicks();
  std::atomic<int> connect_attempts = 0;
  std::atomic<int> launch_attempts = 0;

  base::test::TestFuture<std::unique_ptr<mojo::IsolatedConnection>,
                         mojo::Remote<mojom::EnterpriseCompanion>>
      future;
  ConnectAndLaunchServerForTesting(
      clock, base::TimeDelta(),
      base::BindLambdaForTesting([&]() -> mojo::PlatformChannelEndpoint {
        connect_attempts.fetch_add(1, std::memory_order_relaxed);
        return {};
      }),
      base::BindLambdaForTesting([&]() {
        launch_attempts.fetch_add(1, std::memory_order_relaxed);
        return true;
      }),
      future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>(), nullptr);
  EXPECT_FALSE(future.Get<1>().is_bound());
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(clock->NowTicks() - start, base::TimeDelta());
  EXPECT_EQ(connect_attempts.load(std::memory_order_relaxed), 0);
  EXPECT_EQ(launch_attempts.load(std::memory_order_relaxed), 0);
}

TEST_F(EnterpriseCompanionClientTest, SucceedsImmediatelyWithoutLaunching) {
  const base::TickClock* clock = task_environment_.GetMockTickClock();
  const base::TimeTicks start = clock->NowTicks();
  mojo::PlatformChannel channel;
  std::atomic<int> connect_attempts = 0;
  std::atomic<int> launch_attempts = 0;

  base::test::TestFuture<std::unique_ptr<mojo::IsolatedConnection>,
                         mojo::Remote<mojom::EnterpriseCompanion>>
      future;
  ConnectAndLaunchServerForTesting(
      clock, base::Seconds(10),
      base::BindLambdaForTesting([&]() -> mojo::PlatformChannelEndpoint {
        connect_attempts.fetch_add(1, std::memory_order_relaxed);
        return channel.TakeRemoteEndpoint();
      }),
      base::BindLambdaForTesting([&]() {
        launch_attempts.fetch_add(1, std::memory_order_relaxed);
        return true;
      }),
      future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_NE(future.Get<0>(), nullptr);
  EXPECT_TRUE(future.Get<1>().is_bound());
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(clock->NowTicks() - start, base::TimeDelta());
  EXPECT_EQ(connect_attempts.load(std::memory_order_relaxed), 1);
  EXPECT_EQ(launch_attempts.load(std::memory_order_relaxed), 0);
}

TEST_F(EnterpriseCompanionClientTest,
       NegativeTimeoutReturnsImmediatelyWithoutConnecting) {
  const base::TickClock* clock = task_environment_.GetMockTickClock();
  const base::TimeTicks start = clock->NowTicks();
  std::atomic<int> connect_attempts = 0;
  std::atomic<int> launch_attempts = 0;

  base::test::TestFuture<std::unique_ptr<mojo::IsolatedConnection>,
                         mojo::Remote<mojom::EnterpriseCompanion>>
      future;
  ConnectAndLaunchServerForTesting(
      clock, base::Seconds(-1),
      base::BindLambdaForTesting([&]() -> mojo::PlatformChannelEndpoint {
        connect_attempts.fetch_add(1, std::memory_order_relaxed);
        return {};
      }),
      base::BindLambdaForTesting([&]() {
        launch_attempts.fetch_add(1, std::memory_order_relaxed);
        return true;
      }),
      future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>(), nullptr);
  EXPECT_FALSE(future.Get<1>().is_bound());
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(clock->NowTicks() - start, base::TimeDelta());
  EXPECT_EQ(connect_attempts.load(std::memory_order_relaxed), 0);
  EXPECT_EQ(launch_attempts.load(std::memory_order_relaxed), 0);
}

}  // namespace
}  // namespace enterprise_companion
