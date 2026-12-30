// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/observer_list.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/trace_event/trace_event.h"
#include "base/types/expected.h"
#include "base/types/optional_ref.h"
#include "base/version.h"
#include "build/branding_buildflags.h"
#include "components/optimization_guide/core/model_execution/component_download_observer.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/asset_ledger.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/disk_space_status.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager_delegate.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_solution_factory.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/solution_states.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/core/model_execution/on_device_model_download_progress_manager.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/proto/on_device_model_execution_config.pb.h"
#include "components/optimization_guide/public/mojom/model_broker_debug.mojom.h"
#include "components/prefs/pref_service.h"
#include "components/update_client/crx_update_item.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"

namespace optimization_guide {

BASE_FEATURE(kOnDeviceModelEviction, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kScanForOrphanedManifestAssets, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kOrphanedManifestAssetScanDelay,
                   &kScanForOrphanedManifestAssets,
                   "scan_delay",
                   base::Seconds(5));

namespace {
// Delay to give consumers time to unload the model before it's deleted.
constexpr base::TimeDelta kUninstallDelay = base::Seconds(1);
// Delay and attempts for retrying an uninstall that left files behind.
constexpr base::TimeDelta kUninstallRetryDelay = base::Minutes(5);
constexpr int kMaxUninstallRetries = 3;

// Step delay before polling for the given recovery-time checkpoint (cumulative
// checkpoints at 10m, 30m, 1h, 2h, 6h, 24h, then every 24h).
base::TimeDelta GetLowDiskRecoveryPollDelay(
    ManifestAssetManager::MidSessionLowDiskRecoveryTime bucket) {
  using RecoveryTime = ManifestAssetManager::MidSessionLowDiskRecoveryTime;
  switch (bucket) {
    case RecoveryTime::kWithin10Minutes:
      return base::Minutes(10);
    case RecoveryTime::kWithin30Minutes:
      return base::Minutes(20);
    case RecoveryTime::kWithin1Hour:
      return base::Minutes(30);
    case RecoveryTime::kWithin2Hours:
      return base::Hours(1);
    case RecoveryTime::kWithin6Hours:
      return base::Hours(4);
    case RecoveryTime::kWithin24Hours:
      return base::Hours(18);
    case RecoveryTime::kOver24Hours:
      return base::Hours(24);
  }
}

ManifestAssetManager::MidSessionLowDiskRecoveryTime NextLowDiskRecoveryBucket(
    ManifestAssetManager::MidSessionLowDiskRecoveryTime bucket) {
  using RecoveryTime = ManifestAssetManager::MidSessionLowDiskRecoveryTime;
  switch (bucket) {
    case RecoveryTime::kWithin10Minutes:
      return RecoveryTime::kWithin30Minutes;
    case RecoveryTime::kWithin30Minutes:
      return RecoveryTime::kWithin1Hour;
    case RecoveryTime::kWithin1Hour:
      return RecoveryTime::kWithin2Hours;
    case RecoveryTime::kWithin2Hours:
      return RecoveryTime::kWithin6Hours;
    case RecoveryTime::kWithin6Hours:
      return RecoveryTime::kWithin24Hours;
    case RecoveryTime::kWithin24Hours:
    case RecoveryTime::kOver24Hours:
      return RecoveryTime::kOver24Hours;
  }
}

// Whether `component_update_service` is currently downloading or installing an
// update for `crx_id`. False if `component_update_service` is null or the
// component is unknown.
// Note: only the component updater's state is consulted, so a requested
// download is reported as `kDownloadable` (or `kReady` for an update) until
// the updater actually starts on it.
bool IsComponentUpdateInProgress(
    component_updater::ComponentUpdateService* component_update_service,
    const std::string& crx_id) {
  if (!component_update_service) {
    return false;
  }
  component_updater::CrxUpdateItem item;
  if (!component_update_service->GetComponentDetails(crx_id, &item)) {
    return false;
  }
  // See class comment: components/update_client/component.h
  switch (item.state) {
    case update_client::ComponentState::kCanUpdate:
    case update_client::ComponentState::kDownloading:
    case update_client::ComponentState::kDecompressing:
    case update_client::ComponentState::kPatching:
    case update_client::ComponentState::kUpdating:
      return true;
    case update_client::ComponentState::kNew:
    case update_client::ComponentState::kChecking:
    case update_client::ComponentState::kUpdated:
    case update_client::ComponentState::kUpToDate:
    case update_client::ComponentState::kUpdateError:
    case update_client::ComponentState::kRun:
      return false;
  }
}

bool IsBaseModelAsset(const Manifest& manifest, std::string_view asset_id) {
  return std::ranges::any_of(
      manifest.GetRecipes().base_models(), [&](const auto& entry) {
        return entry.second.weights_file().asset_id() == asset_id;
      });
}

// LINT.IfChange(OnDeviceModelUpdateErrorCategory)
std::string_view ErrorCategoryToHistogramVariant(
    update_client::ErrorCategory category) {
  switch (category) {
    case update_client::ErrorCategory::kNone:
      NOTREACHED();
    case update_client::ErrorCategory::kDownload:
      return "Download";
    case update_client::ErrorCategory::kUnpack:
      return "Unpack";
    case update_client::ErrorCategory::kInstall:
      return "Install";
    case update_client::ErrorCategory::kService:
      return "Service";
    case update_client::ErrorCategory::kUpdateCheck:
      return "UpdateCheck";
    case update_client::ErrorCategory::kInstaller:
      return "Installer";
  }
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/histograms.xml:OnDeviceModelUpdateErrorCategory)

std::optional<ManifestAssetManager::UpdateAttemptOutcome>
ClassifyUpdateAttemptOutcome(update_client::ComponentState state,
                             update_client::ErrorCategory error_category,
                             int error_code) {
  switch (state) {
    case update_client::ComponentState::kUpdated:
      return ManifestAssetManager::UpdateAttemptOutcome::kSucceeded;
    case update_client::ComponentState::kUpToDate:
      return ManifestAssetManager::UpdateAttemptOutcome::kUpToDate;
    case update_client::ComponentState::kUpdateError:
      break;
    case update_client::ComponentState::kNew:
    case update_client::ComponentState::kChecking:
    case update_client::ComponentState::kCanUpdate:
    case update_client::ComponentState::kDownloading:
    case update_client::ComponentState::kDecompressing:
    case update_client::ComponentState::kPatching:
    case update_client::ComponentState::kUpdating:
    case update_client::ComponentState::kRun:
      return std::nullopt;
  }

  if (error_category == update_client::ErrorCategory::kDownload &&
      error_code ==
          static_cast<int>(update_client::CrxDownloaderError::DISK_FULL)) {
    return ManifestAssetManager::UpdateAttemptOutcome::kDiskFull;
  }
  if ((error_category == update_client::ErrorCategory::kDownload &&
       error_code ==
           static_cast<int>(update_client::CrxDownloaderError::CANCELLED)) ||
      (error_category == update_client::ErrorCategory::kService &&
       error_code ==
           static_cast<int>(update_client::ServiceError::CANCELLED))) {
    return ManifestAssetManager::UpdateAttemptOutcome::kCancelled;
  }
  if (error_category == update_client::ErrorCategory::kService &&
      error_code ==
          static_cast<int>(update_client::ServiceError::UPDATE_DISABLED)) {
    return ManifestAssetManager::UpdateAttemptOutcome::kPolicyOrMeteredSkipped;
  }
  if (error_category == update_client::ErrorCategory::kInstall &&
      error_code ==
          static_cast<int>(
              update_client::InstallError::CLEAN_INSTALL_DIR_FAILED)) {
    return ManifestAssetManager::UpdateAttemptOutcome::kCleanInstallDirFailed;
  }

  switch (error_category) {
    case update_client::ErrorCategory::kDownload:
      return ManifestAssetManager::UpdateAttemptOutcome::kDownloadError;
    case update_client::ErrorCategory::kUnpack:
      return ManifestAssetManager::UpdateAttemptOutcome::kUnpackError;
    case update_client::ErrorCategory::kInstall:
    case update_client::ErrorCategory::kInstaller:
      return ManifestAssetManager::UpdateAttemptOutcome::kInstallError;
    case update_client::ErrorCategory::kUpdateCheck:
      return ManifestAssetManager::UpdateAttemptOutcome::kUpdateCheckError;
    case update_client::ErrorCategory::kService:
      return ManifestAssetManager::UpdateAttemptOutcome::kServiceError;
    case update_client::ErrorCategory::kNone:
      NOTREACHED();
  }
}

}  // namespace

ManifestAssetManager::ManifestAssetManager(
    PrefService& local_state,
    UsageTracker& usage_tracker,
    AssetLedger& ledger,
    DiskSpaceStatus& disk_space_status,
    ManifestAssetManagerDelegate& delegate,
    component_updater::ComponentUpdateService* component_update_service,
    base::ObserverList<OnDeviceModelControl::Observer>& model_observers,
    std::unique_ptr<PerManifestState> manifest_state,
    base::RepeatingClosure on_capabilities_changed)
    : local_state_(local_state),
      usage_tracker_(usage_tracker),
      delegate_(delegate),
      component_update_service_(component_update_service),
      model_observers_(model_observers),
      on_capabilities_changed_(std::move(on_capabilities_changed)),
      ledger_(ledger),
      disk_space_status_(disk_space_status),
      last_observed_free_disk_space_(disk_space_status.IsFresh()
                                         ? disk_space_status.free_space()
                                         : std::nullopt) {
  CHECK(on_capabilities_changed_);
  delegate_->SetAssetManager(weak_ptr_factory_.GetWeakPtr());

  // Initialize with the initial manifest state. This will call
  // UpdateRegistrations().
  UpdateManifestState(std::move(manifest_state));

  // Register observers for when we might need to update the registrations.
  usage_tracker_observation_.Observe(&usage_tracker);
  pref_change_registrar_.Init(&local_state_.get());
  pref_change_registrar_.Add(
      model_execution::prefs::localstate::
          kOnDeviceAiAutoRemoveUnusedModelsEnabled,
      base::BindRepeating(&ManifestAssetManager::UpdateRegistrations,
                          weak_ptr_factory_.GetWeakPtr()));

  // Schedule a one-time scan for orphaned assets on disk after initialization.
  if (base::FeatureList::IsEnabled(kScanForOrphanedManifestAssets)) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&ManifestAssetManager::ScanForOrphanedAssets,
                       weak_ptr_factory_.GetWeakPtr()),
        kOrphanedManifestAssetScanDelay.Get());
  }
}

ManifestAssetManager::~ManifestAssetManager() {
  TRACE_EVENT("optimization_guide",
              "ManifestAssetManager::~ManifestAssetManager",
              perfetto::TerminatingFlow::FromPointer(this));
  delegate_->SetDiskSpaceCheckPriority(
      ManifestMonitorDelegate::DiskSpaceCheckReason::kAssetRegistration,
      /*user_visible=*/false);
}

void ManifestAssetManager::RecordRegistrationMode(
    const std::string& public_key,
    const ComponentContext& context,
    RegistrationMode mode) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  static_assert(static_cast<int>(RegistrationMode::kMaxValue) < 8);
  if (!IsBaseModelAsset(manifest(), context.asset_id()) ||
      !ledger_->MarkRegistrationModeLogged(public_key,
                                           static_cast<int>(mode))) {
    return;
  }
  base::UmaHistogramEnumeration(
      base::StrCat({"OptimizationGuide.ModelExecution."
                    "OnDeviceModelRegistrationMode.",
                    ConvertBaseModelToUmaModelName(context.base_model())}),
      mode);
}

void ManifestAssetManager::OnAssetUpdateEvent(
    const std::string& public_key,
    update_client::ComponentState state,
    update_client::ErrorCategory error_category,
    int error_code) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<UpdateAttemptOutcome> outcome =
      ClassifyUpdateAttemptOutcome(state, error_category, error_code);
  if (!outcome) {
    return;
  }
  const ComponentContext* context = ledger_->GetContext(public_key);
  if (!context || !(context->is_registered() || context->is_registering()) ||
      !IsBaseModelAsset(manifest(), context->asset_id())) {
    return;
  }
  std::string model_name =
      ConvertBaseModelToUmaModelName(context->base_model());
  base::UmaHistogramEnumeration(
      base::StrCat({"OptimizationGuide.ModelExecution."
                    "OnDeviceModelUpdateAttemptOutcome.",
                    model_name}),
      *outcome);
  if (state == update_client::ComponentState::kUpdateError) {
    base::UmaHistogramSparse(
        base::StrCat({"OptimizationGuide.ModelExecution."
                      "OnDeviceModelUpdateErrorCode.",
                      ErrorCategoryToHistogramVariant(error_category), ".",
                      model_name}),
        error_code);
  }
}

std::optional<std::string> ManifestAssetManager::GetCrxIdForAsset(
    const std::string& asset_name) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const auto& on_demand_components =
      manifest().GetAssets().on_demand_components();
  auto it = on_demand_components.find(asset_name);
  if (it == on_demand_components.end()) {
    return std::nullopt;
  }

  return GetCrxIdFromPublicKeyHex(it->second.public_key());
}

std::optional<base::flat_set<std::string>>
ManifestAssetManager::GetRequiredComponentIdsForUseCase(
    const std::string& use_case) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  base::optional_ref<const absl::flat_hash_set<Manifest::AssetId>>
      required_assets = manifest().GetRequiredAssets(use_case);
  if (!required_assets) {
    return std::nullopt;
  }

  base::flat_set<std::string> component_ids;
  for (const auto& asset_id : *required_assets) {
    if (std::optional<std::string> crx_id = GetCrxIdForAsset(asset_id)) {
      component_ids.insert(*crx_id);
    }
  }
  return component_ids;
}

void ManifestAssetManager::AddDownloadProgressObserver(
    const std::string& use_case,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<base::flat_set<std::string>> component_ids =
      GetRequiredComponentIdsForUseCase(use_case);
  if (!component_ids) {
    return;
  }

  auto& entry = progress_managers_[use_case];
  if (!entry.manager) {
    entry.component_ids = *component_ids;
    entry.manager = std::make_unique<OnDeviceModelDownloadProgressManager>(
        component_update_service_, std::move(*component_ids));
  }
  entry.manager->AddObserver(std::move(observer));
}

void ManifestAssetManager::AddAssetDownloadObserver(
    const std::string& asset_name,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!component_update_service_) {
    return;
  }

  auto crx_id = GetCrxIdForAsset(asset_name);
  if (!crx_id) {
    return;
  }

  auto& tracker = asset_download_observers_[*crx_id];
  if (!tracker) {
    tracker = std::make_unique<ComponentDownloadObserver>(
        component_update_service_, *crx_id);
  }
  tracker->AddObserver(std::move(observer));
}

void ManifestAssetManager::UpdateManifestState(
    std::unique_ptr<PerManifestState> manifest_state) {
  TRACE_EVENT("optimization_guide", "ManifestAssetManager::UpdateManifestState",
              perfetto::Flow::FromPointer(this));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(manifest_state);
  // TODO(holte): Potentially defer stopping the old factory from providing new
  // solutions until we actually download assets for the new factory.
  manifest_state_ = std::move(manifest_state);

  std::erase_if(progress_managers_, [&](const auto& item) {
    const auto& [use_case, entry] = item;
    return GetRequiredComponentIdsForUseCase(use_case) != entry.component_ids;
  });
  if (std::optional<base::ByteSize> free_space =
          disk_space_status_->free_space()) {
    solution_factory().UpdateFreeDiskSpace(free_space);
  }

  // Mark the manifest asset as ready. This is deferred until now to let the
  // AssetManager decide when the factory can start providing solutions.
  solution_factory().UpdateAssetState(
      kManifestAssetName,
      ManifestSolutionFactory::AssetInfo{.path = manifest().GetDirectory()});

  RecomputeAssetPriorities();
}

void ManifestAssetManager::RefreshSolutions() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  solution_factory().UpdateSolutions();
}

void ManifestAssetManager::OnPriorityIncrease(
    const std::string& use_case_name,
    UsageTracker::Priority previous_priority) {
  TRACE_EVENT("optimization_guide", "ManifestAssetManager::OnPriorityIncrease",
              perfetto::Flow::FromPointer(this), "use_case_name",
              use_case_name);
  RecomputeAssetPriorities();
}

void ManifestAssetManager::OnUserBlockingUsageRequested(
    const std::string& use_case_name) {
  TRACE_EVENT("optimization_guide",
              "ManifestAssetManager::OnUserBlockingUsageRequested",
              perfetto::Flow::FromPointer(this), "use_case_name",
              use_case_name);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::optional_ref<const absl::flat_hash_set<Manifest::AssetId>>
      required_assets = manifest().GetRequiredAssets(use_case_name);
  if (!required_assets) {
    return;
  }

  bool needs_registration_update = false;
  for (const auto& asset_id : *required_assets) {
    const proto::OnDemandComponent* component =
        manifest().GetAssetById(asset_id);
    if (!component) {
      continue;
    }
    const ComponentContext* context =
        ledger_->GetContext(component->public_key());
    if (!context || context->is_registering() || context->is_uninstalling()) {
      continue;
    }
    if (!context->is_registered() ||
        context->requested_version() != component->target_version()) {
      if (!disk_space_status_->IsFresh() ||
          disk_space_status_->IsSufficientForOnDemandInstall()) {
        needs_registration_update = true;
        break;
      }
      continue;
    }
    if (!context->IsReady() && !context->is_downloading_on_demand() &&
        !delegate_->IsConnectionMetered() &&
        !context->retry_backoff().IsActive()) {
      needs_registration_update = true;
      break;
    }
  }
  if (needs_registration_update) {
    UpdateRegistrations();
  }
}

void ManifestAssetManager::RecomputeAssetPriorities() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  manifest_state_->UpdatePriorities();
  UpdateRegistrations();
  on_capabilities_changed_.Run();
}

void ManifestAssetManager::UninstallAllAssets() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (const auto& [use_case_name, _] :
       manifest().GetDeviceCategoryConfig().use_cases()) {
    usage_tracker_->RequestUninstall(use_case_name);
  }
  RecomputeAssetPriorities();
}

void ManifestAssetManager::InstallCapability(OnDeviceBaseModel base_model) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (base_model == OnDeviceBaseModel::kUnknown) {
    return;
  }
  for (const auto& [asset_id, component] :
       manifest().GetAssets().on_demand_components()) {
    const ComponentContext* context =
        ledger_->GetContext(component.public_key());
    if (GetBaseModelForComponent(asset_id, component) != base_model ||
        ComputeModelStatus(context, component) !=
            OnDeviceModelControl::ModelStatus::kDownloadable) {
      continue;
    }
    if (context && !context->is_downloading_on_demand()) {
      ledger_->ResetRetryBackoff(component.public_key());
    }
    for (const auto& use_case_name :
         manifest().GetUseCasesRequiringAsset(asset_id)) {
      usage_tracker_->RaisePriority(use_case_name,
                                    UsageTracker::Priority::kUserBlocking);
    }
  }
}

void ManifestAssetManager::UninstallCapability(OnDeviceBaseModel base_model) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (base_model == OnDeviceBaseModel::kUnknown) {
    return;
  }
  bool any_uninstalled = false;
  for (const auto& [asset_id, component] :
       manifest().GetAssets().on_demand_components()) {
    if (GetBaseModelForComponent(asset_id, component) != base_model ||
        ComputeModelStatus(ledger_->GetContext(component.public_key()),
                           component) !=
            OnDeviceModelControl::ModelStatus::kReady) {
      continue;
    }
    for (const auto& use_case_name :
         manifest().GetUseCasesRequiringAsset(asset_id)) {
      usage_tracker_->RequestUninstall(use_case_name);
      any_uninstalled = true;
    }
  }
  if (any_uninstalled) {
    RecomputeAssetPriorities();
  }
}

bool ManifestAssetManager::IsEvictionEnabled() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return base::FeatureList::IsEnabled(kOnDeviceModelEviction) &&
         local_state_->GetBoolean(model_execution::prefs::localstate::
                                      kOnDeviceAiAutoRemoveUnusedModelsEnabled);
}

void ManifestAssetManager::ScanForOrphanedAssets() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  delegate_->GetInstalledAssets(
      base::BindOnce(&ManifestAssetManager::OnOrphanedAssetsFound,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ManifestAssetManager::OnOrphanedAssetsFound(
    std::vector<ManifestAssetManagerDelegate::InstalledAsset>
        installed_assets) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  bool any_orphaned = false;
  for (const auto& asset : installed_assets) {
    const ComponentContext* context = ledger_->GetContext(asset.public_key_hex);
    if (!context || !context->NeedsCleanup()) {
      ledger_->SetOrphaned(asset.public_key_hex, asset.version);
      any_orphaned = true;
    }
  }
  if (any_orphaned) {
    UpdateRegistrations();
  }
}

void ManifestAssetManager::OnDiskSpaceEvaluated() {
  TRACE_EVENT("optimization_guide",
              "ManifestAssetManager::OnDiskSpaceEvaluated",
              perfetto::Flow::FromPointer(this));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (disk_space_status_->IsSufficientForOnDemandInstall()) {
    logged_insufficient_disk_space_ = false;
  }
  solution_factory().UpdateFreeDiskSpace(disk_space_status_->free_space());
  UpdateMidSessionLowDiskState(disk_space_status_->free_space());
  UpdateRegistrations();
}

void ManifestAssetManager::MaybeRecordDemandedInstallStagingFreeDiskSpace(
    const ComponentContext& context,
    const proto::OnDemandComponent* component,
    const std::string& version,
    bool is_already_installed) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_already_installed || !component ||
      component->target_version() != version ||
      !disk_space_status_->IsSufficientForOnDemandInstall() ||
      !ShouldRetain(context)) {
    return;
  }
  // Restrict to large (O(GiB)) general purpose base models so smaller asset
  // (e.g. classifier, adaptations) downloads do not dilute staging-space
  // metrics.
  if (!IsBaseModelAsset(manifest(), context.asset_id())) {
    return;
  }
  std::optional<ManifestUiMetadata> ui_metadata =
      GetManifestUiMetadata(*component);
  if (!ui_metadata ||
      ui_metadata->category != OnDeviceModelCategory::kGeneralPurpose) {
    return;
  }
  delegate_->GetStagingFreeDiskSpace(
      base::BindOnce([](std::optional<base::ByteSize> free_space) {
        if (free_space.has_value()) {
          base::UmaHistogramCounts10M(
              "OptimizationGuide.OnDeviceModel."
              "StagingFreeDiskSpaceAtDemandedInstall",
              free_space->InMiB());
        }
      }));
}

bool ManifestAssetManager::HasReadyComponent() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return std::ranges::any_of(ledger_->contexts(), [](const auto& entry) {
    return entry.second.IsReady();
  });
}

void ManifestAssetManager::OnReadyComponentStateChanged() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!HasReadyComponent()) {
    low_disk_recovery_timer_.Stop();
    mid_session_low_disk_state_ = MidSessionLowDiskState::kNotDropped;
  }
}

void ManifestAssetManager::UpdateMidSessionLowDiskState(
    std::optional<base::ByteSize> free_space) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!free_space.has_value()) {
    return;
  }

  const std::optional<base::ByteSize> prev_free_space =
      std::exchange(last_observed_free_disk_space_, *free_space);

  if (!HasReadyComponent()) {
    return;
  }

  const bool is_curr_too_low =
      IsFreeDiskSpaceTooLowForOnDeviceModelInstall(*free_space);
  const bool is_prev_too_low =
      prev_free_space.has_value() &&
      IsFreeDiskSpaceTooLowForOnDeviceModelInstall(*prev_free_space);

  switch (mid_session_low_disk_state_) {
    case MidSessionLowDiskState::kNotDropped: {
      if (prev_free_space.has_value() && !is_prev_too_low && is_curr_too_low) {
        const bool has_loaded_model = solution_factory().HasLoadedModel();
        base::UmaHistogramEnumeration(
            "OptimizationGuide.OnDeviceModel.MidSessionLowDiskDrop",
            has_loaded_model ? MidSessionLowDiskDrop::kModelLoaded
                             : MidSessionLowDiskDrop::kModelNotLoaded);
        mid_session_low_disk_state_ =
            MidSessionLowDiskState::kDroppedAwaitingRecovery;
        ScheduleLowDiskRecoveryPoll(
            MidSessionLowDiskRecoveryTime::kWithin10Minutes);
      }
      break;
    }
    case MidSessionLowDiskState::kDroppedAwaitingRecovery: {
      if (!is_curr_too_low) {
        const char* histogram_name =
            IsFreeDiskSpaceSufficientForOnDeviceModelInstall(*free_space)
                ? "OptimizationGuide.OnDeviceModel."
                  "MidSessionLowDiskRecoveryTime.InstallBand"
                : "OptimizationGuide.OnDeviceModel."
                  "MidSessionLowDiskRecoveryTime.RetainBand";
        base::UmaHistogramEnumeration(histogram_name,
                                      pending_low_disk_recovery_bucket_);
        mid_session_low_disk_state_ = MidSessionLowDiskState::kRecovered;
        low_disk_recovery_timer_.Stop();
      }
      break;
    }
    case MidSessionLowDiskState::kRecovered:
      break;
  }
}

void ManifestAssetManager::ScheduleLowDiskRecoveryPoll(
    MidSessionLowDiskRecoveryTime bucket) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(mid_session_low_disk_state_ ==
         MidSessionLowDiskState::kDroppedAwaitingRecovery);
  DCHECK(HasReadyComponent());

  pending_low_disk_recovery_bucket_ = bucket;
  low_disk_recovery_timer_.Start(
      FROM_HERE, GetLowDiskRecoveryPollDelay(bucket), this,
      &ManifestAssetManager::PollDiskSpaceForLowDiskRecovery);
}

void ManifestAssetManager::PollDiskSpaceForLowDiskRecovery() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(mid_session_low_disk_state_ ==
         MidSessionLowDiskState::kDroppedAwaitingRecovery);
  DCHECK(HasReadyComponent());
  delegate_->GetFreeDiskSpace(
      base::BindOnce(&ManifestAssetManager::OnLowDiskRecoveryPollEvaluated,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ManifestAssetManager::OnLowDiskRecoveryPollEvaluated(
    std::optional<base::ByteSize> free_space) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (mid_session_low_disk_state_ !=
          MidSessionLowDiskState::kDroppedAwaitingRecovery ||
      low_disk_recovery_timer_.IsRunning()) {
    return;
  }
  UpdateMidSessionLowDiskState(free_space);
  if (mid_session_low_disk_state_ ==
      MidSessionLowDiskState::kDroppedAwaitingRecovery) {
    ScheduleLowDiskRecoveryPoll(
        NextLowDiskRecoveryBucket(pending_low_disk_recovery_bucket_));
  }
}

bool ManifestAssetManager::ShouldRetain(const ComponentContext& context) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (asset_priorities().IsAtLeast(AssetPriority::kBestEffort,
                                   context.asset_id())) {
    return true;
  }
  if (!asset_priorities().IsAtLeast(AssetPriority::kEvictable,
                                    context.asset_id())) {
    return false;
  }
  if (IsEvictionEnabled() && !asset_priorities().IsAtLeast(
                                 AssetPriority::kRetain, context.asset_id())) {
    return false;
  }
  // Below `kBestEffort`, only retain weights already installed on disk for the
  // requested version.
  return context.IsInstalledFor(context.requested_version());
}

ManifestAssetManager::InstallOrRetainDecision
ManifestAssetManager::EvaluateNewVersionRegistration(
    const ComponentContext& context) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(disk_space_status_->IsFresh());
  if (!asset_priorities().IsAtLeast(AssetPriority::kBestEffort,
                                    context.asset_id())) {
    return InstallOrRetainDecision::kDoNotInstall;
  }
  if (!disk_space_status_->IsSufficientForOnDemandInstall()) {
    return InstallOrRetainDecision::kBlockedByDiskSpace;
  }
  return InstallOrRetainDecision::kInstallOrRetain;
}

ManifestAssetManager::InstallOrRetainDecision
ManifestAssetManager::EvaluateInstallOrRetain(
    const ComponentContext& context,
    const proto::OnDemandComponent* component) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(disk_space_status_->IsFresh());
  if (!component) {
    return InstallOrRetainDecision::kDoNotInstall;
  }
#if BUILDFLAG(CHROME_FOR_TESTING)
  // In Chrome for Testing the normal component update mechanism is disabled, so
  // the only components that are installed are the ones listed in the Chrome
  // for Testing configuration file as Required Components, see
  // 'docs/chrome_for_testing/chrome_for_testing_configuration.md'.
  //
  // The required components are installed before the browser starts, so here we
  // unconditionally allow installation of all on-demand components present in
  // the manifest and the actual filtering is done in
  // RequiredComponentsController, see
  // components/component_updater/required_components_controller.h.
  return InstallOrRetainDecision::kInstallOrRetain;
#else
  // TODO(crbug.com/573369512): Also check
  // `IsFreeDiskSpaceTooLowForOnDeviceModelInstall` (<= 5 GiB) here instead of
  // in `ManifestMonitor` so that uninstalling due to critically low disk space
  // still keeps the manifest loaded and reports `kInsufficientDiskSpace`.
  // TODO(crbug.com/582363115): Reconcile `requested_version()` with actual
  // installation/download state from `ComponentUpdater` so registered but
  // uninstalled components do not bypass the install disk-space check.
  if (context.requested_version() == component->target_version()) {
    return ShouldRetain(context) ? InstallOrRetainDecision::kInstallOrRetain
                                 : InstallOrRetainDecision::kDoNotInstall;
  }
  return EvaluateNewVersionRegistration(context);
#endif
}

bool ManifestAssetManager::CouldDownloadIgnoringUsage(
    const ComponentContext& context,
    const proto::OnDemandComponent* component) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!component) {
    return false;
  }
  return (context.requested_version() == component->target_version() &&
          ShouldRetain(context)) ||
         disk_space_status_->IsSufficientForOnDemandInstall();
}

bool ManifestAssetManager::ShouldRequestForegroundDownload(
    const ComponentContext& context) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return asset_priorities().IsAtLeast(AssetPriority::kUserBlocking,
                                      context.asset_id());
}

void ManifestAssetManager::MaybeStartForegroundDownload(
    const std::string& public_key,
    const ComponentContext& context) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!context.is_registered() || context.IsReady() ||
      context.is_downloading_on_demand() ||
      !ShouldRequestForegroundDownload(context) ||
      delegate_->IsConnectionMetered() || context.retry_backoff().IsActive()) {
    return;
  }
  ledger_->SetOnDemandDownloading(public_key);
  RecordRegistrationMode(public_key, context,
                         RegistrationMode::kForegroundOnDemand);
  delegate_->RequestUpdate(public_key, /*is_background=*/false);
}

void ManifestAssetManager::UpdateRetryTimer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<base::TimeTicks> earliest_retry_time;
  if (!delegate_->IsConnectionMetered()) {
    for (const auto& [public_key, context] : ledger_->contexts()) {
      if (!context.is_registered() || context.IsReady() ||
          context.is_downloading_on_demand() ||
          !ShouldRequestForegroundDownload(context) ||
          !context.retry_backoff().IsActive()) {
        continue;
      }
      if (!earliest_retry_time ||
          context.retry_backoff().next_retry_time() < *earliest_retry_time) {
        earliest_retry_time = context.retry_backoff().next_retry_time();
      }
    }
  }
  if (!earliest_retry_time) {
    scheduled_retry_time_.reset();
    retry_timer_.Stop();
    return;
  }
  if (retry_timer_.IsRunning() &&
      scheduled_retry_time_ == earliest_retry_time) {
    return;
  }
  scheduled_retry_time_ = earliest_retry_time;
  const base::TimeDelta delay = std::max(
      base::TimeDelta(), *earliest_retry_time - base::TimeTicks::Now());
  retry_timer_.Start(FROM_HERE, delay,
                     base::BindOnce(&ManifestAssetManager::OnRetryTimerFired,
                                    weak_ptr_factory_.GetWeakPtr()));
}

void ManifestAssetManager::OnRetryTimerFired() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  scheduled_retry_time_.reset();
  RecomputeAssetPriorities();
}

void ManifestAssetManager::RecordEvictableAssetsCount() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  int evictable_assets_count = 0;
  for (const auto& [public_key, context] : ledger_->contexts()) {
    const proto::OnDemandComponent* component =
        manifest().GetAssetByPublicKey(public_key);
    if (component && context.IsInstalledFor(component->target_version()) &&
        // Exclude assets explicitly requested to be uninstalled.
        asset_priorities().IsAtLeast(AssetPriority::kEvictable,
                                     context.asset_id()) &&
        !asset_priorities().IsAtLeast(AssetPriority::kRetain,
                                      context.asset_id())) {
      evictable_assets_count++;
    }
  }
  base::UmaHistogramCounts100(
      "OptimizationGuide.ModelExecution.OnDeviceModelEvictableAssetsCount",
      evictable_assets_count);
}

Manifest::UninstallReason ManifestAssetManager::RecordUninstallReason(
    const ComponentContext& context,
    const proto::OnDemandComponent* component) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Manifest::UninstallReason log_reason = manifest().uninstall_reason();
  if (component) {
    if (!context.HasValidRequestedVersion()) {
      log_reason = Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir;
    } else if (!asset_priorities().IsAtLeast(AssetPriority::kEvictable,
                                             context.asset_id())) {
      log_reason = Manifest::UninstallReason::kUserRequested;
    } else if (IsEvictionEnabled() &&
               !asset_priorities().IsAtLeast(AssetPriority::kRetain,
                                             context.asset_id())) {
      log_reason = Manifest::UninstallReason::kEvicted;
    } else if (context.requested_version() != component->target_version() ||
               context.installed_version().has_value()) {
      log_reason = Manifest::UninstallReason::kTargetVersionChanged;
    } else {
      log_reason = Manifest::UninstallReason::kIncompleteDownload;
    }
  }
  base::UmaHistogramEnumeration(
      "OptimizationGuide.ModelExecution.OnDeviceModelUninstallReason." +
          ConvertBaseModelToUmaModelName(context.base_model()),
      log_reason);
  return log_reason;
}

bool ManifestAssetManager::AnyAssetIsUserBlockingAndNotReady() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (const auto& [asset_id, component] :
       manifest().GetAssets().on_demand_components()) {
    if (!asset_priorities().IsAtLeast(AssetPriority::kUserBlocking, asset_id)) {
      continue;
    }
    const auto* context = ledger_->GetContext(component.public_key());
    CHECK(context);
    if (!context->IsReadyFor(component.target_version())) {
      return true;
    }
  }
  return false;
}

void ManifestAssetManager::UpdateRegistrations() {
  TRACE_EVENT("optimization_guide", "ManifestAssetManager::UpdateRegistrations",
              perfetto::Flow::FromPointer(this));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool needs_disk_evaluation = !disk_space_status_->IsFresh();
  const bool needs_foreground_evaluation =
      needs_disk_evaluation && AnyAssetIsUserBlockingAndNotReady();
  delegate_->SetDiskSpaceCheckPriority(
      ManifestMonitorDelegate::DiskSpaceCheckReason::kAssetRegistration,
      needs_foreground_evaluation);
  if (needs_disk_evaluation) {
    // Don't do anything yet, just refresh the disk space status.
    disk_space_status_->EnsureEvaluated();
    return;
  }

  RecordEvictableAssetsCount();

  for (const auto& [public_key, context] : ledger_->contexts()) {
    if (context.is_registering()) {
      // Can't do anything right now during registering, wait for callbacks.
      continue;
    }
    const proto::OnDemandComponent* component =
        manifest().GetAssetByPublicKey(public_key);
    if (context.is_uninstalling()) {
      if (component) {
        NotifyFactory(public_key, context);
      }
      continue;
    }
    const InstallOrRetainDecision decision =
        EvaluateInstallOrRetain(context, component);
    if (decision != InstallOrRetainDecision::kInstallOrRetain) {
      if (decision == InstallOrRetainDecision::kBlockedByDiskSpace &&
          !logged_insufficient_disk_space_) {
        if (std::optional<base::ByteSize> free_space =
                disk_space_status_->free_space()) {
          logged_insufficient_disk_space_ = true;
          base::UmaHistogramCounts100(
              "OptimizationGuide.ModelExecution.OnDeviceModelInstallCriteria."
              "AtRegistration.DiskSpaceWhenNotEnoughAvailable",
              free_space->InGiB());
        }
      }
      const auto retry_it = uninstall_retries_.find(public_key);
      const bool is_retry = retry_it != uninstall_retries_.end();
      if (context.NeedsCleanup() &&
          (!is_retry || !retry_it->second.suppress_uninstall)) {
        const Manifest::UninstallReason uninstall_reason =
            is_retry ? Manifest::UninstallReason::kUnknown
                     : RecordUninstallReason(context, component);
        ledger_->SetUninstalling(public_key, uninstall_reason);
        OnReadyComponentStateChanged();

        // Uninstall the component which will delete the model files, after a
        // short delay to give time for the consumers to unload the model.
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
            FROM_HERE,
            base::BindOnce(&ManifestAssetManager::UninstallComponent,
                           weak_ptr_factory_.GetWeakPtr(), public_key),
            kUninstallDelay);
      }
      if (component) {
        NotifyFactory(public_key, context);
      }
      continue;
    }

    if (!context.is_registered() ||
        context.requested_version() != component->target_version()) {
      uninstall_retries_.erase(public_key);
      ledger_->SetRegistering(public_key, component->target_version());
      OnReadyComponentStateChanged();
      delegate_->RegisterOnDemandComponent(
          public_key, component->target_version(), context.asset_id());
      // If the asset was already initialized (e.g. previously reported
      // `kInsufficientDiskSpace`), notify the factory now so the solution
      // transitions to `kPendingAssets` while registration is in flight.
      // On initial startup, defer notifying until registration completes (via
      // `InstallerRegistered()`), because the asset may already be present on
      // disk.
      if (solution_factory().IsAssetInitialized(context.asset_id())) {
        NotifyFactory(public_key, context);
      }
      continue;
    }

    // Registration is complete, so we know the state of the asset and can
    // notify the factory.
    NotifyFactory(public_key, context);

    if (!context.IsReady() && !context.is_downloading_on_demand()) {
      if (ShouldRequestForegroundDownload(context)) {
        MaybeStartForegroundDownload(public_key, context);
      } else {
        RecordRegistrationMode(public_key, context,
                               RegistrationMode::kPassiveBackground);
      }
    }
  }
  UpdateRetryTimer();
  on_capabilities_changed_.Run();
}

void ManifestAssetManager::UninstallComponent(const std::string& public_key) {
  TRACE_EVENT("optimization_guide", "ManifestAssetManager::UninstallComponent",
              perfetto::Flow::FromPointer(this), "public_key", public_key);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  delegate_->Uninstall(public_key);
}

ManifestAssetManager::UninstallRetryState::UninstallRetryState() = default;
ManifestAssetManager::UninstallRetryState::UninstallRetryState(
    UninstallRetryState&&) noexcept = default;
ManifestAssetManager::UninstallRetryState&
ManifestAssetManager::UninstallRetryState::operator=(
    UninstallRetryState&&) noexcept = default;
ManifestAssetManager::UninstallRetryState::~UninstallRetryState() = default;

void ManifestAssetManager::ScheduleUninstallRetry(
    const std::string& public_key) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Don't retry right away since the files are likely still in use. After the
  // last attempt, the next startup retries since the asset still needs cleanup.
  UninstallRetryState& retry_state = uninstall_retries_[public_key];
  retry_state.suppress_uninstall = true;
  if (retry_state.retry_count >= kMaxUninstallRetries) {
    retry_state.timer.reset();
    return;
  }
  ++retry_state.retry_count;
  if (!retry_state.timer) {
    retry_state.timer = std::make_unique<base::OneShotTimer>();
  }
  retry_state.timer->Start(FROM_HERE, kUninstallRetryDelay,
                           base::BindOnce(&ManifestAssetManager::RetryUninstall,
                                          base::Unretained(this), public_key));
}

void ManifestAssetManager::RetryUninstall(const std::string& public_key) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (auto it = uninstall_retries_.find(public_key);
      it != uninstall_retries_.end()) {
    it->second.suppress_uninstall = false;
  }
  UpdateRegistrations();
}

void ManifestAssetManager::OnAssetUninstalled(const std::string& public_key,
                                              bool files_remaining) {
  TRACE_EVENT("optimization_guide", "ManifestAssetManager::OnAssetUninstalled",
              perfetto::Flow::FromPointer(this), "public_key", public_key,
              "files_remaining", files_remaining);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const ComponentContext* context = ledger_->GetContext(public_key);
  if (!context) {
    // The component is not tracked by this manager, so there is no state to
    // update.
    return;
  }
  // The uninstall may have been requested by this manager or by something
  // else (e.g. the component updater unregistering the component).
  const bool was_installed = ledger_->SetUninstallComplete(public_key);
  OnReadyComponentStateChanged();
  if (files_remaining && !context->is_registering()) {
    // Keep the asset marked for cleanup so the leftover files are deleted by a
    // later attempt instead of staying on disk until the next startup.
    ledger_->SetOrphaned(public_key, /*version=*/std::nullopt);
    ScheduleUninstallRetry(public_key);
  } else {
    uninstall_retries_.erase(public_key);
  }
  const proto::OnDemandComponent* component =
      manifest().GetAssetByPublicKey(public_key);
  if (component) {
    UpdateRegistrations();
  }
  const OnDeviceBaseModel model_enum = context->base_model();
  if (was_installed && model_enum != OnDeviceBaseModel::kUnknown) {
    model_observers_->Notify(
        &OnDeviceModelControl::Observer::OnModelUninstalled, model_enum);
  }
  on_capabilities_changed_.Run();
}

void ManifestAssetManager::InstallerRegistered(const std::string& public_key,
                                               const std::string& version) {
  TRACE_EVENT("optimization_guide", "ManifestAssetManager::InstallerRegistered",
              perfetto::Flow::FromPointer(this), "public_key", public_key,
              "version", version);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const ComponentContext* context = ledger_->GetContext(public_key);
  CHECK(context);  // Any asset that is registered should be in the ledger.
  ledger_->SetRegistered(public_key);

  const bool is_already_installed = context->IsReadyFor(version);
  base::UmaHistogramBoolean(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelInstalledAtRegistrationTime." +
          ConvertBaseModelToUmaModelName(context->base_model()),
      is_already_installed);

  const proto::OnDemandComponent* component =
      manifest().GetAssetByPublicKey(public_key);
  MaybeRecordDemandedInstallStagingFreeDiskSpace(*context, component, version,
                                                 is_already_installed);
  if (component) {
    NotifyFactory(public_key, *context);
  }
  UpdateRegistrations();
  on_capabilities_changed_.Run();
}

void ManifestAssetManager::OnAssetReady(const std::string& public_key,
                                        const base::Version& version,
                                        const base::FilePath& install_dir) {
  TRACE_EVENT("optimization_guide", "ManifestAssetManager::OnAssetReady",
              perfetto::Flow::FromPointer(this), "public_key", public_key);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const ComponentContext* context = ledger_->GetContext(public_key);
  CHECK(context);  // Any asset that is ready should be in the ledger.
  if (context->is_uninstalling()) {
    return;
  }
  const bool was_ready = context->IsReady();
  const bool is_new_installation = context->is_registered() && !was_ready;
  const OnDeviceModelControl::ModelInstallState previous_install_state =
      ledger_->OnAssetReady(public_key, install_dir, version);
  OnReadyComponentStateChanged();

  OnDeviceBaseModel model_enum = context->base_model();
  base::UmaHistogramEnumeration(
      "OptimizationGuide.OnDeviceModel.InstalledModel", model_enum);
  if (is_new_installation && context->IsReady()) {
    base::UmaHistogramEnumeration(
        "OptimizationGuide.OnDeviceModel.NewModelInstalled", model_enum);
  }

  // When `OnAssetReady()` fires during registration, `InstallerRegistered()`
  // immediately follows and notifies the factory once registration settles.
  if (!context->is_registering()) {
    NotifyFactory(public_key, *context);
  }
  if (is_new_installation && model_enum != OnDeviceBaseModel::kUnknown &&
      previous_install_state !=
          OnDeviceModelControl::ModelInstallState::kInstalled) {
    model_observers_->Notify(&OnDeviceModelControl::Observer::OnModelInstalled,
                             model_enum);
  }
  UpdateRetryTimer();
  if (was_ready && !context->IsReady()) {
    // A mismatched version replaced a ready install; reconcile registrations so
    // foreground downloads, passive logging, or `kRetain` uninstalls can run.
    UpdateRegistrations();
  }
  on_capabilities_changed_.Run();
}

void ManifestAssetManager::OnUpdateRequestComplete(
    const std::string& public_key,
    update_client::Error error) {
  TRACE_EVENT("optimization_guide",
              "ManifestAssetManager::OnUpdateRequestComplete",
              perfetto::Flow::FromPointer(this), "public_key", public_key);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const ComponentContext* context = ledger_->GetContext(public_key);
  if (context && (context->is_registered() || context->is_registering()) &&
      IsBaseModelAsset(manifest(), context->asset_id())) {
    base::UmaHistogramEnumeration(
        base::StrCat({"OptimizationGuide.ModelExecution."
                      "OnDeviceModelOnDemandUpdateResult.",
                      ConvertBaseModelToUmaModelName(context->base_model())}),
        error);
  }
  if (!context || !context->is_downloading_on_demand()) {
    return;
  }
  const bool retry_immediately = ledger_->OnDownloadIncomplete(
      public_key, delegate_->IsConnectionMetered());
  NotifyFactory(public_key, *context);
  if (retry_immediately) {
    UpdateRegistrations();
  } else {
    UpdateRetryTimer();
  }
  on_capabilities_changed_.Run();
}

void ManifestAssetManager::OnMeteredConnectionChanged() {
  TRACE_EVENT("optimization_guide",
              "ManifestAssetManager::OnMeteredConnectionChanged",
              perfetto::Flow::FromPointer(this));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // `CrxUpdateService::OnConnectionCostChanged()` cancels/resumes active
  // updates on cost changes; here we reset failure backoff, refresh factory
  // eligibility, and start pending foreground downloads via
  // `UpdateRegistrations()`.
  ledger_->OnMeteredConnectionChanged();
  if (!disk_space_status_->IsFresh()) {
    for (const auto& [public_key, context] : ledger_->contexts()) {
      const proto::OnDemandComponent* component =
          manifest().GetAssetByPublicKey(public_key);
      // Eagerly notify initialized components in settled states when disk space
      // is stale so eligibility updates before async disk evaluation finishes.
      if (component &&
          solution_factory().IsAssetInitialized(context.asset_id()) &&
          !context.is_registering()) {
        NotifyFactory(public_key, context);
      }
    }
  }
  UpdateRegistrations();
}

void ManifestAssetManager::NotifyFactory(const std::string& public_key,
                                         const ComponentContext& context) {
  TRACE_EVENT("optimization_guide", "ManifestAssetManager::NotifyFactory",
              perfetto::Flow::FromPointer(this), "public_key", public_key);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const proto::OnDemandComponent* component =
      manifest().GetAssetByPublicKey(public_key);
  if (!component) {
    // The factory doesn't care about this component.
    return;
  }
  ManifestSolutionFactory::AssetState state = base::unexpected(
      ManifestSolutionFactory::AssetUnavailableReason::kNotDownloaded);
  if (std::optional<base::FilePath> install_dir =
          context.GetReadyInstallDir(component->target_version())) {
    state = ManifestSolutionFactory::AssetInfo{.path = *install_dir};
  } else if (!CouldDownloadIgnoringUsage(context, component)) {
    state = base::unexpected(ManifestSolutionFactory::AssetUnavailableReason::
                                 kInsufficientDiskSpace);
  } else if (delegate_->IsConnectionMetered() &&
             !context.is_downloading_on_demand()) {
    state = base::unexpected(
        ManifestSolutionFactory::AssetUnavailableReason::kMeteredNetwork);
  }
  solution_factory().UpdateAssetState(context.asset_id(), state);
}

OnDeviceModelControl::ModelStatus ManifestAssetManager::ComputeModelStatus(
    const ComponentContext* context,
    const proto::OnDemandComponent& component) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!context ||
      !asset_priorities().IsAtLeast(AssetPriority::kEvictable,
                                    context->asset_id()) ||
      !(context->is_registered() || context->is_registering())) {
    return OnDeviceModelControl::ModelStatus::kDownloadable;
  }
  if (context->IsReadyFor(component.target_version())) {
    return OnDeviceModelControl::ModelStatus::kReady;
  }
  const std::optional<std::string> crx_id =
      GetCrxIdFromPublicKeyHex(component.public_key());
  const bool in_progress =
      crx_id && IsComponentUpdateInProgress(component_update_service_, *crx_id);
  if (context->HasConfirmedInstall()) {
    return in_progress ? OnDeviceModelControl::ModelStatus::kUpdating
                       : OnDeviceModelControl::ModelStatus::kReady;
  }
  return in_progress ? OnDeviceModelControl::ModelStatus::kDownloading
                     : OnDeviceModelControl::ModelStatus::kDownloadable;
}

std::vector<mojom::BrokerAssetInfoPtr> ManifestAssetManager::GetBrokerAssets()
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<mojom::BrokerAssetInfoPtr> assets;
  for (const auto& [public_key, context] : ledger_->contexts()) {
    const proto::OnDemandComponent* component =
        manifest().GetAssetByPublicKey(public_key);
    if (!component && !context.NeedsCleanup()) {
      continue;
    }
    auto asset_info = context.ToBrokerAssetInfo(component);

    // Fetch initial download progress if available.
    if (component_update_service_) {
      if (std::optional<std::string> crx_id =
              GetCrxIdFromPublicKeyHex(public_key)) {
        if (auto progress =
                GetDownloadProgress(component_update_service_, *crx_id)) {
          asset_info->bytes_downloaded = progress->first;
          asset_info->bytes_total = progress->second;
        }
      }
    }

    assets.push_back(std::move(asset_info));
  }
  return assets;
}

std::vector<std::pair<mojom::BrokerModelInfoPtr, base::FilePath>>
ManifestAssetManager::GetBrokerModels() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return solution_factory().GetBrokerModels();
}

std::vector<std::pair<OnDeviceModelControl::ModelInfo, base::FilePath>>
ManifestAssetManager::GetCapabilities() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const Manifest& current_manifest = manifest();
  base::flat_map<OnDeviceBaseModel,
                 std::pair<OnDeviceModelControl::ModelInfo, base::FilePath>>
      capabilities_by_model;

  for (const auto& [asset_id, component] :
       current_manifest.GetAssets().on_demand_components()) {
    OnDeviceBaseModel base_model =
        GetBaseModelForComponent(asset_id, component);
    if (base_model == OnDeviceBaseModel::kUnknown ||
        capabilities_by_model.contains(base_model)) {
      continue;
    }
    std::optional<ManifestUiMetadata> ui_metadata =
        GetManifestUiMetadata(component);
    if (!ui_metadata.has_value()) {
      continue;
    }
    const ComponentContext* context =
        ledger_->GetContext(component.public_key());
    OnDeviceModelControl::ModelStatus status =
        ComputeModelStatus(context, component);
    base::FilePath install_dir =
        status == OnDeviceModelControl::ModelStatus::kReady
            ? context->confirmed_install()->dir
            : base::FilePath();
    capabilities_by_model.emplace(
        base_model, std::make_pair(OnDeviceModelControl::ModelInfo(
                                       base_model, status, /*size_bytes=*/0,
                                       ui_metadata->category,
                                       std::move(ui_metadata->display_name)),
                                   std::move(install_dir)));
  }

  std::vector<std::pair<OnDeviceModelControl::ModelInfo, base::FilePath>>
      result;
  result.reserve(capabilities_by_model.size());
  for (auto& [_, entry] : capabilities_by_model) {
    result.push_back(std::move(entry));
  }
  return result;
}

bool ManifestAssetManager::HasPendingCapabilityRegistrations() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (const auto& [asset_id, component] :
       manifest().GetAssets().on_demand_components()) {
    if (GetBaseModelForComponent(asset_id, component) ==
            OnDeviceBaseModel::kUnknown ||
        !GetManifestUiMetadata(component).has_value()) {
      continue;
    }
    const ComponentContext* context =
        ledger_->GetContext(component.public_key());
    if (context && context->is_registering()) {
      return true;
    }
  }
  return false;
}

std::optional<mojom::OnDeviceFeature>
ManifestAssetManager::ResolveFeatureForUseCase(
    const std::string& use_case_name) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (std::optional<mojom::OnDeviceFeature> feature =
          GetFeatureForUseCase(use_case_name)) {
    return feature;
  }
  const auto& use_cases = manifest().GetDeviceCategoryConfig().use_cases();
  auto use_case_it = use_cases.find(use_case_name);
  if (use_case_it == use_cases.end()) {
    return std::nullopt;
  }
  const auto& states = manifest_state_->solution_states().states;
  auto solution_it = states.find(use_case_it->second.solution_recipe_id());
  if (solution_it == states.end() ||
      solution_it->second.status != SolutionState::kReady) {
    return std::nullopt;
  }
  return ToOnDeviceFeature(solution_it->second.config.feature().feature());
}
}  // namespace optimization_guide
