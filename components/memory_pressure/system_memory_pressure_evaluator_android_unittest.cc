// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/memory_pressure/system_memory_pressure_evaluator_android.h"

#include <cstdint>
#include <limits>
#include <optional>

#include "base/android/application_status_listener.h"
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
    .moderate = {base::MiB(300), 25, base::MiB(450)},
    .critical = {base::MiB(200), 15, base::MiB(300)},
    .hysteresis = {base::MiB(50), 5, base::MiB(50)},
};

class TestEvaluator : public SystemMemoryPressureEvaluatorAndroid {
 public:
  explicit TestEvaluator(Thresholds thresholds = kTestThresholds)
      : SystemMemoryPressureEvaluatorAndroid(thresholds, /*voter=*/nullptr) {
    StopObserving();
  }

  using SystemMemoryPressureEvaluatorAndroid::OnApplicationStateChange;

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
  // MODERATE at 25%, CRITICAL at 15%; holds CRITICAL through 20%, MODERATE
  // through 30%, clears at 31%.
  EXPECT_EQ(kModerate, eval.Evaluate(800, 250, 1000));
  EXPECT_EQ(kCritical, eval.Evaluate(800, 150, 1000));
  EXPECT_EQ(kCritical, eval.Evaluate(800, 200, 1000));
  EXPECT_EQ(kModerate, eval.Evaluate(800, 210, 1000));
  EXPECT_EQ(kModerate, eval.Evaluate(800, 300, 1000));
  EXPECT_EQ(kNone, eval.Evaluate(800, 310, 1000));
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
  high_swap.critical.swap_free_pct = 93;
  TestEvaluator high_eval(high_swap);
  EXPECT_EQ(kCritical, high_eval.Evaluate(800, 930, 1000));
  EXPECT_EQ(kModerate, high_eval.Evaluate(800, 990, 1000));
  EXPECT_EQ(kNone, high_eval.Evaluate(800, 1000, 1000));
}

TEST_F(SystemMemoryPressureEvaluatorAndroidTest,
       ComputeThresholdsRespectsInvariantsAndLmkdHeadroom) {
  using Thresholds = SystemMemoryPressureEvaluatorAndroid::Thresholds;
  auto thresholds = [](base::ByteSize total_ram,
                       std::optional<unsigned int> lmkd_swap_free_low_pct,
                       std::optional<base::ByteSize> lmkd_filecache_min) {
    const Thresholds t =
        SystemMemoryPressureEvaluatorAndroid::ComputeThresholds(
            total_ram, lmkd_swap_free_low_pct, lmkd_filecache_min);
    EXPECT_TRUE(t.critical.swap_free_pct.has_value());
    EXPECT_TRUE(t.moderate.swap_free_pct.has_value());
    if (t.critical.swap_free_pct && t.moderate.swap_free_pct) {
      EXPECT_GT(t.critical.swap_free_pct.value(), 0);
      EXPECT_LT(t.critical.swap_free_pct.value(),
                t.moderate.swap_free_pct.value());
      EXPECT_LT(t.moderate.swap_free_pct.value(), 100);
    }
    EXPECT_GT(t.critical.file_cache_bytes, base::ByteSize(0));
    EXPECT_LT(t.critical.file_cache_bytes, t.moderate.file_cache_bytes);
    // Verify the evaluator's constructor CHECK invariants accept `t`.
    TestEvaluator eval(t);
    return t;
  };

  // Unset properties fall back to valid defaults.
  thresholds(base::GiB(4), std::nullopt, std::nullopt);

  // Mid-range lmkd swap triggers before lmkd kills and scales monotonically.
  const Thresholds low_swap = thresholds(base::GiB(4), 15, std::nullopt);
  const Thresholds high_swap = thresholds(base::GiB(4), 25, std::nullopt);
  EXPECT_GT(low_swap.critical.swap_free_pct.value(), 15);
  EXPECT_GT(high_swap.critical.swap_free_pct.value(), 25);
  EXPECT_GT(high_swap.critical.swap_free_pct.value(),
            low_swap.critical.swap_free_pct.value());

  // Larger RAM scales file cache monotonically and caps on high-RAM devices.
  const Thresholds ram_4g =
      thresholds(base::GiB(4), std::nullopt, std::nullopt);
  const Thresholds ram_8g =
      thresholds(base::GiB(8), std::nullopt, std::nullopt);
  const Thresholds ram_16g =
      thresholds(base::GiB(16), std::nullopt, std::nullopt);
  const Thresholds ram_64g =
      thresholds(base::GiB(64), std::nullopt, std::nullopt);
  EXPECT_GT(ram_8g.moderate.file_cache_bytes, ram_4g.moderate.file_cache_bytes);
  EXPECT_EQ(ram_16g.moderate.file_cache_bytes,
            ram_64g.moderate.file_cache_bytes);

  // High lmkd filecache_min overrides the 4 GiB default with headroom.
  const Thresholds unset_fc =
      thresholds(base::GiB(4), std::nullopt, std::nullopt);
  const Thresholds lmkd_fc =
      thresholds(base::GiB(4), std::nullopt, base::MiB(200));
  EXPECT_GT(lmkd_fc.moderate.file_cache_bytes, base::MiB(200));
  EXPECT_GT(lmkd_fc.moderate.file_cache_bytes,
            unset_fc.moderate.file_cache_bytes);

  // Extreme and overflowing property values saturate safely.
  for (unsigned int extreme_swap :
       {0u, static_cast<unsigned int>(std::numeric_limits<int>::max()) - 2,
        std::numeric_limits<unsigned int>::max()}) {
    thresholds(base::GiB(4), extreme_swap, base::ByteSize(0));
    thresholds(base::GiB(4), extreme_swap, base::ByteSize::Max());
  }
}

TEST_F(SystemMemoryPressureEvaluatorAndroidTest,
       PausesObservationAndResetsVoteWhenBackgrounded) {
  TestEvaluator eval;
  EXPECT_EQ(kCritical, eval.Evaluate(100, 500, 1000));
  EXPECT_TRUE(eval.is_observing_for_testing());

  eval.OnApplicationStateChange(
      base::android::APPLICATION_STATE_HAS_STOPPED_ACTIVITIES);
  EXPECT_FALSE(eval.is_observing_for_testing());
  EXPECT_EQ(kNone, eval.current_vote());

  eval.OnApplicationStateChange(
      base::android::APPLICATION_STATE_HAS_RUNNING_ACTIVITIES);
  EXPECT_TRUE(eval.is_observing_for_testing());
}

}  // namespace

}  // namespace memory_pressure
