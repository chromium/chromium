// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/trace_event/trace_event.h"
#include "base/types/optional_ref.h"
#include "base/version.h"
#include "build/branding_buildflags.h"
#include "components/optimization_guide/core/model_execution/component_download_observer.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/disk_space_status.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/on_device_model_download_progress_manager.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/public/mojom/model_broker_debug.mojom.h"
#include "components/prefs/pref_service.h"
#include "components/update_client/crx_update_item.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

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
    ManifestAssetManagerDelegate& delegate,
    component_updater::ComponentUpdateService* component_update_service,
    base::ObserverList<OnDeviceModelControl::Observer>& model_observers,
    std::unique_ptr<ManifestSolutionFactory> factory)
    : local_state_(local_state),
      usage_tracker_(usage_tracker),
      delegate_(delegate),
      component_update_service_(component_update_service),
      model_observers_(model_observers),
      ledger_(local_state),
      disk_space_status_(
          delegate,
          base::BindRepeating(&ManifestAssetManager::OnDiskSpaceEvaluated,
                              base::Unretained(this))) {
  delegate_->SetAssetManager(weak_ptr_factory_.GetWeakPtr());

  // Load persistent state from the ledger immediately on startup.
  ledger_.Load();

  // Update with the initial factory. This will call UpdateRegistration.
  UpdateSolutionFactory(std::move(factory));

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

void ManifestAssetManager::RecordRegistrationMode(ComponentContext& context,
                                                  RegistrationMode mode) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  static_assert(static_cast<int>(RegistrationMode::kMaxValue) < 8);
  if (!IsBaseModelAsset(factory_->manifest(), context.asset_id()) ||
      !context.MarkRegistrationModeLogged(static_cast<int>(mode))) {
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
  const ComponentContext* context = ledger_.GetContext(public_key);
  if (!context || context->state() == ComponentState::kNotRegistered ||
      context->state() == ComponentState::kUninstalling ||
      !IsBaseModelAsset(factory_->manifest(), context->asset_id())) {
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
  if (!factory_) {
    return std::nullopt;
  }

  const auto& on_demand_components =
      factory_->manifest().GetAssets().on_demand_components();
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
  if (!factory_) {
    return std::nullopt;
  }

  base::optional_ref<const absl::flat_hash_set<Manifest::AssetId>>
      required_assets = factory_->manifest().GetRequiredAssets(use_case);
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

void ManifestAssetManager::UpdateSolutionFactory(
    std::unique_ptr<ManifestSolutionFactory> factory) {
  TRACE_EVENT("optimization_guide",
              "ManifestAssetManager::UpdateSolutionFactory",
              perfetto::Flow::FromPointer(this));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // TODO(holte): Potentially defer stopping the old factory from providing new
  // solutions until we actually download assets for the new factory.
  factory_ = std::move(factory);
  std::erase_if(progress_managers_, [&](const auto& item) {
    const auto& [use_case, entry] = item;
    return GetRequiredComponentIdsForUseCase(use_case) != entry.component_ids;
  });
  if (std::optional<base::ByteSize> free_space =
          disk_space_status_.free_space()) {
    factory_->UpdateFreeDiskSpace(free_space);
  }

  // Mark the manifest asset as ready. This is deferred until now let the
  // AssetManager decide when the factory can start providing solutions.
  factory_->UpdateAssetState(kManifestAssetName,
                             ManifestSolutionFactory::AssetInfo{
                                 .path = factory_->manifest().GetDirectory()});

  // Make sure the ledger tracks all assets in the new manifest.
  std::vector<std::string> keys_to_save;
  for (const auto& [asset_id, component] :
       factory_->manifest().GetAssets().on_demand_components()) {
    ComponentContext& context =
        *ledger_.GetOrCreateContext(component.public_key());
    OnDeviceBaseModel base_model =
        GetBaseModelForComponent(asset_id, component);
    if ((context.asset_id() != asset_id ||
         context.base_model() != base_model) &&
        (context.NeedsCleanup() ||
         context.install_state() !=
             OnDeviceModelControl::ModelInstallState::kNeverInstalled)) {
      keys_to_save.push_back(component.public_key());
    }
    context.SetAssetId(asset_id);
    context.SetBaseModel(base_model);
  }
  if (!keys_to_save.empty()) {
    ledger_.SaveContexts(keys_to_save);
  }

  RecomputeAssetPriorities();
}

void ManifestAssetManager::RefreshSolutions() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (factory_) {
    factory_->UpdateSolutions();
  }
}

void ManifestAssetManager::EnsureDiskSpaceEvaluated(
    base::OnceClosure on_complete) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  disk_space_status_.EnsureEvaluated(std::move(on_complete));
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
  if (!factory_) {
    return;
  }
  base::optional_ref<const absl::flat_hash_set<Manifest::AssetId>>
      required_assets = factory_->manifest().GetRequiredAssets(use_case_name);
  if (!required_assets) {
    return;
  }

  bool needs_registration_update = false;
  for (const auto& asset_id : *required_assets) {
    const proto::OnDemandComponent* component =
        factory_->manifest().GetAssetById(asset_id);
    if (!component) {
      continue;
    }
    const ComponentContext* context =
        ledger_.GetContext(component->public_key());
    if (!context || context->state() == ComponentState::kRegistering ||
        context->state() == ComponentState::kUninstalling) {
      continue;
    }
    if (context->state() == ComponentState::kNotRegistered ||
        context->requested_version() != component->target_version()) {
      if (!disk_space_status_.IsFresh() ||
          disk_space_status_.IsSufficientForOnDemandInstall()) {
        needs_registration_update = true;
        break;
      }
      continue;
    }
    if (context->state() == ComponentState::kRegistered &&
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
  asset_priorities_ = AssetPriorities(factory_->manifest(), *usage_tracker_);
  UpdateRegistrations();
}

void ManifestAssetManager::UninstallAllAssets() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (const auto& [use_case_name, _] :
       factory_->manifest().GetDeviceCategoryConfig().use_cases()) {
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
       factory_->manifest().GetAssets().on_demand_components()) {
    ComponentContext* context = ledger_.GetContext(component.public_key());
    if (GetBaseModelForComponent(asset_id, component) != base_model ||
        ComputeModelStatus(context, component) !=
            OnDeviceModelControl::ModelStatus::kDownloadable) {
      continue;
    }
    if (context && context->state() != ComponentState::kOnDemandDownloading) {
      context->retry_backoff().Reset();
    }
    for (const auto& use_case_name :
         factory_->manifest().GetUseCasesRequiringAsset(asset_id)) {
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
       factory_->manifest().GetAssets().on_demand_components()) {
    if (GetBaseModelForComponent(asset_id, component) != base_model ||
        ComputeModelStatus(ledger_.GetContext(component.public_key()),
                           component) !=
            OnDeviceModelControl::ModelStatus::kReady) {
      continue;
    }
    for (const auto& use_case_name :
         factory_->manifest().GetUseCasesRequiringAsset(asset_id)) {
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
  std::vector<std::string> keys_to_save;
  for (const auto& asset : installed_assets) {
    ComponentContext& context =
        *ledger_.GetOrCreateContext(asset.public_key_hex);
    if (!context.NeedsCleanup()) {
      context.SetOrphaned(asset.version);
      keys_to_save.push_back(asset.public_key_hex);
    }
  }
  if (!keys_to_save.empty()) {
    ledger_.SaveContexts(keys_to_save);
    UpdateRegistrations();
  }
}

void ManifestAssetManager::OnDiskSpaceEvaluated() {
  TRACE_EVENT("optimization_guide",
              "ManifestAssetManager::OnDiskSpaceEvaluated",
              perfetto::Flow::FromPointer(this));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  factory_->UpdateFreeDiskSpace(disk_space_status_.free_space());
  UpdateMidSessionLowDiskState(disk_space_status_.free_space());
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
      !disk_space_status_.IsSufficientForOnDemandInstall() ||
      !ShouldRetain(context)) {
    return;
  }
  // Restrict to large (O(GiB)) general purpose base models so smaller asset
  // (e.g. classifier, adaptations) downloads do not dilute staging-space
  // metrics.
  if (!IsBaseModelAsset(factory_->manifest(), context.asset_id())) {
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
  return std::ranges::any_of(ledger_.contexts(), [](const auto& entry) {
    return entry.second.state() == ComponentState::kReady;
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
        const bool has_loaded_model = factory_->HasLoadedModel();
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
  if (asset_priorities_.IsAtLeast(AssetPriority::kBestEffort,
                                  context.asset_id())) {
    return true;
  }
  if (!asset_priorities_.IsAtLeast(AssetPriority::kEvictable,
                                   context.asset_id())) {
    return false;
  }
  if (IsEvictionEnabled() && !asset_priorities_.IsAtLeast(
                                 AssetPriority::kRetain, context.asset_id())) {
    return false;
  }
  // Below `kBestEffort`, only retain weights already installed on disk (or
  // recorded as installed in the ledger prior to startup registration).
  return context.state() == ComponentState::kReady ||
         (context.state() == ComponentState::kNotRegistered &&
          context.install_state() ==
              OnDeviceModelControl::ModelInstallState::kInstalled);
}

bool ManifestAssetManager::ShouldRegisterNewVersion(
    const ComponentContext& context) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(disk_space_status_.IsFresh());
  if (!disk_space_status_.IsSufficientForOnDemandInstall()) {
    if (std::optional<base::ByteSize> free_space =
            disk_space_status_.free_space()) {
      base::UmaHistogramCounts100(
          "OptimizationGuide.ModelExecution.OnDeviceModelInstallCriteria."
          "AtRegistration.DiskSpaceWhenNotEnoughAvailable",
          free_space->InGiB());
    }
    return false;
  }
  return asset_priorities_.IsAtLeast(AssetPriority::kBestEffort,
                                     context.asset_id());
}

bool ManifestAssetManager::ShouldInstallOrRetain(
    const ComponentContext& context,
    const proto::OnDemandComponent* component) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(disk_space_status_.IsFresh());
  if (!component) {
    return false;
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
  return true;
#else
  // TODO(crbug.com/573369512): Also check
  // `IsFreeDiskSpaceTooLowForOnDeviceModelInstall` (<= 5 GiB) here instead of
  // in `ManifestMonitor` so that uninstalling due to critically low disk space
  // still keeps the manifest loaded and reports `kInsufficientDiskSpace`.
  // TODO(crbug.com/582363115): Reconcile `requested_version()` with actual
  // installation/download state from `ComponentUpdater` so registered but
  // uninstalled components do not bypass the install disk-space check.
  return context.requested_version() == component->target_version()
             ? ShouldRetain(context)
             : ShouldRegisterNewVersion(context);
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
         disk_space_status_.IsSufficientForOnDemandInstall();
}

bool ManifestAssetManager::ShouldRequestForegroundDownload(
    const ComponentContext& context) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return asset_priorities_.IsAtLeast(AssetPriority::kUserBlocking,
                                     context.asset_id());
}

void ManifestAssetManager::MaybeStartForegroundDownload(
    const std::string& public_key,
    ComponentContext& context) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (context.state() != ComponentState::kRegistered ||
      !ShouldRequestForegroundDownload(context) ||
      delegate_->IsConnectionMetered() || context.retry_backoff().IsActive()) {
    return;
  }
  context.SetOnDemandDownloading();
  RecordRegistrationMode(context, RegistrationMode::kForegroundOnDemand);
  // This doesn't change a persistent state, so it's okay to not save.
  delegate_->RequestUpdate(public_key, /*is_background=*/false);
}

void ManifestAssetManager::UpdateRetryTimer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<base::TimeTicks> earliest_retry_time;
  if (!delegate_->IsConnectionMetered()) {
    for (const auto& [public_key, context] : ledger_.contexts()) {
      if (context.state() != ComponentState::kRegistered ||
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
  for (const auto& [public_key, context] : ledger_.contexts()) {
    const proto::OnDemandComponent* component =
        factory_->manifest().GetAssetByPublicKey(public_key);
    if (component &&
        context.requested_version() == component->target_version() &&
        // Exclude assets explicitly requested to be uninstalled.
        asset_priorities_.IsAtLeast(AssetPriority::kEvictable,
                                    context.asset_id()) &&
        !asset_priorities_.IsAtLeast(AssetPriority::kRetain,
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
  Manifest::UninstallReason log_reason =
      factory_->manifest().uninstall_reason();
  if (component) {
    if (!context.HasValidRequestedVersion()) {
      log_reason = Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir;
    } else if (!asset_priorities_.IsAtLeast(AssetPriority::kEvictable,
                                            context.asset_id())) {
      log_reason = Manifest::UninstallReason::kUserRequested;
    } else if (IsEvictionEnabled() &&
               !asset_priorities_.IsAtLeast(AssetPriority::kRetain,
                                            context.asset_id())) {
      log_reason = Manifest::UninstallReason::kEvicted;
    } else if (context.requested_version() != component->target_version() ||
               context.has_installed_version()) {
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
       factory_->manifest().GetAssets().on_demand_components()) {
    if (!asset_priorities_.IsAtLeast(AssetPriority::kUserBlocking, asset_id)) {
      continue;
    }
    const auto* context = ledger_.GetContext(component.public_key());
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
  const bool needs_disk_evaluation = !disk_space_status_.IsFresh();
  const bool needs_foreground_evaluation =
      needs_disk_evaluation && AnyAssetIsUserBlockingAndNotReady();
  delegate_->SetDiskSpaceCheckPriority(
      ManifestMonitorDelegate::DiskSpaceCheckReason::kAssetRegistration,
      needs_foreground_evaluation);
  if (needs_disk_evaluation) {
    // Don't do anything yet, just refresh the disk space status.
    disk_space_status_.EnsureEvaluated();
    return;
  }

  RecordEvictableAssetsCount();

  std::vector<std::string> keys_to_save;
  for (auto& [public_key, context] : ledger_.GetMutableContexts()) {
    if (context.state() == ComponentState::kRegistering) {
      // Can't do anything right now during registering, wait for callbacks.
      continue;
    }
    const proto::OnDemandComponent* component =
        factory_->manifest().GetAssetByPublicKey(public_key);
    if (context.state() == ComponentState::kUninstalling) {
      if (component) {
        NotifyFactory(public_key, context);
      }
      continue;
    }
    if (!ShouldInstallOrRetain(context, component)) {
      if (context.NeedsCleanup()) {
        context.SetUninstalling(RecordUninstallReason(context, component));
        OnReadyComponentStateChanged();

        keys_to_save.push_back(public_key);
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

    if (context.state() == ComponentState::kNotRegistered ||
        context.requested_version() != component->target_version()) {
      context.SetRegistering(component->target_version());
      OnReadyComponentStateChanged();
      keys_to_save.push_back(public_key);
      delegate_->RegisterOnDemandComponent(
          public_key, component->target_version(), context.asset_id());
      // If the asset was already initialized (e.g. previously reported
      // `kInsufficientDiskSpace`), notify the factory now so the solution
      // transitions to `kPendingAssets` while registration is in flight.
      // On initial startup, defer notifying until registration completes (via
      // `InstallerRegistered()` or `OnAssetReady()`), because the asset may
      // already be present on disk.
      if (factory_->IsAssetInitialized(context.asset_id())) {
        NotifyFactory(public_key, context);
      }
      continue;
    }

    if (!context.ShouldNotifyFactory()) {
      // Registration completed recently and we've observed that we have the
      // right version, but we are waiting for the path from the updater.
      continue;
    }

    // Registration is complete, so we know the state of the asset and can
    // notify the factory.
    NotifyFactory(public_key, context);

    if (context.state() == ComponentState::kRegistered) {
      if (ShouldRequestForegroundDownload(context)) {
        MaybeStartForegroundDownload(public_key, context);
      } else {
        RecordRegistrationMode(context, RegistrationMode::kPassiveBackground);
      }
      continue;
    }
    CHECK(context.state() == ComponentState::kOnDemandDownloading ||
          context.state() == ComponentState::kReady);
  }
  if (!keys_to_save.empty()) {
    ledger_.SaveContexts(keys_to_save);
  }
  UpdateRetryTimer();
}

void ManifestAssetManager::UninstallComponent(const std::string& public_key) {
  TRACE_EVENT("optimization_guide", "ManifestAssetManager::UninstallComponent",
              perfetto::Flow::FromPointer(this), "public_key", public_key);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  delegate_->Uninstall(public_key);
}

void ManifestAssetManager::OnAssetUninstalled(const std::string& public_key) {
  TRACE_EVENT("optimization_guide", "ManifestAssetManager::OnAssetUninstalled",
              perfetto::Flow::FromPointer(this), "public_key", public_key);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ComponentContext* context = ledger_.GetContext(public_key);
  if (!context) {
    // The component is not tracked by this manager, so there is no state to
    // update.
    return;
  }
  // The uninstall may have been requested by this manager or by something
  // else (e.g. the component updater unregistering the component).
  const bool was_installed = context->SetUninstallComplete();
  OnReadyComponentStateChanged();
  ledger_.SaveContexts({public_key});
  const proto::OnDemandComponent* component =
      factory_->manifest().GetAssetByPublicKey(public_key);
  if (component) {
    UpdateRegistrations();
  }
  const OnDeviceBaseModel model_enum = context->base_model();
  if (was_installed && model_enum != OnDeviceBaseModel::kUnknown) {
    model_observers_->Notify(
        &OnDeviceModelControl::Observer::OnModelUninstalled, model_enum);
  }
}

void ManifestAssetManager::InstallerRegistered(const std::string& public_key,
                                               const std::string& version,
                                               bool is_already_installed) {
  TRACE_EVENT("optimization_guide", "ManifestAssetManager::InstallerRegistered",
              perfetto::Flow::FromPointer(this), "public_key", public_key,
              "version", version, "is_already_installed", is_already_installed);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ComponentContext* context = ledger_.GetContext(public_key);
  CHECK(context);  // Any asset that is registered should be in the ledger.
  if (context->state() == ComponentState::kUninstalling) {
    return;
  }
  if (is_already_installed) {
    context->SetReadySoon();
  } else {
    context->SetRegistered();
    OnReadyComponentStateChanged();
  }
  base::UmaHistogramBoolean(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelInstalledAtRegistrationTime." +
          ConvertBaseModelToUmaModelName(context->base_model()),
      is_already_installed);

  const proto::OnDemandComponent* component =
      factory_->manifest().GetAssetByPublicKey(public_key);
  MaybeRecordDemandedInstallStagingFreeDiskSpace(*context, component, version,
                                                 is_already_installed);
  if (component) {
    if (component->target_version() != version) {
      // We know we don't have the right version.
      NotifyFactory(public_key, *context);
    } else if (!is_already_installed) {
      // We know we don't have it installed.
      NotifyFactory(public_key, *context);
    }
    // Otherwise, we already have the right version installed, so we can wait
    // for OnAssetReady.
  }
  UpdateRegistrations();
}

void ManifestAssetManager::OnAssetReady(const std::string& public_key,
                                        const base::Version& version,
                                        const base::FilePath& install_dir) {
  TRACE_EVENT("optimization_guide", "ManifestAssetManager::OnAssetReady",
              perfetto::Flow::FromPointer(this), "public_key", public_key);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ComponentContext* context = ledger_.GetContext(public_key);
  CHECK(context);  // Any asset that is ready should be in the ledger.
  if (context->state() == ComponentState::kUninstalling) {
    return;
  }
  bool is_new_installation =
      (context->state() == ComponentState::kRegistered ||
       context->state() == ComponentState::kOnDemandDownloading);
  const OnDeviceModelControl::ModelInstallState previous_install_state =
      context->SetReady(install_dir, version);
  if (previous_install_state !=
      OnDeviceModelControl::ModelInstallState::kInstalled) {
    ledger_.SaveContexts({public_key});
  }

  OnDeviceBaseModel model_enum = context->base_model();
  base::UmaHistogramEnumeration(
      "OptimizationGuide.OnDeviceModel.InstalledModel", model_enum);
  if (is_new_installation) {
    base::UmaHistogramEnumeration(
        "OptimizationGuide.OnDeviceModel.NewModelInstalled", model_enum);
  }

  NotifyFactory(public_key, *context);
  if (is_new_installation && model_enum != OnDeviceBaseModel::kUnknown &&
      previous_install_state !=
          OnDeviceModelControl::ModelInstallState::kInstalled) {
    model_observers_->Notify(&OnDeviceModelControl::Observer::OnModelInstalled,
                             model_enum);
  }
  UpdateRetryTimer();
}

void ManifestAssetManager::OnUpdateRequestComplete(
    const std::string& public_key,
    update_client::Error error) {
  TRACE_EVENT("optimization_guide",
              "ManifestAssetManager::OnUpdateRequestComplete",
              perfetto::Flow::FromPointer(this), "public_key", public_key);
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ComponentContext* context = ledger_.GetContext(public_key);
  if (context && context->state() != ComponentState::kNotRegistered &&
      context->state() != ComponentState::kUninstalling &&
      IsBaseModelAsset(factory_->manifest(), context->asset_id())) {
    base::UmaHistogramEnumeration(
        base::StrCat({"OptimizationGuide.ModelExecution."
                      "OnDeviceModelOnDemandUpdateResult.",
                      ConvertBaseModelToUmaModelName(context->base_model())}),
        error);
  }
  if (!context || context->state() != ComponentState::kOnDemandDownloading) {
    return;
  }
  context->SetRegistered();
  const bool retry_immediately = context->retry_backoff().OnDownloadIncomplete(
      delegate_->IsConnectionMetered());
  NotifyFactory(public_key, *context);
  if (retry_immediately) {
    UpdateRegistrations();
  } else {
    UpdateRetryTimer();
  }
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
  for (auto& [public_key, context] : ledger_.GetMutableContexts()) {
    context.retry_backoff().OnMeteredConnectionChanged(
        context.state() == ComponentState::kOnDemandDownloading);
    const proto::OnDemandComponent* component =
        factory_->manifest().GetAssetByPublicKey(public_key);
    // Eagerly notify initialized components in settled states when disk space
    // is stale so eligibility updates before async disk evaluation finishes.
    if (!disk_space_status_.IsFresh() && component &&
        factory_->IsAssetInitialized(context.asset_id()) &&
        context.ShouldNotifyFactory()) {
      NotifyFactory(public_key, context);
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
      factory_->manifest().GetAssetByPublicKey(public_key);
  if (!component) {
    // The factory doesn't care about this component.
    return;
  }
  ManifestSolutionFactory::AssetState state =
      context.AsAssetState(component->target_version());
  if (!state.has_value()) {
    if (!CouldDownloadIgnoringUsage(context, component)) {
      state = base::unexpected(ManifestSolutionFactory::AssetUnavailableReason::
                                   kInsufficientDiskSpace);
    } else if (delegate_->IsConnectionMetered() &&
               context.state() != ComponentState::kOnDemandDownloading) {
      state = base::unexpected(
          ManifestSolutionFactory::AssetUnavailableReason::kMeteredNetwork);
    }
  }
  factory_->UpdateAssetState(context.asset_id(), state);
}

OnDeviceModelControl::ModelStatus ManifestAssetManager::ComputeModelStatus(
    const ComponentContext* context,
    const proto::OnDemandComponent& component) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!context ||
      !asset_priorities_.IsAtLeast(AssetPriority::kEvictable,
                                   context->asset_id()) ||
      context->state() == ComponentState::kNotRegistered ||
      context->state() == ComponentState::kUninstalling) {
    return OnDeviceModelControl::ModelStatus::kDownloadable;
  }
  if (context->IsReadyFor(component.target_version())) {
    return OnDeviceModelControl::ModelStatus::kReady;
  }
  const std::optional<std::string> crx_id =
      GetCrxIdFromPublicKeyHex(component.public_key());
  const bool in_progress =
      crx_id && IsComponentUpdateInProgress(component_update_service_, *crx_id);
  if (context->has_installed_version()) {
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
  for (const auto& [public_key, context] : ledger_.contexts()) {
    const proto::OnDemandComponent* component =
        factory_->manifest().GetAssetByPublicKey(public_key);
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
  return factory_->GetBrokerModels();
}

std::vector<std::pair<OnDeviceModelControl::ModelInfo, base::FilePath>>
ManifestAssetManager::GetCapabilities() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!factory_) {
    return {};
  }

  const Manifest& manifest = factory_->manifest();
  base::flat_map<OnDeviceBaseModel,
                 std::pair<OnDeviceModelControl::ModelInfo, base::FilePath>>
      capabilities_by_model;

  for (const auto& [asset_id, component] :
       manifest.GetAssets().on_demand_components()) {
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
        ledger_.GetContext(component.public_key());
    OnDeviceModelControl::ModelStatus status =
        ComputeModelStatus(context, component);
    base::FilePath install_dir =
        status == OnDeviceModelControl::ModelStatus::kReady
            ? *context->install_dir()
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

OnDeviceModelControl::ModelInstallState
ManifestAssetManager::GetModelInstallState(const PrefService& local_state,
                                           OnDeviceBaseModel base_model) {
  return AssetLedger::GetModelInstallState(local_state, base_model);
}

}  // namespace optimization_guide
