// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_monitor.h"

#include <optional>
#include <utility>

#include "base/byte_size.h"
#include "base/check.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/task/updateable_sequenced_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "base/types/expected.h"
#include "build/branding_buildflags.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/disk_space_status.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "services/on_device_model/public/cpp/features.h"

namespace optimization_guide {

namespace {

scoped_refptr<base::UpdateableSequencedTaskRunner> CreateLoadTaskRunner() {
#if BUILDFLAG(CHROME_FOR_TESTING)
  // Chrome for Testing blocks browser startup until all required components
  // are installed. However, BEST_EFFORT tasks are not allowed to run until
  // after startup completion (see `scoped_best_effort_execution_fence_` in
  // content/browser/browser_main_loop.h).
  //
  // Therefore use USER_VISIBLE task priority to prevent browser startup
  // deadlock when loading required model manifests in Chrome for Testing.
  constexpr base::TaskPriority kTaskPriority = base::TaskPriority::USER_VISIBLE;
#else
  constexpr base::TaskPriority kTaskPriority = base::TaskPriority::BEST_EFFORT;
#endif
  return base::ThreadPool::CreateUpdateableSequencedTaskRunner(
      {base::MayBlock(), kTaskPriority, base::ThreadPolicy::PREFER_BACKGROUND});
}

DeviceCategory GetDeviceCategory(const PerformanceClassifier& classifier) {
  if (base::FeatureList::IsEnabled(
          on_device_model::features::kOnDeviceModelForceCpuBackend) ||
      !classifier.IsDeviceGPUCapable()) {
    return DeviceCategory::kCpu;
  }
  if (classifier.IsLowTierDevice()) {
    return DeviceCategory::kGpuLowTier;
  }
  return DeviceCategory::kGpuHighTier;
}

bool IsAllowedByPolicy(const PrefService& local_state) {
  return features::IsOnDeviceExecutionEnabled() &&
         model_execution::prefs::
                 GetGenAILocalFoundationalModelEnterprisePolicySettings(
                     &local_state) ==
             model_execution::prefs::
                 GenAILocalFoundationalModelEnterprisePolicySettings::kAllowed;
}

bool IsAllowedByUserSetting(const PrefService& local_state) {
  return local_state.GetBoolean(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled);
}

ManifestMonitor::LoadOutcome ToLoadOutcome(
    const base::expected<Manifest, Manifest::ParseError>& manifest) {
  if (manifest.has_value()) {
    return ManifestMonitor::LoadOutcome::kSuccess;
  }
  switch (manifest.error()) {
    case Manifest::ParseError::kFileNotFound:
      return ManifestMonitor::LoadOutcome::kFileNotFound;
    case Manifest::ParseError::kProtoParseError:
      return ManifestMonitor::LoadOutcome::kProtoParseError;
    case Manifest::ParseError::kDuplicateIdentifier:
      return ManifestMonitor::LoadOutcome::kDuplicateIdentifier;
    case Manifest::ParseError::kMissingIdentifier:
      return ManifestMonitor::LoadOutcome::kMissingIdentifier;
    case Manifest::ParseError::kConflictingComponent:
      return ManifestMonitor::LoadOutcome::kConflictingComponent;
    case Manifest::ParseError::kInvalidUiMetadata:
      return ManifestMonitor::LoadOutcome::kInvalidUiMetadata;
    case Manifest::ParseError::kInvalidTargetVersion:
      return ManifestMonitor::LoadOutcome::kInvalidTargetVersion;
  }
  NOTREACHED();
}

}  // namespace

ManifestMonitor::ManifestMonitor(PrefService& local_state,
                                 PerformanceClassifier& performance_classifier,
                                 DiskSpaceStatus& disk_space_status,
                                 ManifestMonitorDelegate& delegate,
                                 ManifestCallback on_manifest_changed)
    : performance_classifier_(performance_classifier),
      local_state_(local_state),
      disk_space_status_(disk_space_status),
      on_manifest_changed_(std::move(on_manifest_changed)),
      load_task_runner_(CreateLoadTaskRunner()) {
  TRACE_EVENT("optimization_guide", "ManifestMonitor::ManifestMonitor",
              perfetto::Flow::FromPointer(this));
  CHECK(on_manifest_changed_);
  CHECK(!disk_space_status_->IsFresh());
  pref_change_registrar_.Init(&local_state_.get());
  pref_change_registrar_.Add(
      model_execution::prefs::localstate::
          kGenAILocalFoundationalModelEnterprisePolicySettings,
      base::BindRepeating(&ManifestMonitor::OnInputsChanged,
                          weak_ptr_factory_.GetWeakPtr()));
  pref_change_registrar_.Add(
      model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled,
      base::BindRepeating(&ManifestMonitor::OnInputsChanged,
                          weak_ptr_factory_.GetWeakPtr()));

  manifest_ready_subscription_ =
      delegate.ListenForManifestReady(base::BindRepeating(
          &ManifestMonitor::OnManifestReady, weak_ptr_factory_.GetWeakPtr()));

  performance_classifier_->ListenForPerformanceClassAvailable(base::BindOnce(
      &ManifestMonitor::OnInputsChanged, weak_ptr_factory_.GetWeakPtr()));

  // `GetFreeDiskSpace()` is guaranteed asynchronous, so neither
  // `OnDiskSpaceEvaluated()` nor `on_manifest_changed_` runs synchronously
  // during construction.
  disk_space_status_->EnsureEvaluated(base::BindOnce(
      &ManifestMonitor::OnDiskSpaceEvaluated, weak_ptr_factory_.GetWeakPtr()));
  delegate.GetStagingFreeDiskSpace(
      base::BindOnce(&ManifestMonitor::OnStagingDiskSpaceEvaluated,
                     weak_ptr_factory_.GetWeakPtr()));
}
ManifestMonitor::~ManifestMonitor() {
  TRACE_EVENT("optimization_guide", "ManifestMonitor::~ManifestMonitor",
              perfetto::TerminatingFlow::FromPointer(this));
}

void ManifestMonitor::RaiseLoadPriority() {
  load_task_runner_->UpdatePriority(base::TaskPriority::USER_VISIBLE);
}

void ManifestMonitor::OnDiskSpaceEvaluated() {
  TRACE_EVENT("optimization_guide", "ManifestMonitor::OnDiskSpaceEvaluated",
              perfetto::Flow::FromPointer(this));
  initial_disk_space_evaluated_ = true;
  initial_free_space_ = disk_space_status_->free_space();
  if (initial_free_space_.has_value()) {
    base::UmaHistogramCounts10M("OptimizationGuide.OnDeviceModel.FreeDiskSpace",
                                initial_free_space_->InMiB());
  }
  OnInputsChanged();
}

void ManifestMonitor::OnStagingDiskSpaceEvaluated(
    std::optional<base::ByteSize> free_space) {
  TRACE_EVENT("optimization_guide",
              "ManifestMonitor::OnStagingDiskSpaceEvaluated",
              perfetto::Flow::FromPointer(this));
  if (free_space.has_value()) {
    base::UmaHistogramCounts10M(
        "OptimizationGuide.OnDeviceModel.StagingFreeDiskSpace",
        free_space->InMiB());
  }
}

void ManifestMonitor::OnManifestReady(
    std::optional<base::FilePath> manifest_dir) {
  TRACE_EVENT("optimization_guide", "ManifestMonitor::OnManifestReady",
              perfetto::Flow::FromPointer(this));
  if (!manifest_dir) {
    if (manifest_dir_) {
      return;
    }
    notify_manifest_missing_ = true;
  } else {
    manifest_dir_ = std::move(manifest_dir);
    notify_manifest_missing_ = false;
  }
  OnInputsChanged();
}

void ManifestMonitor::OnInputsChanged() {
  TRACE_EVENT("optimization_guide", "ManifestMonitor::OnInputsChanged",
              perfetto::Flow::FromPointer(this));
  // Always wait for perf class and the initial disk-space evaluation before
  // selecting any manifest (including uninstall manifests), so `DiskSpaceStatus`
  // is guaranteed to have been evaluated before the first manifest arrives.
  if (!performance_classifier_->IsPerformanceClassAvailable() ||
      !initial_disk_space_evaluated_) {
    return;
  }
  if (!IsAllowedByPolicy(*local_state_)) {
    UseUninstallManifest(Manifest::UninstallReason::kDisallowedByPolicy);
    return;
  }
  if (!IsAllowedByUserSetting(*local_state_)) {
    UseUninstallManifest(Manifest::UninstallReason::kDisallowedByUser);
    return;
  }
  if (!performance_classifier_->IsDeviceCapable()) {
    UseUninstallManifest(Manifest::UninstallReason::kDeviceNotCapable);
    return;
  }
  if (initial_free_space_.has_value() &&
      IsFreeDiskSpaceTooLowForOnDeviceModelInstall(*initial_free_space_)) {
    UseUninstallManifest(Manifest::UninstallReason::kInsufficientDisk);
    return;
  }
  if (!manifest_dir_) {
    if (std::exchange(notify_manifest_missing_, false) && !manifest_) {
      on_manifest_changed_.Run(std::nullopt);
    }
    return;
  }
  Manifest::Load(*load_task_runner_, *manifest_dir_,
                 GetDeviceCategory(*performance_classifier_),
                 base::BindOnce(&ManifestMonitor::OnManifestLoaded,
                                weak_ptr_factory_.GetWeakPtr()));
}

void ManifestMonitor::UseUninstallManifest(Manifest::UninstallReason reason) {
  TRACE_EVENT("optimization_guide", "ManifestMonitor::UseUninstallManifest",
              perfetto::Flow::FromPointer(this));
  if (!manifest_ || manifest_->HasAssets()) {
    manifest_.emplace(reason);
    on_manifest_changed_.Run(*manifest_);
  }
}

void ManifestMonitor::OnManifestLoaded(
    base::expected<Manifest, Manifest::ParseError> manifest) {
  TRACE_EVENT("optimization_guide", "ManifestMonitor::OnManifestLoaded");
  base::UmaHistogramEnumeration(
      "OptimizationGuide.OnDeviceModel.ManifestLoadOutcome",
      ToLoadOutcome(manifest));
  if (!IsAllowedByPolicy(*local_state_)) {
    UseUninstallManifest(Manifest::UninstallReason::kDisallowedByPolicy);
    return;
  }
  if (!IsAllowedByUserSetting(*local_state_)) {
    UseUninstallManifest(Manifest::UninstallReason::kDisallowedByUser);
    return;
  }
  if (!manifest.has_value()) {
    // Report load failures only before any manifest is selected, so a loaded
    // valid or uninstall manifest stays active.
    // TODO(crbug.com/590201016): Reject invalid manifests at install time so
    // the last valid manifest stays on disk and features also work after
    // restarts.
    if (!manifest_) {
      on_manifest_changed_.Run(std::nullopt);
    }
    return;
  }
  manifest_.emplace(std::move(manifest.value()));
  on_manifest_changed_.Run(*manifest_);
}

std::vector<mojom::BrokerPropertyInfoPtr> ManifestMonitor::GetBrokerProperties()
    const {
  std::vector<mojom::BrokerPropertyInfoPtr> properties;
  properties.push_back(mojom::BrokerPropertyInfo::New(
      "Enabled by feature flag",
      features::IsOnDeviceExecutionEnabled() ? "true" : "false"));
  properties.push_back(mojom::BrokerPropertyInfo::New(
      "Enabled by enterprise policy",
      IsAllowedByPolicy(local_state_.get()) ? "true" : "false"));
  properties.push_back(mojom::BrokerPropertyInfo::New(
      "Enabled by user setting",
      IsAllowedByUserSetting(local_state_.get()) ? "true" : "false"));
  properties.push_back(mojom::BrokerPropertyInfo::New(
      "Manifest Path",
      manifest_dir_.has_value() ? manifest_dir_->AsUTF8Unsafe() : "N/A"));

  std::string disk_space_install_string = "N/A";
  std::string disk_space_retain_string = "N/A";
  if (initial_free_space_.has_value()) {
    base::ByteSize disk_space_install_required =
        kDiskSpaceRequiredForOnDeviceModelInstall;
    base::ByteSize disk_space_retain_required =
        kDiskSpaceRequiredForOnDeviceModelRetain;
    base::ByteSize disk_space_available = *initial_free_space_;

    bool is_install_available =
        IsFreeDiskSpaceSufficientForOnDeviceModelInstall(*initial_free_space_);
    bool is_retain_available =
        !IsFreeDiskSpaceTooLowForOnDeviceModelInstall(*initial_free_space_);

    disk_space_install_string = base::StrCat(
        {is_install_available ? "true" : "false", " (",
         base::NumberToString(disk_space_available.InMiB()), " MiB available, ",
         base::NumberToString(disk_space_install_required.InMiB()),
         " MiB required)"});

    disk_space_retain_string = base::StrCat(
        {is_retain_available ? "true" : "false", " (",
         base::NumberToString(disk_space_available.InMiB()), " MiB available, ",
         base::NumberToString(disk_space_retain_required.InMiB()),
         " MiB required)"});
  }

  properties.push_back(mojom::BrokerPropertyInfo::New(
      "Enough disk space to install", disk_space_install_string));
  properties.push_back(mojom::BrokerPropertyInfo::New(
      "Enough disk space to retain", disk_space_retain_string));
  const char* manifest_state = "Not Loaded";
  if (manifest_) {
    // Uninstall manifests are directory-less placeholders.
    // TODO(crbug.com/595817773): Surface the active UninstallReason.
    manifest_state =
        manifest_->GetDirectory().empty() ? "Uninstall Manifest" : "Loaded";
  }
  properties.push_back(
      mojom::BrokerPropertyInfo::New("Manifest State", manifest_state));
  return properties;
}

}  // namespace optimization_guide
