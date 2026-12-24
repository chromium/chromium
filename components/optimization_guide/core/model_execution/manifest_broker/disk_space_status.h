// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_DISK_SPACE_STATUS_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_DISK_SPACE_STATUS_H_

#include <optional>
#include <vector>

#include "base/byte_size.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager_delegate.h"

namespace optimization_guide {

// Whether on-device model session creation is gated on sufficient disk space to
// build execution caches.
BASE_DECLARE_FEATURE(kOnDeviceModelCachesDiskSpaceCheck);

// The disk space required for on-device model install.
inline constexpr base::ByteSize kDiskSpaceRequiredForOnDeviceModelInstall =
    base::GiB(20);

// The disk space required to retain the on-device model.
inline constexpr base::ByteSize kDiskSpaceRequiredForOnDeviceModelRetain =
    base::GiB(5);

// Whether there is enough free disk space to allow on-device model
// installation.
inline constexpr bool IsFreeDiskSpaceSufficientForOnDeviceModelInstall(
    base::ByteSize free_disk_space_bytes) {
  return kDiskSpaceRequiredForOnDeviceModelInstall <= free_disk_space_bytes;
}

// Whether there is too little disk space to retain the on-device model
// installation.
inline constexpr bool IsFreeDiskSpaceTooLowForOnDeviceModelInstall(
    base::ByteSize free_disk_space_bytes) {
  return kDiskSpaceRequiredForOnDeviceModelRetain >= free_disk_space_bytes;
}

// Whether there is too little disk space to build caches for the
// on-device model installed.
bool IsFreeDiskSpaceTooLowForOnDeviceModelCachesBuild(
    base::ByteSize free_disk_space_bytes);

// TTL for disk space evaluation result.
inline constexpr base::TimeDelta kDiskSpaceFreshnessThreshold =
    base::Seconds(10);

// Tracks the available free disk space, its freshness TTL, and pending
// evaluation callbacks.
class DiskSpaceStatus {
 public:
  // Point-in-time snapshot of disk-space freshness and free space, captured
  // once per policy evaluation pass so every asset observes the same clock
  // read.
  struct Snapshot {
    bool is_fresh = false;
    std::optional<base::ByteSize> free_space;

    // Compares against the last known `free_space` reading regardless of
    // `is_fresh`, matching `DiskSpaceStatus::IsSufficientForOnDemandInstall()`.
    // Callers gating new downloads should check `is_fresh` first.
    constexpr bool HasAtLeast(base::ByteSize required) const {
      return free_space.has_value() && *free_space >= required;
    }

    friend bool operator==(const Snapshot&, const Snapshot&) = default;
  };

  explicit DiskSpaceStatus(
      const ManifestMonitorDelegate& delegate,
      base::RepeatingClosure on_refreshed = base::DoNothing());
  ~DiskSpaceStatus();

  DiskSpaceStatus(const DiskSpaceStatus&) = delete;
  DiskSpaceStatus& operator=(const DiskSpaceStatus&) = delete;

  // Ensures the disk space status is fresh. If already fresh, invokes
  // `on_complete` (if non-null) immediately. Otherwise, starts an evaluation
  // via `delegate_` (if one is not already pending) and queues `on_complete` to
  // run after `on_refreshed_` once the evaluation completes.
  void EnsureEvaluated(base::OnceClosure on_complete = base::OnceClosure());

  bool IsFresh() const;
  bool IsEvaluationPending() const;
  bool IsSufficientForOnDemandInstall() const;
  Snapshot GetSnapshot() const;
  std::optional<base::ByteSize> free_space() const;

 private:
  void OnDiskSpaceEvaluated(std::optional<base::ByteSize> free_space);

  const raw_ref<const ManifestMonitorDelegate> delegate_;
  base::RepeatingClosure on_refreshed_ GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<base::ByteSize> free_space_
      GUARDED_BY_CONTEXT(sequence_checker_);
  base::TimeTicks last_evaluated_ GUARDED_BY_CONTEXT(sequence_checker_);
  bool evaluation_pending_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  bool requesting_disk_space_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  std::vector<base::OnceClosure> callbacks_
      GUARDED_BY_CONTEXT(sequence_checker_);
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<DiskSpaceStatus> weak_ptr_factory_{this};
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_DISK_SPACE_STATUS_H_
