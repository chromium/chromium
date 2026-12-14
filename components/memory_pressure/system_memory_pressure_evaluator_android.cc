// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/memory_pressure/system_memory_pressure_evaluator_android.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/numerics/clamped_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/cstring_view.h"
#include "base/strings/string_number_conversions.h"
#include "base/system/sys_info.h"
#include "components/memory_pressure/memory_pressure_voter.h"

namespace memory_pressure {

namespace features {

BASE_FEATURE(kAndroidMemoryPressureEvaluator,
             base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace features

namespace {

std::optional<unsigned int> ReadSystemPropertyUint(base::cstring_view name) {
  if (auto parsed =
          base::SysInfo::GetAndroidSystemProperty<std::optional<unsigned int>>(
              name, [](std::string_view value) -> std::optional<unsigned int> {
                unsigned int result = 0;
                return base::StringToUint(value, &result)
                           ? std::make_optional(result)
                           : std::nullopt;
              })) {
    return *parsed;
  }
  return std::nullopt;
}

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
SystemMemoryPressureEvaluatorAndroid::Thresholds
SystemMemoryPressureEvaluatorAndroid::ComputeThresholds(
    base::ByteSize total_physical_memory,
    std::optional<unsigned int> lmkd_swap_free_low_pct,
    std::optional<base::ByteSize> lmkd_filecache_min) {
  Thresholds t = kDefaultThresholds;

  // File cache: max(5% MemTotal, 2x ro.lmk.filecache_min_kb) in [300, 600] MiB
  // for moderate.
  const base::ByteSize lmkd_fc = lmkd_filecache_min.value_or(base::ByteSize());
  // Guard `* 2` against ByteSize's CheckedNumeric int64_t overflow.
  const base::ByteSize lmkd_target = lmkd_fc >= base::ByteSize::Max() / 2
                                         ? base::ByteSize::Max()
                                         : lmkd_fc * 2;
  t.moderate.file_cache_bytes =
      std::clamp(std::max(total_physical_memory * 0.05, lmkd_target),
                 base::MiB(300), base::MiB(600));
  t.critical.file_cache_bytes =
      t.moderate.file_cache_bytes / kModerateToCriticalRatio;

  // Swap: lmkd + 5% in [15%, 30%] for critical, scaled up by
  // kModerateToCriticalRatio for moderate. The 15% critical floor keeps the
  // moderate-critical gap (>= 7%) strictly larger than swap hysteresis (5%) so
  // critical pressure does not hold past the moderate threshold during
  // recovery.
  if (lmkd_swap_free_low_pct) {
    const int base_pct = base::saturated_cast<int>(*lmkd_swap_free_low_pct);
    const int critical_pct =
        std::clamp<int>(base::ClampAdd<int>(base_pct, 5), 15, 30);
    t.critical.swap_free_pct = critical_pct;
    t.moderate.swap_free_pct =
        static_cast<int>(critical_pct * kModerateToCriticalRatio);
  }

  return t;
}

// static
std::unique_ptr<SystemMemoryPressureEvaluatorAndroid>
SystemMemoryPressureEvaluatorAndroid::CreateWithDefaults(
    std::unique_ptr<MemoryPressureVoter> voter) {
  return std::make_unique<SystemMemoryPressureEvaluatorAndroid>(
      ComputeThresholds(
          base::SysInfo::AmountOfTotalPhysicalMemory(),
          ReadSystemPropertyUint("ro.lmk.swap_free_low_percentage"),
          ReadSystemPropertyUint("ro.lmk.filecache_min_kb")
              .transform(&base::KiB<unsigned int>)),
      std::move(voter));
}

SystemMemoryPressureEvaluatorAndroid::SystemMemoryPressureEvaluatorAndroid(
    Thresholds thresholds,
    std::unique_ptr<MemoryPressureVoter> voter)
    : AvailableMemoryMonitorEvaluator(std::move(voter)),
      thresholds_(thresholds) {
  // Verify critical recovery stays below moderate entry so critical pressure
  // does not hold past the moderate threshold during recovery.
  const MemoryLevels critical_recovery =
      ApplyHysteresis(thresholds_.critical, thresholds_.hysteresis);
  CHECK_LT(critical_recovery.available_bytes,
           thresholds_.moderate.available_bytes);
  CHECK_LT(critical_recovery.file_cache_bytes,
           thresholds_.moderate.file_cache_bytes);
  if (critical_recovery.swap_free_pct && thresholds_.moderate.swap_free_pct) {
    CHECK_LT(*critical_recovery.swap_free_pct,
             *thresholds_.moderate.swap_free_pct);
  }
  app_status_listener_ =
      base::android::ApplicationStatusListener::New(base::BindRepeating(
          &SystemMemoryPressureEvaluatorAndroid::OnApplicationStateChange,
          base::Unretained(this)));
  // ApplicationStatusListener only notifies on future transitions; pause
  // immediately if constructed while backgrounded.
  OnApplicationStateChange(
      base::android::ApplicationStatusListener::GetState());
}

SystemMemoryPressureEvaluatorAndroid::~SystemMemoryPressureEvaluatorAndroid() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  app_status_listener_.reset();
}

void SystemMemoryPressureEvaluatorAndroid::OnApplicationStateChange(
    base::android::ApplicationState state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (state) {
    case base::android::APPLICATION_STATE_HAS_STOPPED_ACTIVITIES:
    case base::android::APPLICATION_STATE_HAS_DESTROYED_ACTIVITIES:
      if (is_observing_) {
        StopObserving();
        is_observing_ = false;
        // Withdraw any active vote so the aggregator stops its periodic
        // re-notification timer while backgrounded and keeps
        // MemoryPressureSource synced when returning to foreground.
        if (current_vote() != base::MEMORY_PRESSURE_LEVEL_NONE) {
          SetCurrentVote(base::MEMORY_PRESSURE_LEVEL_NONE);
          SendCurrentVote();
        }
      }
      break;
    case base::android::APPLICATION_STATE_HAS_RUNNING_ACTIVITIES:
    case base::android::APPLICATION_STATE_HAS_PAUSED_ACTIVITIES:
      if (!is_observing_) {
        StartObserving();
        is_observing_ = true;
      }
      break;
    case base::android::APPLICATION_STATE_UNKNOWN:
      break;
  }
}

base::MemoryPressureLevel
SystemMemoryPressureEvaluatorAndroid::CalculateCurrentPressureLevel(
    const base::AvailableMemoryMonitor::MemorySample& sample) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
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
