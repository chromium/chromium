// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/memory_pressure/system_memory_pressure_evaluator_android.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/check_op.h"
#include "base/numerics/clamped_math.h"
#include "base/numerics/safe_conversions.h"
#include "components/memory_pressure/memory_pressure_voter.h"

namespace memory_pressure {

namespace features {

BASE_FEATURE(kAndroidMemoryPressureEvaluator,
             base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace features

namespace {

// Ratio between moderate and critical thresholds. Critical thresholds are
// derived by dividing moderate thresholds by 1.5 (two-thirds of moderate) so
// moderate pressure triggers early enough to shed memory before critical.
constexpr double kModerateToCriticalRatio = 1.5;

constexpr SystemMemoryPressureEvaluatorAndroid::MemoryLevels
    kDefaultModerateThreshold{
        .available_bytes = base::MiB(300),
        .swap_free_pct = 23,
        .file_cache_bytes = base::MiB(300),
    };

constexpr SystemMemoryPressureEvaluatorAndroid::Thresholds kDefaultThresholds{
    .moderate = kDefaultModerateThreshold,
    .critical = kDefaultModerateThreshold / kModerateToCriticalRatio,
    .hysteresis =
        {
            .available_bytes = base::MiB(50),
            .swap_free_pct = 5,
            .file_cache_bytes = base::MiB(50),
        },
};

using MemoryLevels = SystemMemoryPressureEvaluatorAndroid::MemoryLevels;

// Returns recovery thresholds shifted upward by `hysteresis`. Preserves an
// unset `swap_free_pct` and caps swap recovery at 99% so 100% free swap can
// always clear pressure.
MemoryLevels ApplyHysteresis(const MemoryLevels& threshold,
                             const MemoryLevels& hysteresis) {
  std::optional<int> recovery_swap;
  if (threshold.swap_free_pct) {
    // Cap at 99% because Breaches() uses `<=`; capping below 100% ensures 100%
    // free swap always clears pressure.
    constexpr int kMaxRecoverySwapPct = 99;
    recovery_swap =
        std::min<int>(base::ClampAdd<int>(*threshold.swap_free_pct,
                                          hysteresis.swap_free_pct.value_or(0)),
                      kMaxRecoverySwapPct);
  }
  return {
      .available_bytes = threshold.available_bytes + hysteresis.available_bytes,
      .swap_free_pct = recovery_swap,
      .file_cache_bytes =
          threshold.file_cache_bytes + hysteresis.file_cache_bytes,
  };
}

// Returns true if `current` breaches `limit` (low available physical memory, or
// both low free swap and low file cache).
bool Breaches(const MemoryLevels& current, const MemoryLevels& limit) {
  // Gate swap pressure on low file cache so full ZRAM with ample clean
  // page cache does not false-positive; keep available RAM as a fallback.
  const bool swap_breached = current.swap_free_pct && limit.swap_free_pct &&
                             *current.swap_free_pct <= *limit.swap_free_pct;
  const bool file_cache_breached =
      current.file_cache_bytes <= limit.file_cache_bytes;
  return current.available_bytes <= limit.available_bytes ||
         (swap_breached && file_cache_breached);
}

}  // namespace

// static
SystemMemoryPressureEvaluatorAndroid::MemoryLevels
SystemMemoryPressureEvaluatorAndroid::MemoryLevels::FromMemorySample(
    const base::AvailableMemoryMonitor::MemorySample& sample) {
  std::optional<int> swap_free_pct;
  if (sample.total_swap_bytes.is_positive()) {
    swap_free_pct = std::clamp(
        base::saturated_cast<int>((sample.available_swap_bytes.InBytesF() /
                                   sample.total_swap_bytes.InBytesF()) *
                                  100.0),
        0, 100);
  }
  return {
      .available_bytes = sample.available_physical_bytes,
      .swap_free_pct = swap_free_pct,
      .file_cache_bytes = sample.file_cache_bytes,
  };
}

// static
std::unique_ptr<SystemMemoryPressureEvaluatorAndroid>
SystemMemoryPressureEvaluatorAndroid::CreateWithDefaults(
    std::unique_ptr<MemoryPressureVoter> voter) {
  return std::make_unique<SystemMemoryPressureEvaluatorAndroid>(
      kDefaultThresholds, std::move(voter));
}

SystemMemoryPressureEvaluatorAndroid::SystemMemoryPressureEvaluatorAndroid(
    Thresholds thresholds,
    std::unique_ptr<MemoryPressureVoter> voter)
    : AvailableMemoryMonitorEvaluator(std::move(voter)),
      thresholds_(thresholds) {
  DCHECK_LE(thresholds_.critical.available_bytes,
            thresholds_.moderate.available_bytes);
  DCHECK_LE(thresholds_.critical.file_cache_bytes,
            thresholds_.moderate.file_cache_bytes);
  if (thresholds_.critical.swap_free_pct &&
      thresholds_.moderate.swap_free_pct) {
    DCHECK_LE(*thresholds_.critical.swap_free_pct,
              *thresholds_.moderate.swap_free_pct);
  }
}

SystemMemoryPressureEvaluatorAndroid::~SystemMemoryPressureEvaluatorAndroid() =
    default;

base::MemoryPressureLevel
SystemMemoryPressureEvaluatorAndroid::CalculateCurrentPressureLevel(
    const base::AvailableMemoryMonitor::MemorySample& sample) {
  const MemoryLevels current = MemoryLevels::FromMemorySample(sample);

  const base::MemoryPressureLevel prev = current_vote();

  const std::pair<base::MemoryPressureLevel, MemoryLevels> thresholds[] = {
      {base::MEMORY_PRESSURE_LEVEL_CRITICAL, thresholds_.critical},
      {base::MEMORY_PRESSURE_LEVEL_MODERATE, thresholds_.moderate},
  };
  for (const auto& [level, threshold] : thresholds) {
    // Apply hysteresis when stepping down from an active pressure level so
    // borderline oscillations around the threshold do not flap listeners.
    const MemoryLevels limit =
        prev >= level ? ApplyHysteresis(threshold, thresholds_.hysteresis)
                      : threshold;
    if (Breaches(current, limit)) {
      return level;
    }
  }

  return base::MEMORY_PRESSURE_LEVEL_NONE;
}

}  // namespace memory_pressure
