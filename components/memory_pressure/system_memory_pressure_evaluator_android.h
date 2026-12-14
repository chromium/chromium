// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_MEMORY_PRESSURE_SYSTEM_MEMORY_PRESSURE_EVALUATOR_ANDROID_H_
#define COMPONENTS_MEMORY_PRESSURE_SYSTEM_MEMORY_PRESSURE_EVALUATOR_ANDROID_H_

#include <memory>
#include <optional>

#include "base/android/application_status_listener.h"
#include "base/byte_size.h"
#include "base/feature_list.h"
#include "base/memory/available_memory_monitor.h"
#include "base/memory/memory_pressure_level.h"
#include "base/sequence_checker.h"
#include "components/memory_pressure/available_memory_monitor_evaluator.h"

namespace memory_pressure {

class MemoryPressureVoter;

namespace features {

// Replaces the fixed 458/494 MiB private-memory cap on Android with an
// evaluator based on free swap percentage, file-backed page cache, and
// available physical memory.
BASE_DECLARE_FEATURE(kAndroidMemoryPressureEvaluator);

}  // namespace features

// Evaluates system memory pressure on Android from free swap percentage
// (`SwapFree / SwapTotal`), file cache (`Active(file) + Inactive(file)`), and
// available physical memory (`MemAvailable`), with recovery hysteresis to
// prevent oscillation around the threshold.
class SystemMemoryPressureEvaluatorAndroid
    : public AvailableMemoryMonitorEvaluator {
 public:
  struct MemoryLevels {
    static MemoryLevels FromMemorySample(
        const base::AvailableMemoryMonitor::MemorySample& sample);

    // Scales each set component down by `divisor`.
    constexpr MemoryLevels operator/(double divisor) const {
      return {
          .available_bytes = available_bytes / divisor,
          .swap_free_pct = swap_free_pct.transform(
              [divisor](int pct) { return static_cast<int>(pct / divisor); }),
          .file_cache_bytes = file_cache_bytes / divisor,
      };
    }

    base::ByteSize available_bytes;
    // Free swap percentage (SwapFree / SwapTotal), or std::nullopt when swap
    // is not configured or reported.
    std::optional<int> swap_free_pct;
    // File-backed page cache (Active(file) + Inactive(file)).
    base::ByteSize file_cache_bytes;
  };

  struct Thresholds {
    MemoryLevels moderate;
    MemoryLevels critical;
    // Buffer added to a threshold when stepping down from an active pressure
    // level, preventing oscillation around the boundary.
    MemoryLevels hysteresis;
  };

  // Builds Thresholds from total physical memory and lmkd's
  // `ro.lmk.swap_free_low_percentage` and `ro.lmk.filecache_min_kb` properties
  // (or fallback defaults when unset).
  static Thresholds ComputeThresholds(
      base::ByteSize total_physical_memory,
      std::optional<unsigned int> lmkd_swap_free_low_pct,
      std::optional<base::ByteSize> lmkd_filecache_min);

  // Creates an evaluator configured from system properties and total physical
  // memory.
  static std::unique_ptr<SystemMemoryPressureEvaluatorAndroid>
  CreateWithDefaults(std::unique_ptr<MemoryPressureVoter> voter);

  SystemMemoryPressureEvaluatorAndroid(
      Thresholds thresholds,
      std::unique_ptr<MemoryPressureVoter> voter);

  ~SystemMemoryPressureEvaluatorAndroid() override;

  SystemMemoryPressureEvaluatorAndroid(
      const SystemMemoryPressureEvaluatorAndroid&) = delete;
  SystemMemoryPressureEvaluatorAndroid& operator=(
      const SystemMemoryPressureEvaluatorAndroid&) = delete;

  bool is_observing_for_testing() const { return is_observing_; }

 protected:
  // AvailableMemoryMonitorEvaluator:
  base::MemoryPressureLevel CalculateCurrentPressureLevel(
      const base::AvailableMemoryMonitor::MemorySample& sample) override;

  // Pauses AvailableMemoryMonitor observation when all activities stop so
  // backgrounded Android apps do not wake every 2s to read /proc/meminfo.
  void OnApplicationStateChange(base::android::ApplicationState state);

 private:
  const Thresholds thresholds_;
  bool is_observing_ = true;
  std::unique_ptr<base::android::ApplicationStatusListener>
      app_status_listener_;
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace memory_pressure

#endif  // COMPONENTS_MEMORY_PRESSURE_SYSTEM_MEMORY_PRESSURE_EVALUATOR_ANDROID_H_
