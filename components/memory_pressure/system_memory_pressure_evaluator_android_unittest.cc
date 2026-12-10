// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/memory_pressure/system_memory_pressure_evaluator_android.h"

#include <cstdint>
#include <optional>

#include "base/byte_size.h"
#include "base/memory/available_memory_monitor.h"
#include "base/memory/memory_pressure_level.h"
#include "base/test/task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace memory_pressure {

namespace {

constexpr auto kNone = base::MEMORY_PRESSURE_LEVEL_NONE;
constexpr auto kModerate = base::MEMORY_PRESSURE_LEVEL_MODERATE;
constexpr auto kCritical = base::MEMORY_PRESSURE_LEVEL_CRITICAL;

constexpr SystemMemoryPressureEvaluatorAndroid::Thresholds kTestThresholds{
    .moderate = {base::MiB(300), 20, base::MiB(450)},
    .critical = {base::MiB(200), 15, base::MiB(300)},
    .hysteresis = {base::MiB(50), 5, base::MiB(50)},
};

class TestEvaluator : public SystemMemoryPressureEvaluatorAndroid {
 public:
  explicit TestEvaluator(Thresholds thresholds = kTestThresholds)
      : SystemMemoryPressureEvaluatorAndroid(thresholds, /*voter=*/nullptr) {
    StopObserving();
  }

  base::MemoryPressureLevel Evaluate(uint64_t avail_phys_mb,
                                     uint64_t avail_swap_mb,
                                     uint64_t total_swap_mb,
                                     uint64_t file_cache_mb = 100) {
    CheckMemoryPressure({
        .available_physical_bytes = base::MiB(avail_phys_mb),
        .available_swap_bytes = base::MiB(avail_swap_mb),
        .total_swap_bytes = base::MiB(total_swap_mb),
        .file_cache_bytes = base::MiB(file_cache_mb),
    });
    return current_vote();
  }
};

class SystemMemoryPressureEvaluatorAndroidTest : public testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_;
};

TEST_F(SystemMemoryPressureEvaluatorAndroidTest,
       SwapAndFileCacheGateRequiresBoth) {
  TestEvaluator eval;
  // Healthy baseline, low swap alone, and low file cache alone stay NONE.
  EXPECT_EQ(kNone, eval.Evaluate(800, 800, 1000, /*file_cache_mb=*/700));
  EXPECT_EQ(kNone, eval.Evaluate(800, 100, 1000, /*file_cache_mb=*/700));
  EXPECT_EQ(kNone, eval.Evaluate(800, 800, 1000, /*file_cache_mb=*/100));
  // Both low triggers MODERATE, then CRITICAL.
  EXPECT_EQ(kModerate, eval.Evaluate(800, 180, 1000, /*file_cache_mb=*/400));
  EXPECT_EQ(kCritical, eval.Evaluate(800, 100, 1000, /*file_cache_mb=*/250));
}

TEST_F(SystemMemoryPressureEvaluatorAndroidTest, FileCacheRecoveryHysteresis) {
  TestEvaluator eval;
  // CRITICAL (<=300) holds through 350, MODERATE (<=450) through 500, clears
  // at 501 MiB even while swap stays at 10%.
  EXPECT_EQ(kCritical, eval.Evaluate(800, 100, 1000, /*file_cache_mb=*/250));
  EXPECT_EQ(kCritical, eval.Evaluate(800, 100, 1000, /*file_cache_mb=*/350));
  EXPECT_EQ(kModerate, eval.Evaluate(800, 100, 1000, /*file_cache_mb=*/351));
  EXPECT_EQ(kModerate, eval.Evaluate(800, 100, 1000, /*file_cache_mb=*/500));
  EXPECT_EQ(kNone, eval.Evaluate(800, 100, 1000, /*file_cache_mb=*/501));
}

TEST_F(SystemMemoryPressureEvaluatorAndroidTest,
       SwapPressureTriggersWithHysteresis) {
  TestEvaluator eval;
  // MODERATE at 20%, CRITICAL at 15%; holds CRITICAL through 20%, MODERATE
  // through 25%, clears at 26%.
  EXPECT_EQ(kModerate, eval.Evaluate(800, 200, 1000));
  EXPECT_EQ(kCritical, eval.Evaluate(800, 150, 1000));
  EXPECT_EQ(kCritical, eval.Evaluate(800, 200, 1000));
  EXPECT_EQ(kModerate, eval.Evaluate(800, 210, 1000));
  EXPECT_EQ(kModerate, eval.Evaluate(800, 250, 1000));
  EXPECT_EQ(kNone, eval.Evaluate(800, 260, 1000));
}

TEST_F(SystemMemoryPressureEvaluatorAndroidTest,
       PhysicalRamFallbackWithAndWithoutSwap) {
  TestEvaluator eval;
  // Enters MODERATE at 300 MiB, CRITICAL at 200 MiB (hysteresis=50 MiB).
  EXPECT_EQ(kModerate, eval.Evaluate(300, 4000, 5000));
  EXPECT_EQ(kCritical, eval.Evaluate(200, 4000, 5000));
  EXPECT_EQ(kCritical, eval.Evaluate(250, 4000, 5000));
  EXPECT_EQ(kModerate, eval.Evaluate(251, 4000, 5000));
  EXPECT_EQ(kModerate, eval.Evaluate(350, 4000, 5000));
  EXPECT_EQ(kNone, eval.Evaluate(351, 4000, 5000));
  // Zero configured swap ignores swap thresholds and falls back to RAM.
  EXPECT_EQ(kNone, eval.Evaluate(400, 0, 0));
  EXPECT_EQ(kCritical, eval.Evaluate(150, 0, 0));
}

TEST_F(SystemMemoryPressureEvaluatorAndroidTest,
       ApplyHysteresisPreservesUnsetSwapAndCapsAt99) {
  auto unset_swap = kTestThresholds;
  unset_swap.moderate.swap_free_pct = std::nullopt;
  unset_swap.critical.swap_free_pct = std::nullopt;
  TestEvaluator eval(unset_swap);
  // Swap stays ignored during hysteresis recovery instead of conjuring 5%.
  EXPECT_EQ(kCritical, eval.Evaluate(150, 10, 1000));
  EXPECT_EQ(kNone, eval.Evaluate(400, 10, 1000));

  // High swap override (99%) + 5% hysteresis caps at 99% so 100% recovers.
  auto high_swap = kTestThresholds;
  high_swap.moderate.swap_free_pct = 99;
  high_swap.critical.swap_free_pct = 98;
  TestEvaluator high_eval(high_swap);
  EXPECT_EQ(kCritical, high_eval.Evaluate(800, 980, 1000));
  EXPECT_EQ(kNone, high_eval.Evaluate(800, 1000, 1000));
}

}  // namespace

}  // namespace memory_pressure
