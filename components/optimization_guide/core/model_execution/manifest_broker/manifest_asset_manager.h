// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_ASSET_MANAGER_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_ASSET_MANAGER_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/version.h"
#include "components/component_updater/component_updater_service.h"
#include "components/optimization_guide/core/model_execution/component_download_observer.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/asset_ledger.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/asset_priorities.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/disk_space_status.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager_delegate.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_monitor.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_solution_factory.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/per_manifest_state.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_model_download_progress_manager.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/core/model_execution/usage_tracker.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom-shared.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/update_client/update_client_errors.h"

class PrefService;

namespace optimization_guide {

// Controls whether installed assets with `AssetPriority::kEvictable` are
// uninstalled.
BASE_DECLARE_FEATURE(kOnDeviceModelEviction);

// Controls whether to scan for orphaned assets on disk after initialization.
BASE_DECLARE_FEATURE(kScanForOrphanedManifestAssets);

// Delay after initialization before scanning for orphaned assets on disk.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kOrphanedManifestAssetScanDelay);

class UsageTracker;

// Manages the state of assets defined in the on-device model manifest.
class ManifestAssetManager : public UsageTracker::Observer,
                             public ManifestAssetManagerDelegate::AssetManager {
 public:
  // Mode in which a newly registered on-device model component initiates or
  // awaits downloading in `UpdateRegistrations()`.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(OnDeviceModelRegistrationMode)
  enum class RegistrationMode {
    kForegroundOnDemand = 0,
    kDeferredMeteredConnection = 1,
    kPassiveBackground = 2,
    kMaxValue = kPassiveBackground,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:OnDeviceModelRegistrationMode)

  // Outcome of a component update attempt for an on-device model asset.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(OnDeviceModelUpdateAttemptOutcome)
  enum class UpdateAttemptOutcome {
    kSucceeded = 0,
    kUpToDate = 1,
    kDiskFull = 2,
    kCancelled = 3,
    kPolicyOrMeteredSkipped = 4,
    kCleanInstallDirFailed = 5,
    kDownloadError = 6,
    kUnpackError = 7,
    kInstallError = 8,
    kUpdateCheckError = 9,
    kServiceError = 10,
    kMaxValue = kServiceError,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:OnDeviceModelUpdateAttemptOutcome)

  // Whether an on-device model was actively loaded in memory when free disk
  // space crossed into the low-disk band mid-session.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(OnDeviceModelMidSessionLowDiskDrop)
  enum class MidSessionLowDiskDrop {
    kModelLoaded = 0,
    kModelNotLoaded = 1,
    kMaxValue = kModelNotLoaded,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:OnDeviceModelMidSessionLowDiskDrop)

  // Elapsed time bucket from a mid-session low-disk drop until free disk space
  // recovers above the low-disk threshold (5 GiB). Buckets match the
  // recovery polling checkpoints.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(OnDeviceModelMidSessionLowDiskRecoveryTime)
  enum class MidSessionLowDiskRecoveryTime {
    kWithin10Minutes = 0,
    kWithin30Minutes = 1,
    kWithin1Hour = 2,
    kWithin2Hours = 3,
    kWithin6Hours = 4,
    kWithin24Hours = 5,
    kOver24Hours = 6,
    kMaxValue = kOver24Hours,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:OnDeviceModelMidSessionLowDiskRecoveryTime)

  // Constructs a ManifestAssetManager, and begins providing assets for the
  // given `manifest_state`. `ledger`, `disk_space_status`, `model_observers`,
  // and other referenced objects are retained and must outlive
  // `ManifestAssetManager`. `on_capabilities_changed` is invoked after state
  // updates that can affect `GetCapabilities()`.
  ManifestAssetManager(
      PrefService& local_state,
      UsageTracker& usage_tracker,
      AssetLedger& ledger,
      DiskSpaceStatus& disk_space_status,
      ManifestAssetManagerDelegate& delegate,
      component_updater::ComponentUpdateService* component_update_service,
      base::ObserverList<OnDeviceModelControl::Observer>& model_observers,
      std::unique_ptr<PerManifestState> manifest_state,
      base::RepeatingClosure on_capabilities_changed);
  ~ManifestAssetManager() override;

  ManifestAssetManager(const ManifestAssetManager&) = delete;
  ManifestAssetManager& operator=(const ManifestAssetManager&) = delete;

  // Add download progress observer for the given use case.
  void AddDownloadProgressObserver(
      const std::string& use_case,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer);

  // Add download progress observer for the given asset.
  void AddAssetDownloadObserver(
      const std::string& asset_name,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer);

  // Tells the manager to switch to a new per-manifest state.
  // The `manifest_state` must not be null.
  // The asset manager will take the following actions in order, potentially
  // asynchronously.
  //  1. Stop any prior factory from providing new Solutions.  It *may* defer
  //     this action until some work completes.
  //  2. Provide the new factory with an initial state for each asset
  //     via UpdateAssetState.
  void UpdateManifestState(std::unique_ptr<PerManifestState> manifest_state);

  // Refreshes all solutions for the current manifest state, if any.
  void RefreshSolutions();

  // Called when `disk_space_status_` finishes an evaluation.
  void OnDiskSpaceEvaluated();

  // Returns a list of assets for the broker state info.
  std::vector<mojom::BrokerAssetInfoPtr> GetBrokerAssets() const;

  // Returns a list of models for the broker state info.
  std::vector<std::pair<mojom::BrokerModelInfoPtr, base::FilePath>>
  GetBrokerModels() const;

  // Returns capabilities from the manifest that have a known model ID and valid
  // UI metadata, along with their install directories (empty if not `kReady`).
  // Deduplicated by model ID; does not apply feature-flag filtering.
  std::vector<std::pair<OnDeviceModelControl::ModelInfo, base::FilePath>>
  GetCapabilities() const;

  // Returns whether any manifest capability with a known model ID and valid UI
  // metadata has an in-flight registration whose on-disk state has not yet
  // settled (`is_registering()`).
  bool HasPendingCapabilityRegistrations() const;

  // Resolves `use_case_name` to its `OnDeviceFeature` via canonical naming or
  // the current manifest's loaded solution config. Returns `std::nullopt` if
  // the use case is not canonical and its solution config is not ready (not yet
  // loaded or failed to load).
  std::optional<mojom::OnDeviceFeature> ResolveFeatureForUseCase(
      const std::string& use_case_name) const;
  // ManifestAssetManagerDelegate::AssetManager:
  void OnAssetReady(const std::string& public_key,
                    const base::Version& version,
                    const base::FilePath& install_dir) override;
  void OnAssetUninstalled(const std::string& public_key,
                          bool files_remaining) override;
  void InstallerRegistered(const std::string& public_key,
                           const std::string& version) override;
  void OnUpdateRequestComplete(const std::string& public_key,
                               update_client::Error error) override;
  void OnMeteredConnectionChanged() override;
  void OnAssetUpdateEvent(const std::string& public_key,
                          update_client::ComponentState state,
                          update_client::ErrorCategory error_category,
                          int error_code) override;

  // Recomputes asset priorities from the current manifest and usage tracker,
  // then updates component registrations.
  void RecomputeAssetPriorities();

  // Requests uninstall for all use cases in the manifest and updates component
  // registrations.
  void UninstallAllAssets();

  // Requests installation (by raising priority to `kUserBlocking`) for all use
  // cases requiring a manifest component matching `base_model` that is
  // currently in `kDownloadable` status, updating asset priorities and
  // registrations.
  void InstallCapability(OnDeviceBaseModel base_model);

  // Requests uninstall for all use cases requiring a manifest component
  // matching `base_model` that is currently in `kReady` status, then recomputes
  // asset priorities and updates registrations.
  void UninstallCapability(OnDeviceBaseModel base_model);

 private:
  using ComponentContext = AssetLedger::ComponentContext;

  struct UseCaseProgressManager {
    base::flat_set<std::string> component_ids;
    std::unique_ptr<OnDeviceModelDownloadProgressManager> manager;
  };

  // UsageTracker::Observer:
  void OnPriorityIncrease(const std::string& use_case_name,
                          UsageTracker::Priority previous_priority) override;
  void OnUserBlockingUsageRequested(const std::string& use_case_name) override;

  // Scans disk for installed assets not tracked in the ledger.
  void ScanForOrphanedAssets();
  void OnOrphanedAssetsFound(
      std::vector<ManifestAssetManagerDelegate::InstalledAsset>
          installed_assets);

  // Helper to resolve an asset name to its CRX ID.
  std::optional<std::string> GetCrxIdForAsset(
      const std::string& asset_name) const;

  // Resolves the set of CRX component IDs required by `use_case` in the current
  // manifest, or returns `std::nullopt` if `use_case` is unknown.
  std::optional<base::flat_set<std::string>> GetRequiredComponentIdsForUseCase(
      const std::string& use_case) const;

  // Records staging directory free disk space for a to-be-installed
  // foundational base model when registration completes.
  void MaybeRecordDemandedInstallStagingFreeDiskSpace(
      const ComponentContext& context,
      const proto::OnDemandComponent* component,
      const std::string& version,
      bool is_already_installed) const;

  // 3-state latch tracking mid-session low-disk drops and same-session
  // recoveries.
  enum class MidSessionLowDiskState {
    kNotDropped,
    kDroppedAwaitingRecovery,
    kRecovered,
  };

  bool HasReadyComponent() const;
  void OnReadyComponentStateChanged();
  void UpdateMidSessionLowDiskState(std::optional<base::ByteSize> free_space);
  void ScheduleLowDiskRecoveryPoll(MidSessionLowDiskRecoveryTime bucket);
  void PollDiskSpaceForLowDiskRecovery();
  void OnLowDiskRecoveryPollEvaluated(std::optional<base::ByteSize> free_space);

  // Decision returned by `EvaluateInstallOrRetain()` for an asset during
  // `UpdateRegistrations()`.
  enum class InstallOrRetainDecision {
    kInstallOrRetain,
    kBlockedByDiskSpace,
    kDoNotInstall,
  };

  // Policy predicates governing component installation, retention, and
  // foreground updates.
  // Assuming the component is already registered for (or has installed) the
  // target version, returns whether it should be retained rather than evicted.
  bool ShouldRetain(const ComponentContext& context) const;
  InstallOrRetainDecision EvaluateNewVersionRegistration(
      const ComponentContext& context) const;
  InstallOrRetainDecision EvaluateInstallOrRetain(
      const ComponentContext& context,
      const proto::OnDemandComponent* component) const;
  // Returns whether `context` is already retained at `target_version` or has
  // enough free disk space to register and download on demand, ignoring usage
  // priority and power state. Returns `false` if `component` is null.
  bool CouldDownloadIgnoringUsage(
      const ComponentContext& context,
      const proto::OnDemandComponent* component) const;
  bool ShouldRequestForegroundDownload(const ComponentContext& context) const;
  bool AnyAssetIsUserBlockingAndNotReady() const;
  void MaybeStartForegroundDownload(const std::string& public_key,
                                    const ComponentContext& context);
  void UpdateRetryTimer();
  void OnRetryTimerFired();

  bool IsEvictionEnabled() const;

  void RecordRegistrationMode(const std::string& public_key,
                              const ComponentContext& context,
                              RegistrationMode mode);
  void RecordEvictableAssetsCount() const;
  Manifest::UninstallReason RecordUninstallReason(
      const ComponentContext& context,
      const proto::OnDemandComponent* component) const;

  // Updates each component to move towards it's intended state.
  // May defer actions due to pending operations, like disk space evaluation
  // or outstanding registration requests.
  void UpdateRegistrations();

  // Begins the process of uninstalling the component with the given public key.
  void UninstallComponent(const std::string& public_key);

  struct UninstallRetryState {
    UninstallRetryState();
    UninstallRetryState(UninstallRetryState&&) noexcept;
    UninstallRetryState& operator=(UninstallRetryState&&) noexcept;
    ~UninstallRetryState();

    int retry_count = 0;
    bool suppress_uninstall = false;
    std::unique_ptr<base::OneShotTimer> timer;
  };

  // Schedules another uninstall attempt for `public_key` after a delay, or
  // suppresses further attempts this session once the retry limit is reached.
  void ScheduleUninstallRetry(const std::string& public_key);

  // Clears the retry delay for `public_key` and re-evaluates registrations.
  void RetryUninstall(const std::string& public_key);

  // Notifies the factory about the current state of the component with the
  // given public key.
  void NotifyFactory(const std::string& public_key,
                     const ComponentContext& context);

  OnDeviceModelControl::ModelStatus ComputeModelStatus(
      const ComponentContext* context,
      const proto::OnDemandComponent& component) const;

  const Manifest& manifest() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return manifest_state_->manifest();
  }
  const AssetPriorities& asset_priorities() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return manifest_state_->asset_priorities();
  }
  ManifestSolutionFactory& solution_factory() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return manifest_state_->solution_factory();
  }
  const ManifestSolutionFactory& solution_factory() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return manifest_state_->solution_factory();
  }

  const raw_ref<PrefService> local_state_;
  const raw_ref<UsageTracker> usage_tracker_;
  const raw_ref<ManifestAssetManagerDelegate> delegate_;
  raw_ptr<component_updater::ComponentUpdateService> component_update_service_;
  const raw_ref<base::ObserverList<OnDeviceModelControl::Observer>>
      model_observers_ GUARDED_BY_CONTEXT(sequence_checker_);
  base::RepeatingClosure on_capabilities_changed_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Tracks the state of all components known to the broker, owned by
  // `ManifestBrokerState`. Keyed by the component public key hex and computed
  // for the union of components in the manifest and persisted contexts.
  const raw_ref<AssetLedger> ledger_ GUARDED_BY_CONTEXT(sequence_checker_);

  // Tracks the available free disk space, owned by `ManifestBrokerState`.
  const raw_ref<DiskSpaceStatus> disk_space_status_
      GUARDED_BY_CONTEXT(sequence_checker_);

  std::unordered_map<std::string, UseCaseProgressManager> progress_managers_
      GUARDED_BY_CONTEXT(sequence_checker_);

  std::map<std::string, std::unique_ptr<ComponentDownloadObserver>>
      asset_download_observers_ GUARDED_BY_CONTEXT(sequence_checker_);

  // Most recent non-empty free disk space observation used to detect
  // mid-session downward crossings into the low-disk band.
  std::optional<base::ByteSize> last_observed_free_disk_space_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Tracks the disk space state with respect to the model retain threshold.
  // State is reset on browser restart or when all models are uninstalled.
  MidSessionLowDiskState mid_session_low_disk_state_ GUARDED_BY_CONTEXT(
      sequence_checker_) = MidSessionLowDiskState::kNotDropped;

  // One-shot timer active strictly while `mid_session_low_disk_state_` is
  // `kDroppedAwaitingRecovery`, polling at increasing checkpoints (10m, 30m,
  // 1h, etc.) to detect post-drop disk space recovery.
  base::OneShotTimer low_disk_recovery_timer_
      GUARDED_BY_CONTEXT(sequence_checker_);
  // Recovery-time bucket corresponding to the currently scheduled poll
  // checkpoint (valid strictly while `mid_session_low_disk_state_` is
  // `kDroppedAwaitingRecovery`).
  MidSessionLowDiskRecoveryTime pending_low_disk_recovery_bucket_
      GUARDED_BY_CONTEXT(sequence_checker_) =
          MidSessionLowDiskRecoveryTime::kWithin10Minutes;

  // Per-manifest state (manifest, solutions, priorities, and solution
  // factory). Always non-null after construction.
  std::unique_ptr<PerManifestState> manifest_state_
      GUARDED_BY_CONTEXT(sequence_checker_);

  base::OneShotTimer retry_timer_ GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<base::TimeTicks> scheduled_retry_time_
      GUARDED_BY_CONTEXT(sequence_checker_);

  bool logged_insufficient_disk_space_ GUARDED_BY_CONTEXT(sequence_checker_) =
      false;

  // Per-session uninstall retry state for components with leftover files,
  // keyed by public key. While `suppress_uninstall` is true, immediate
  // uninstall attempts are skipped (either waiting for `timer` to fire or
  // after exhausting per-session retries).
  base::flat_map<std::string, UninstallRetryState> uninstall_retries_
      GUARDED_BY_CONTEXT(sequence_checker_);
  PrefChangeRegistrar pref_change_registrar_;
  base::ScopedObservation<UsageTracker, UsageTracker::Observer>
      usage_tracker_observation_{this};
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<ManifestAssetManager> weak_ptr_factory_{this};
};
}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_ASSET_MANAGER_H_
