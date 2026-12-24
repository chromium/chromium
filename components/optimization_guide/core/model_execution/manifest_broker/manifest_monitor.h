// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_MONITOR_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_MONITOR_H_

#include <memory>
#include <optional>
#include <string>

#include "base/byte_size.h"
#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/task/updateable_sequenced_task_runner.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager_delegate.h"
#include "components/optimization_guide/core/model_execution/performance_class.h"
#include "components/optimization_guide/public/mojom/model_broker_debug.mojom.h"
#include "components/prefs/pref_change_registrar.h"

class PrefService;

namespace optimization_guide {

class DiskSpaceStatus;

// Selects the Manifests of Model components this device should use.
// Notifies an observer when the manifest changes.
class ManifestMonitor {
 public:
  using ManifestCallback =
      base::RepeatingCallback<void(std::optional<Manifest>)>;

  // Outcome of loading and validating the on-device model manifest file.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(OnDeviceModelManifestLoadOutcome)
  enum class LoadOutcome {
    kSuccess = 0,
    kFileNotFound = 1,
    kProtoParseError = 2,
    kDuplicateIdentifier = 3,
    kMissingIdentifier = 4,
    kConflictingComponent = 5,
    kInvalidUiMetadata = 6,
    kInvalidTargetVersion = 7,
    kMaxValue = kInvalidTargetVersion,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:OnDeviceModelManifestLoadOutcome)

  ManifestMonitor(PrefService& local_state,
                  PerformanceClassifier& performance_classifier,
                  DiskSpaceStatus& disk_space_status,
                  ManifestMonitorDelegate& delegate,
                  ManifestCallback on_manifest_changed);
  ~ManifestMonitor();

  // Increases the task priority for loading the manifest.
  void RaiseLoadPriority();

  // Returns the current manifest, once selected.
  const std::optional<Manifest>& manifest() const { return manifest_; }
  // Returns the base install directory for on-demand models.
  std::optional<base::FilePath> manifest_dir() const { return manifest_dir_; }

  // Returns a list of properties for the broker state info.
  std::vector<mojom::BrokerPropertyInfoPtr> GetBrokerProperties() const;

 private:
  // Called once when the initial disk-space evaluation completes.
  void OnDiskSpaceEvaluated();
  void OnStagingDiskSpaceEvaluated(std::optional<base::ByteSize> free_space);

  // Called when the manifest is ready, updated, or missing (`std::nullopt`).
  void OnManifestReady(std::optional<base::FilePath> manifest_dir);

  // Called when any input is changed, to determine if the manifest should be
  // changed.
  void OnInputsChanged();

  // Uses the default manifest, which has uninstalls all assets.
  void UseUninstallManifest(Manifest::UninstallReason reason);

  // Called when the manifest is loaded.
  void OnManifestLoaded(
      base::expected<Manifest, Manifest::ParseError> manifest);

  // Inputs:
  const raw_ref<PerformanceClassifier> performance_classifier_;
  const raw_ref<PrefService> local_state_;
  const raw_ref<DiskSpaceStatus> disk_space_status_;
  // Free disk space captured once at startup. Intentionally not refreshed
  // mid-session so models evicted for low disk space are not redownloaded
  // within the same session. `initial_disk_space_evaluated_` distinguishes a
  // pending startup check from a completed check that failed (`std::nullopt`).
  bool initial_disk_space_evaluated_ = false;
  std::optional<base::ByteSize> initial_free_space_;
  std::optional<base::FilePath> manifest_dir_;
  bool notify_manifest_missing_ = false;

  // Outputs:
  std::optional<Manifest> manifest_;
  ManifestCallback on_manifest_changed_;

  scoped_refptr<base::UpdateableSequencedTaskRunner> load_task_runner_;

  // Subscriptions:
  PrefChangeRegistrar pref_change_registrar_;
  base::CallbackListSubscription manifest_ready_subscription_;
  base::WeakPtrFactory<ManifestMonitor> weak_ptr_factory_{this};
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_MONITOR_H_
