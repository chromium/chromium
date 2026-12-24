// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/disk_space_status.h"

#include <cstdint>
#include <utility>

#include "base/auto_reset.h"
#include "base/byte_size.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/metrics/field_trial_params.h"
#include "base/numerics/safe_conversions.h"

namespace optimization_guide {

BASE_FEATURE(kOnDeviceModelCachesDiskSpaceCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

bool IsFreeDiskSpaceTooLowForOnDeviceModelCachesBuild(
    base::ByteSize free_disk_space_bytes) {
  if (!base::FeatureList::IsEnabled(kOnDeviceModelCachesDiskSpaceCheck)) {
    return false;
  }
  return base::MiB(base::saturated_cast<uint64_t>(
             base::GetFieldTrialParamByFeatureAsInt(
                 kOnDeviceModelCachesDiskSpaceCheck,
                 "free_space_mb_required_to_build_caches",
                 base::GiB(10).InMiB()))) >= free_disk_space_bytes;
}

DiskSpaceStatus::DiskSpaceStatus(const ManifestMonitorDelegate& delegate,
                                 base::RepeatingClosure on_refreshed)
    : delegate_(delegate), on_refreshed_(std::move(on_refreshed)) {}

DiskSpaceStatus::~DiskSpaceStatus() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void DiskSpaceStatus::EnsureEvaluated(base::OnceClosure on_complete) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsFresh()) {
    if (on_complete) {
      std::move(on_complete).Run();
    }
    return;
  }
  if (on_complete) {
    callbacks_.push_back(std::move(on_complete));
  }
  if (!evaluation_pending_) {
    evaluation_pending_ = true;
    base::AutoReset<bool> requesting(&requesting_disk_space_, true);
    delegate_->GetFreeDiskSpace(
        base::BindOnce(&DiskSpaceStatus::OnDiskSpaceEvaluated,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

bool DiskSpaceStatus::IsFresh() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return !last_evaluated_.is_null() &&
         (base::TimeTicks::Now() - last_evaluated_) <
             kDiskSpaceFreshnessThreshold;
}

bool DiskSpaceStatus::IsEvaluationPending() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return evaluation_pending_;
}

bool DiskSpaceStatus::IsSufficientForOnDemandInstall() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return free_space_.has_value() &&
         IsFreeDiskSpaceSufficientForOnDeviceModelInstall(free_space_.value());
}

DiskSpaceStatus::Snapshot DiskSpaceStatus::GetSnapshot() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return {
      .is_fresh = IsFresh(),
      .free_space = free_space_,
  };
}

std::optional<base::ByteSize> DiskSpaceStatus::free_space() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return free_space_;
}

void DiskSpaceStatus::OnDiskSpaceEvaluated(
    std::optional<base::ByteSize> free_space) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!requesting_disk_space_)
      << "ManifestMonitorDelegate::GetFreeDiskSpace() must invoke its "
         "callback asynchronously.";
  evaluation_pending_ = false;
  free_space_ = free_space;
  last_evaluated_ = base::TimeTicks::Now();
  if (on_refreshed_) {
    on_refreshed_.Run();
  }
  for (auto& callback : std::exchange(callbacks_, {})) {
    std::move(callback).Run();
  }
}

}  // namespace optimization_guide
