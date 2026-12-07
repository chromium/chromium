// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/performance_manager/memory_ballast/memory_ballast.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <string>
#include <vector>

#include "base/bits.h"
#include "base/byte_size.h"
#include "base/containers/span.h"
#include "base/memory/page_size.h"
#include "base/notreached.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_amount_of_physical_memory_override.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/threading/sequence_bound.h"
#include "base/time/time.h"
#include "partition_alloc/page_allocator_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace performance_manager {

namespace {

using ::testing::IsEmpty;
using ::testing::Not;

using Mode = MemoryBallast::Mode;

constexpr char kAllocationSuccessHistogram[] =
    "PerformanceManager.MemoryBallast.AllocationSuccess";

constexpr base::ByteSize kSize = base::MiB(20);
constexpr base::TimeDelta kTouchInterval = base::Seconds(10);

// Returns the first byte of each page of `memory`.
std::vector<uint8_t> GetFirstBytesOfPages(base::span<const uint8_t> memory) {
  std::vector<uint8_t> bytes;
  for (size_t offset = 0; offset < memory.size();
       offset += base::GetPageSize()) {
    bytes.push_back(memory[offset]);
  }
  return bytes;
}

bool IsAllZeros(base::span<const uint8_t> memory) {
  return std::ranges::all_of(memory, [](uint8_t byte) { return byte == 0; });
}

class MemoryBallastTest : public testing::TestWithParam<Mode> {
 protected:
  MemoryBallast::Params GetParams() const {
    return {
        .mode = GetParam(),
        .size = kSize,
        .touch_interval = kTouchInterval,
    };
  }

  // Returns the number of pending tasks expected when the ballast is set up:
  // one for the touch timer, in the modes that have one.
  size_t GetExpectedPendingTaskCount() const {
    return GetParam() == Mode::kIdleWithTouchTimer || GetParam() == Mode::kWarm
               ? 1u
               : 0u;
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histogram_tester_;
};

}  // namespace

INSTANTIATE_TEST_SUITE_P(,
                         MemoryBallastTest,
                         testing::Values(Mode::kControl,
                                         Mode::kIdle,
                                         Mode::kIdleWithTouchTimer,
                                         Mode::kWarm),
                         [](const testing::TestParamInfo<Mode>& info)
                             -> std::string {
                           switch (info.param) {
                             case Mode::kControl:
                               return "Control";
                             case Mode::kIdle:
                               return "Idle";
                             case Mode::kIdleWithTouchTimer:
                               return "IdleWithTouchTimer";
                             case Mode::kWarm:
                               return "Warm";
                           }
                           NOTREACHED();
                         });

// Verifies the state after construction: a ballast of the requested size was
// allocated, it is held, except in control mode, where it was freed, and the
// touch timer only runs in the modes that touch memory.
TEST_P(MemoryBallastTest, StateAfterConstruction) {
  const MemoryBallast ballast(GetParams());
  histogram_tester_.ExpectUniqueSample(kAllocationSuccessHistogram, true, 1);
  EXPECT_EQ(GetParam() == Mode::kControl ? base::ByteSize() : kSize,
            base::ByteSize(ballast.ballast_for_testing().size()));
  EXPECT_EQ(GetExpectedPendingTaskCount(),
            task_environment_.GetPendingMainThreadTaskCount());
}

// Verifies that nothing is allocated when the size is zero, and that no touch
// timer is started.
TEST_P(MemoryBallastTest, ZeroSize) {
  MemoryBallast::Params params = GetParams();
  params.size = base::ByteSize();
  const MemoryBallast ballast(params);
  histogram_tester_.ExpectTotalCount(kAllocationSuccessHistogram, 0);
  EXPECT_THAT(ballast.ballast_for_testing(), IsEmpty());
  // A running touch timer would have a pending task.
  EXPECT_EQ(0u, task_environment_.GetPendingMainThreadTaskCount());
}

// Verifies that when the ballast can't be allocated, the failure is recorded,
// no ballast is held and no touch timer is started.
TEST_P(MemoryBallastTest, AllocationFailure) {
  MemoryBallast::Params params = GetParams();
  // Larger than the address space.
  params.size = base::GiB(1024u * 1024u * 1024u);
  const MemoryBallast ballast(params);
  histogram_tester_.ExpectUniqueSample(kAllocationSuccessHistogram, false, 1);
  EXPECT_THAT(ballast.ballast_for_testing(), IsEmpty());
  // A running touch timer would have a pending task.
  EXPECT_EQ(0u, task_environment_.GetPendingMainThreadTaskCount());
}

// Verifies that the first half of each page of the ballast is random, and the
// second half is zeros.
TEST_P(MemoryBallastTest, Fill) {
  const MemoryBallast ballast(GetParams());
  const base::span<const uint8_t> memory = ballast.ballast_for_testing();
  if (GetParam() == Mode::kControl) {
    // The ballast was filled by the same code as in the other modes, but it
    // was freed, so there is nothing to inspect.
    EXPECT_THAT(memory, IsEmpty());
    return;
  }
  ASSERT_THAT(memory, Not(IsEmpty()));

  // Bad pages are counted and reported once, rather than once per page.
  size_t non_random_half_count = 0;
  size_t non_zero_half_count = 0;
  const size_t page_size = base::GetPageSize();
  base::span<const uint8_t> previous_random_part;
  for (size_t offset = 0; offset < memory.size(); offset += page_size) {
    const auto [random_part, zero_part] =
        memory.subspan(offset, page_size).split_at(page_size / 2);
    // A random half can't realistically start or end with 8 zero bytes, or be
    // the same as the one of the previous page.
    if (IsAllZeros(random_part.first(8u)) || IsAllZeros(random_part.last(8u)) ||
        std::ranges::equal(random_part, previous_random_part)) {
      ++non_random_half_count;
    }
    if (!IsAllZeros(zero_part)) {
      ++non_zero_half_count;
    }
    previous_random_part = random_part;
  }
  EXPECT_EQ(0u, non_random_half_count);
  EXPECT_EQ(0u, non_zero_half_count);
}

// Verifies which memory is read by each touch, in each mode, by comparing what
// the touch reports having read (number of pages and sum of the first byte of
// each page) with the content of the memory expected to be touched in that
// mode. Also verifies that touches only happen every touch interval.
TEST_P(MemoryBallastTest, Touch) {
  const MemoryBallast ballast(GetParams());

  // Nothing is read before the touch interval elapses.
  task_environment_.FastForwardBy(kTouchInterval - base::Milliseconds(1));
  EXPECT_EQ(0u, ballast.last_touch_for_testing().page_count);

  task_environment_.FastForwardBy(base::Milliseconds(1));

  const size_t ballast_page_count = kSize.InBytes() / base::GetPageSize();
  size_t expected_page_count = 0;
  uint64_t expected_sum = 0;
  switch (GetParam()) {
    case Mode::kControl:
    case Mode::kIdle:
      // No touch timer: nothing is read.
      break;
    case Mode::kIdleWithTouchTimer:
      // One read per page of the ballast is done on the work buffer, which is
      // zero-initialized and never written.
      expected_page_count = ballast_page_count;
      break;
    case Mode::kWarm:
      // Each page of the ballast is read once. The first byte of a page is
      // random, so the sum can't realistically be 0 like in the case above.
      expected_page_count = ballast_page_count;
      for (uint8_t byte : GetFirstBytesOfPages(ballast.ballast_for_testing())) {
        expected_sum += byte;
      }
      EXPECT_NE(0u, expected_sum);
      break;
  }
  EXPECT_EQ(expected_page_count, ballast.last_touch_for_testing().page_count);
  EXPECT_EQ(expected_sum, ballast.last_touch_for_testing().sum);

  // The touch timer is still running after a touch.
  EXPECT_EQ(GetExpectedPendingTaskCount(),
            task_environment_.GetPendingMainThreadTaskCount());
}

// Verifies that a ballast is only created when the feature is enabled.
TEST(MemoryBallastCreateTest, FeatureState) {
  base::test::TaskEnvironment task_environment;
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kMemoryBallast);
    EXPECT_TRUE(MemoryBallast::CreateIfEnabled().is_null());
  }
  {
    base::test::ScopedFeatureList feature_list;
    // A size of zero avoids allocating memory on another thread in this test.
    feature_list.InitAndEnableFeatureWithParameters(kMemoryBallast,
                                                    {{"SizeMb", "0"}});
    base::SequenceBound<MemoryBallast> ballast =
        MemoryBallast::CreateIfEnabled();
    EXPECT_FALSE(ballast.is_null());
    // Wait for the ballast to be constructed on its sequence.
    ballast.FlushPostedTasksForTesting();
  }
}

// Verifies the params used when the feature is enabled without params.
TEST(MemoryBallastParamsTest, Default) {
  base::test::ScopedFeatureList feature_list(kMemoryBallast);
  const MemoryBallast::Params params = MemoryBallast::GetParamsFromFeature();
  EXPECT_EQ(Mode::kIdle, params.mode);
  EXPECT_EQ(base::MiB(100), params.size);
  EXPECT_EQ(base::Seconds(10), params.touch_interval);
}

// Verifies that each feature param is read, including every value of "Mode".
TEST(MemoryBallastParamsTest, Valid) {
  const struct {
    const char* name;
    Mode mode;
  } kModes[] = {
      {"control", Mode::kControl},
      {"idle", Mode::kIdle},
      {"idle_with_touch_timer", Mode::kIdleWithTouchTimer},
      {"warm", Mode::kWarm},
  };
  for (const auto& mode : kModes) {
    SCOPED_TRACE(mode.name);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kMemoryBallast,
        {{"Mode", mode.name}, {"SizeMb", "10"}, {"TouchInterval", "2m"}});
    const MemoryBallast::Params params = MemoryBallast::GetParamsFromFeature();
    EXPECT_EQ(mode.mode, params.mode);
    EXPECT_EQ(base::MiB(10), params.size);
    EXPECT_EQ(base::Minutes(2), params.touch_interval);
  }
}

// Verifies that out-of-range feature params are clamped: a negative size to 0,
// a size above the maximum to the maximum, and a touch interval under 1 second
// to 1 second.
TEST(MemoryBallastParamsTest, Clamped) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kMemoryBallast, {{"SizeMb", "-1"}, {"TouchInterval", "-5s"}});
    const MemoryBallast::Params params = MemoryBallast::GetParamsFromFeature();
    EXPECT_EQ(base::ByteSize(), params.size);
    EXPECT_EQ(base::Seconds(1), params.touch_interval);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(kMemoryBallast,
                                                    {{"SizeMb", "1000000"}});
    const MemoryBallast::Params params = MemoryBallast::GetParamsFromFeature();
    EXPECT_EQ(base::GiB(4), params.size);
  }
}

// Verifies that `SizePercent` sets the ballast size as a percentage of total
// physical memory, overrides `SizeMb` when non-negative, falls back to `SizeMb`
// when negative, aligns down to the page allocation granularity, and caps at
// the maximum size.
TEST(MemoryBallastParamsTest, SizePercent) {
  {
    base::test::ScopedAmountOfPhysicalMemoryOverride ram_override(
        base::MiB(1000));
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kMemoryBallast, {{"SizeMb", "50"}, {"SizePercent", "15"}});
    EXPECT_EQ(base::MiB(150), MemoryBallast::GetParamsFromFeature().size);
  }
  {
    base::test::ScopedAmountOfPhysicalMemoryOverride ram_override(
        base::MiB(1000));
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kMemoryBallast, {{"SizeMb", "50"}, {"SizePercent", "0"}});
    EXPECT_EQ(base::ByteSize(), MemoryBallast::GetParamsFromFeature().size);
  }
  {
    base::test::ScopedAmountOfPhysicalMemoryOverride ram_override(
        base::MiB(1000));
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kMemoryBallast, {{"SizeMb", "50"}, {"SizePercent", "-1"}});
    EXPECT_EQ(base::MiB(50), MemoryBallast::GetParamsFromFeature().size);
  }
  {
    base::test::ScopedAmountOfPhysicalMemoryOverride ram_override(base::GiB(1));
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(kMemoryBallast,
                                                    {{"SizePercent", "1"}});
    const uint64_t expected_bytes = base::bits::AlignDown<uint64_t>(
        base::GiB(1).InBytes() / 100u,
        partition_alloc::internal::PageAllocationGranularity());
    EXPECT_EQ(base::ByteSize(expected_bytes),
              MemoryBallast::GetParamsFromFeature().size);
  }
  {
    base::test::ScopedAmountOfPhysicalMemoryOverride ram_override(
        base::GiB(100));
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(kMemoryBallast,
                                                    {{"SizePercent", "10"}});
    EXPECT_EQ(base::GiB(4), MemoryBallast::GetParamsFromFeature().size);
  }
  {
    base::test::ScopedAmountOfPhysicalMemoryOverride ram_override(
        base::GiB(64));
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kMemoryBallast, {{"SizePercent", "2147483647"}});
    EXPECT_EQ(base::GiB(4), MemoryBallast::GetParamsFromFeature().size);
  }
}

}  // namespace performance_manager
