// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/scheduler/idle_deadline.h"

#include <cmath>
#include <set>

#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/performance/time_clamper.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/scheduler/web_agent_group_scheduler.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/testing/scoped_scheduler_overrider.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

namespace blink {
namespace {

// Advancing the clock by this much moves it to a time that is not aligned with
// the resolution of the coarsened clock, at a different offset every time.
constexpr base::TimeDelta kUnalignedClockStep = base::Microseconds(1234567);

constexpr int kIterations = 256;

class MockIdleDeadlineScheduler final : public ThreadScheduler {
 public:
  MockIdleDeadlineScheduler() = default;
  MockIdleDeadlineScheduler(const MockIdleDeadlineScheduler&) = delete;
  MockIdleDeadlineScheduler& operator=(const MockIdleDeadlineScheduler&) =
      delete;
  ~MockIdleDeadlineScheduler() override = default;

  // ThreadScheduler implementation:
  scoped_refptr<base::SingleThreadTaskRunner> V8TaskRunner() override {
    return nullptr;
  }
  scoped_refptr<base::SingleThreadTaskRunner> CleanupTaskRunner() override {
    return nullptr;
  }
  void Shutdown() override {}
  bool ShouldYieldForHighPriorityWork() override { return true; }
  void PostIdleTask(const base::Location&, Thread::IdleTask) override {}
  void PostDelayedIdleTask(const base::Location&,
                           base::TimeDelta,
                           Thread::IdleTask) override {}
  void RemoveCancelledIdleTasks() override {}

  base::TimeTicks MonotonicallyIncreasingVirtualTime() override {
    return base::TimeTicks();
  }

  void AddTaskObserver(Thread::TaskObserver* task_observer) override {}

  void RemoveTaskObserver(Thread::TaskObserver* task_observer) override {}

  void SetV8Isolate(v8::Isolate* isolate) override {}
};

}  // namespace

class IdleDeadlineTest : public testing::TestWithParam<bool> {
 public:
  void SetUp() override { task_environment_.FastForwardBy(base::Seconds(1)); }

 protected:
  bool CrossOriginIsolatedCapability() const { return GetParam(); }

  IdleDeadline* CreateDeadline(base::TimeDelta time_remaining) {
    return MakeGarbageCollected<IdleDeadline>(
        base::TimeTicks::Now() + time_remaining,
        CrossOriginIsolatedCapability(),
        IdleDeadline::CallbackType::kCalledWhenIdle);
  }

  test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_P(IdleDeadlineTest, DeadlineInFuture) {
  auto* deadline = CreateDeadline(base::Seconds(1.25));
  task_environment_.FastForwardBy(base::Seconds(1));
  // Note: the deadline is computed with reduced resolution.
  EXPECT_FLOAT_EQ(250.0, deadline->timeRemaining());
}

TEST_P(IdleDeadlineTest, DeadlineInPast) {
  auto* deadline = CreateDeadline(base::Seconds(0.75));
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_FLOAT_EQ(0, deadline->timeRemaining());
}

TEST_P(IdleDeadlineTest, YieldForHighPriorityWork) {
  MockIdleDeadlineScheduler scheduler;
  ScopedSchedulerOverrider scheduler_overrider(
      &scheduler, task_environment_.GetMainThreadTaskRunner());

  auto* deadline = CreateDeadline(base::Seconds(1.25));
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_FLOAT_EQ(0, deadline->timeRemaining());
}

// The value is the distance from the current time to the deadline, at the
// resolution of performance.now(). It stays close to the time that actually
// remains, and is never a whole resolution step above it.
TEST_P(IdleDeadlineTest, TimeRemainingIsCloseToActualTimeRemaining) {
  const base::TimeDelta resolution =
      base::Microseconds(CrossOriginIsolatedCapability()
                             ? TimeClamper::kFineResolutionMicroseconds
                             : TimeClamper::kCoarseResolutionMicroseconds);
  for (int i = 0; i < kIterations; ++i) {
    SCOPED_TRACE(i);
    task_environment_.AdvanceClock(kUnalignedClockStep);
    const base::TimeDelta actual =
        base::Microseconds(10343) + i * base::Microseconds(61);
    const double reported = CreateDeadline(actual)->timeRemaining();
    EXPECT_LT(reported, (actual + resolution).InMillisecondsF());
    EXPECT_GT(reported, (actual - 2 * resolution).InMillisecondsF());
  }
}

// Idle periods are at most 50 ms long, and the value must not say that more
// time than that remains.
TEST_P(IdleDeadlineTest, TimeRemainingDoesNotExceedIdlePeriod) {
  constexpr base::TimeDelta kIdlePeriod = base::Milliseconds(50);
  for (int i = 0; i < kIterations; ++i) {
    SCOPED_TRACE(i);
    task_environment_.AdvanceClock(kUnalignedClockStep);
    EXPECT_LE(CreateDeadline(kIdlePeriod)->timeRemaining(),
              kIdlePeriod.InMillisecondsF());
  }
}

// The value follows the current time as performance.now() reports it, so a
// given amount of remaining time is not always reported as the same value,
// which it would be if its rounding depended only on its length.
// See https://crbug.com/503626471.
TEST_P(IdleDeadlineTest, EqualTimeRemainingIsNotAlwaysReportedEqually) {
  std::set<int64_t> reported;
  for (int i = 0; i < kIterations; ++i) {
    task_environment_.AdvanceClock(kUnalignedClockStep);
    reported.insert(std::llround(
        CreateDeadline(base::Microseconds(10343))->timeRemaining() *
        base::Time::kMicrosecondsPerMillisecond));
  }
  EXPECT_GT(reported.size(), 1u);
}

TEST_P(IdleDeadlineTest, TimeRemainingDecreasesToZero) {
  constexpr base::TimeDelta kTimeRemaining = base::Microseconds(2043);
  constexpr base::TimeDelta kStep = base::Microseconds(7);

  task_environment_.AdvanceClock(kUnalignedClockStep);
  IdleDeadline* deadline = CreateDeadline(kTimeRemaining);
  double previous = deadline->timeRemaining();
  EXPECT_GT(previous, 0.0);
  for (base::TimeDelta elapsed; elapsed < kTimeRemaining; elapsed += kStep) {
    SCOPED_TRACE(elapsed);
    task_environment_.AdvanceClock(kStep);
    const double current = deadline->timeRemaining();
    EXPECT_LE(current, previous);
    previous = current;
  }
  EXPECT_EQ(previous, 0.0);
  EXPECT_EQ(CreateDeadline(base::TimeDelta())->timeRemaining(), 0.0);
}

INSTANTIATE_TEST_SUITE_P(All, IdleDeadlineTest, testing::Bool());

}  // namespace blink
