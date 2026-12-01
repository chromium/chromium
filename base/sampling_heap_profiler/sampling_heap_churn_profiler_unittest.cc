// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/sampling_heap_profiler/sampling_heap_churn_profiler.h"

#include <stdlib.h>

#include <algorithm>
#include <limits>
#include <vector>

#include "base/allocator/dispatcher/dispatcher.h"
#include "base/allocator/dispatcher/notification_data.h"
#include "base/allocator/dispatcher/subsystem.h"
#include "base/sampling_heap_profiler/poisson_allocation_sampler.h"
#include "base/sampling_heap_profiler/sampling_heap_profiler.h"
#include "base/test/gtest_util.h"
#include "build/build_config.h"
#include "partition_alloc/shim/allocator_shim.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base {

using ScopedSuppressRandomnessForTesting =
    PoissonAllocationSampler::ScopedSuppressRandomnessForTesting;
using base::allocator::dispatcher::AllocationNotificationData;
using base::allocator::dispatcher::AllocationSubsystem;
using base::allocator::dispatcher::FreeNotificationData;

class SamplingHeapChurnProfilerTest : public ::testing::Test {
 public:
  void SetUp() override {
#if BUILDFLAG(IS_APPLE)
    allocator_shim::InitializeAllocatorShim();
#endif
    SamplingHeapProfiler::Init();

    ASSERT_FALSE(PoissonAllocationSampler::AreHookedSamplesMuted());
    ASSERT_FALSE(PoissonAllocationSampler::ScopedMuteThreadSamples::IsMuted());
    ASSERT_FALSE(ScopedSuppressRandomnessForTesting::IsSuppressed());

    allocator::dispatcher::Dispatcher::GetInstance().InitializeForTesting(
        PoissonAllocationSampler::Get());
  }

  void TearDown() override {
    allocator::dispatcher::Dispatcher::GetInstance().ResetForTesting();
  }
};

using SamplingHeapChurnProfilerDeathTest = SamplingHeapChurnProfilerTest;

TEST_F(SamplingHeapChurnProfilerTest, StartStop) {
  auto* heap_profiler = SamplingHeapProfiler::Get();
  auto& churn_profiler = heap_profiler->churn_profiler();
  auto session1 = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);
  auto session2 = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);
  churn_profiler.Start(*session1);
  churn_profiler.Start(*session2);
  heap_profiler->Stop(*session1);
  heap_profiler->Stop(*session2);
}

// SamplingHeapProfiler::Stop() also stops churn collection for the session,
// and works for sessions that never started churn collection.
TEST_F(SamplingHeapChurnProfilerTest, HeapProfilerStopStopsChurn) {
  ScopedSuppressRandomnessForTesting suppress;
  auto* sampler = PoissonAllocationSampler::Get();
  sampler->SetSamplingInterval(1024);

  auto* heap_profiler = SamplingHeapProfiler::Get();
  auto& churn_profiler = heap_profiler->churn_profiler();

  auto churn_session = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);
  churn_profiler.Start(*churn_session, /*subsampling_chance=*/1.0);
  // Keeps the sampler running after `churn_session` stops.
  auto heap_only_session = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);

  void* const kAddress1 = reinterpret_cast<void*>(0x1111);
  sampler->OnAllocation(AllocationNotificationData(
      kAddress1, 1024, nullptr, AllocationSubsystem::kManualForTesting));
  sampler->OnFree(
      FreeNotificationData(kAddress1, AllocationSubsystem::kManualForTesting));

  // Stopping the heap profiler session discards its pending churn samples.
  heap_profiler->Stop(*churn_session);
  EXPECT_TRUE(churn_profiler.TakeSamples(*churn_session).empty());

  // Frees after the session stopped are not recorded for it.
  void* const kAddress2 = reinterpret_cast<void*>(0x2222);
  sampler->OnAllocation(AllocationNotificationData(
      kAddress2, 2048, nullptr, AllocationSubsystem::kManualForTesting));
  sampler->OnFree(
      FreeNotificationData(kAddress2, AllocationSubsystem::kManualForTesting));
  EXPECT_TRUE(churn_profiler.TakeSamples(*churn_session).empty());

  heap_profiler->Stop(*heap_only_session);
}

TEST_F(SamplingHeapChurnProfilerTest, RecordAllocFree) {
  ScopedSuppressRandomnessForTesting suppress;
  auto* sampler = PoissonAllocationSampler::Get();
  sampler->SetSamplingInterval(1024);

  auto* heap_profiler = SamplingHeapProfiler::Get();
  auto& churn_profiler = heap_profiler->churn_profiler();

  auto session = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);
  churn_profiler.Start(*session, /*subsampling_chance=*/1.0);

  void* const kAddress = reinterpret_cast<void*>(0x1234);
  sampler->OnAllocation(AllocationNotificationData(
      kAddress, 10000, nullptr, AllocationSubsystem::kManualForTesting));
  sampler->OnFree(
      FreeNotificationData(kAddress, AllocationSubsystem::kManualForTesting));

  std::vector<SamplingHeapProfiler::Sample> samples =
      churn_profiler.TakeSamples(*session);
  EXPECT_EQ(1u, samples.size());
  if (!samples.empty()) {
    EXPECT_EQ(10000u, samples[0].size);
    EXPECT_EQ(AllocationSubsystem::kManualForTesting, samples[0].allocator);
  }

  // TakeSamples() should clear accumulated churn samples for this session.
  EXPECT_TRUE(churn_profiler.TakeSamples(*session).empty());

  heap_profiler->Stop(*session);
}

TEST_F(SamplingHeapChurnProfilerTest, TakeSamples) {
  ScopedSuppressRandomnessForTesting suppress;
  auto* sampler = PoissonAllocationSampler::Get();
  sampler->SetSamplingInterval(1024);

  auto* heap_profiler = SamplingHeapProfiler::Get();
  auto& churn_profiler = heap_profiler->churn_profiler();

  auto session = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);
  churn_profiler.Start(*session, /*subsampling_chance=*/1.0);

  void* const kAddress1 = reinterpret_cast<void*>(0x1111);
  sampler->OnAllocation(AllocationNotificationData(
      kAddress1, 1024, nullptr, AllocationSubsystem::kManualForTesting));
  sampler->OnFree(
      FreeNotificationData(kAddress1, AllocationSubsystem::kManualForTesting));

  std::vector<SamplingHeapProfiler::Sample> samples =
      churn_profiler.TakeSamples(*session);
  ASSERT_EQ(1u, samples.size());
  EXPECT_EQ(1024u, samples[0].size);

  EXPECT_TRUE(churn_profiler.TakeSamples(*session).empty());

  heap_profiler->Stop(*session);
}

TEST_F(SamplingHeapChurnProfilerTest, MultipleSessions) {
  ScopedSuppressRandomnessForTesting suppress;
  auto* sampler = PoissonAllocationSampler::Get();
  sampler->SetSamplingInterval(1024);

  auto* heap_profiler = SamplingHeapProfiler::Get();
  auto& churn_profiler = heap_profiler->churn_profiler();

  auto session1 = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);
  churn_profiler.Start(*session1, /*subsampling_chance=*/1.0);

  void* const kAddress1 = reinterpret_cast<void*>(0x1111);
  sampler->OnAllocation(AllocationNotificationData(
      kAddress1, 1024, nullptr, AllocationSubsystem::kManualForTesting));
  sampler->OnFree(
      FreeNotificationData(kAddress1, AllocationSubsystem::kManualForTesting));

  auto session2 = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kInteractive);
  churn_profiler.Start(*session2, /*subsampling_chance=*/1.0);

  void* const kAddress2 = reinterpret_cast<void*>(0x2222);
  sampler->OnAllocation(AllocationNotificationData(
      kAddress2, 2048, nullptr, AllocationSubsystem::kManualForTesting));
  sampler->OnFree(
      FreeNotificationData(kAddress2, AllocationSubsystem::kManualForTesting));

  // Session 1 should see both freed allocations.
  std::vector<SamplingHeapProfiler::Sample> samples1 =
      churn_profiler.TakeSamples(*session1);
  ASSERT_EQ(2u, samples1.size());
  EXPECT_EQ(1024u, samples1[0].size);
  EXPECT_EQ(2048u, samples1[1].size);
  EXPECT_TRUE(churn_profiler.TakeSamples(*session1).empty());

  // Session 2 should still see the second freed allocation (not stolen by
  // Session 1, and excluding the first allocation freed before Session 2).
  std::vector<SamplingHeapProfiler::Sample> samples2 =
      churn_profiler.TakeSamples(*session2);
  ASSERT_EQ(1u, samples2.size());
  EXPECT_EQ(2048u, samples2[0].size);
  EXPECT_TRUE(churn_profiler.TakeSamples(*session2).empty());

  heap_profiler->Stop(*session1);
  heap_profiler->Stop(*session2);
}

// Sessions share a single random roll per freed sample: sessions with equal
// subsampling chances record identical samples, and sessions with a lower
// chance record a subset of the samples recorded by higher-chance sessions.
// This must also hold for sessions whose chance is below the maximum.
TEST_F(SamplingHeapChurnProfilerTest, SubsamplingSharesRollAcrossSessions) {
  auto* heap_profiler = SamplingHeapProfiler::Get();
  auto& churn_profiler = heap_profiler->churn_profiler();

  auto session_half_a = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);
  auto session_half_b = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);
  auto session_quarter_a = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);
  auto session_quarter_b = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);
  churn_profiler.Start(*session_half_a, /*subsampling_chance=*/0.5);
  churn_profiler.Start(*session_half_b, /*subsampling_chance=*/0.5);
  churn_profiler.Start(*session_quarter_a, /*subsampling_chance=*/0.25);
  churn_profiler.Start(*session_quarter_b, /*subsampling_chance=*/0.25);

  constexpr size_t kNumFrees = 1000;
  for (size_t i = 1; i <= kNumFrees; ++i) {
    SamplingHeapProfiler::Sample sample(/*size=*/i, /*total=*/i);
    sample.allocator = AllocationSubsystem::kManualForTesting;
    churn_profiler.RecordAllocFreeSubsampled(sample);
  }

  // Returns the sizes of the manually recorded samples, in recording order
  // (which is increasing). Ignores samples of real allocations that may have
  // been sampled and freed while the test was running.
  auto take_manual_sizes = [&](const SamplingHeapProfiler::Session& session,
                               size_t expected_total_multiplier) {
    std::vector<size_t> sizes;
    for (const auto& sample : churn_profiler.TakeSamples(session)) {
      if (sample.allocator != AllocationSubsystem::kManualForTesting) {
        continue;
      }
      EXPECT_EQ(sample.size * expected_total_multiplier, sample.total);
      sizes.push_back(sample.size);
    }
    return sizes;
  };
  const std::vector<size_t> half_a =
      take_manual_sizes(*session_half_a, /*expected_total_multiplier=*/2);
  const std::vector<size_t> half_b =
      take_manual_sizes(*session_half_b, /*expected_total_multiplier=*/2);
  const std::vector<size_t> quarter_a =
      take_manual_sizes(*session_quarter_a, /*expected_total_multiplier=*/4);
  const std::vector<size_t> quarter_b =
      take_manual_sizes(*session_quarter_b, /*expected_total_multiplier=*/4);

  EXPECT_FALSE(quarter_a.empty());
  EXPECT_LT(quarter_a.size(), half_a.size());
  EXPECT_EQ(half_a, half_b);
  EXPECT_EQ(quarter_a, quarter_b);
  EXPECT_TRUE(std::ranges::includes(half_a, quarter_a));

  heap_profiler->Stop(*session_half_a);
  heap_profiler->Stop(*session_half_b);
  heap_profiler->Stop(*session_quarter_a);
  heap_profiler->Stop(*session_quarter_b);
}

// Start() rejects subsampling chances outside of (0, 1].
TEST_F(SamplingHeapChurnProfilerDeathTest,
       StartRejectsInvalidSubsamplingChance) {
  auto* heap_profiler = SamplingHeapProfiler::Get();
  auto& churn_profiler = heap_profiler->churn_profiler();
  auto session = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);

  EXPECT_CHECK_DEATH(churn_profiler.Start(*session, 0.0));
  EXPECT_CHECK_DEATH(churn_profiler.Start(*session, -0.5));
  EXPECT_CHECK_DEATH(churn_profiler.Start(*session, 1.5));
  EXPECT_CHECK_DEATH(
      churn_profiler.Start(*session, std::numeric_limits<double>::quiet_NaN()));

  heap_profiler->Stop(*session);
}

// Scaling a sample's total by the inverse subsampling chance saturates instead
// of overflowing size_t.
TEST_F(SamplingHeapChurnProfilerTest, ScaledTotalSaturates) {
  ScopedSuppressRandomnessForTesting suppress;
  auto* heap_profiler = SamplingHeapProfiler::Get();
  auto& churn_profiler = heap_profiler->churn_profiler();
  auto session = heap_profiler->Start(
      base::ByteSize(1024), SamplingHeapProfiler::Priority::kBackground);
  churn_profiler.Start(*session, /*subsampling_chance=*/0.5);

  constexpr size_t kMaxTotal = std::numeric_limits<size_t>::max();
  SamplingHeapProfiler::Sample sample(/*size=*/1, /*total=*/kMaxTotal);
  sample.allocator = AllocationSubsystem::kManualForTesting;
  churn_profiler.RecordAllocFreeSubsampled(sample);

  // Ignore samples of real allocations that may have been sampled and freed
  // while the test was running.
  size_t num_manual_samples = 0;
  for (const auto& recorded : churn_profiler.TakeSamples(*session)) {
    if (recorded.allocator == AllocationSubsystem::kManualForTesting) {
      ++num_manual_samples;
      EXPECT_EQ(kMaxTotal, recorded.total);
    }
  }
  EXPECT_EQ(1u, num_manual_samples);

  heap_profiler->Stop(*session);
}

}  // namespace base
