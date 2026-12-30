// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_broker_state.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/containers/extend.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/to_string.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/trace_event/trace_event.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_validation.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/per_manifest_state.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/core/model_execution/on_device_model_access_controller.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "components/prefs/pref_service.h"

namespace optimization_guide {

namespace {

void LogEligibilityReason(mojom::OnDeviceFeature feature,
                          OnDeviceModelEligibilityReason reason) {
  base::UmaHistogramEnumeration(
      base::StrCat(
          {"OptimizationGuide.ModelExecution.OnDeviceModelEligibilityReason.",
           GetVariantName(feature)}),
      reason);
}

void LogPostInitEligibilityReason(
    ModelBrokerImpl::EligibilityRequestType request_type,
    mojom::OnDeviceFeature feature,
    OnDeviceModelEligibilityReason reason) {
  std::string_view metric_name;
  switch (request_type) {
    case ModelBrokerImpl::EligibilityRequestType::kCheckAvailability:
      metric_name = "ModelBrokerAvailabilityEligibilityReason.";
      break;
    case ModelBrokerImpl::EligibilityRequestType::kRequestAssets:
      metric_name = "ModelBrokerAssetRequestEligibilityReason.";
      break;
  }
  base::UmaHistogramEnumeration(
      base::StrCat({"OptimizationGuide.ModelExecution.", metric_name,
                    GetVariantName(feature)}),
      reason);
}

ModelBrokerImpl::FeatureConfigs GetFeatureConfigs(const Manifest& manifest) {
  switch (manifest.uninstall_reason()) {
    case Manifest::UninstallReason::kInsufficientDisk:
      return base::unexpected(
          ModelBrokerImpl::ConfigUnavailableReason::kInsufficientDisk);
    case Manifest::UninstallReason::kDisallowedByPolicy:
      return base::unexpected(
          ModelBrokerImpl::ConfigUnavailableReason::kDisallowedByPolicy);
    case Manifest::UninstallReason::kDeviceNotCapable:
      return base::unexpected(
          ModelBrokerImpl::ConfigUnavailableReason::kDeviceNotCapable);
    case Manifest::UninstallReason::kDisallowedByUser:
      return base::unexpected(
          ModelBrokerImpl::ConfigUnavailableReason::kDisallowedByUser);
    case Manifest::UninstallReason::kObsolete:
      break;
    case Manifest::UninstallReason::kUnknown:
    case Manifest::UninstallReason::kEvicted:
    case Manifest::UninstallReason::kUserRequested:
    case Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir:
    case Manifest::UninstallReason::kTargetVersionChanged:
    case Manifest::UninstallReason::kIncompleteDownload:
      NOTREACHED();
  }
  ModelBrokerImpl::FeatureConfigMap feature_configs;
  for (const auto& [name, config] :
       manifest.GetDeviceCategoryConfig().feature_configs()) {
    if (auto feature = GetFeatureForUseCase(name)) {
      feature_configs[*feature] = config;
    }
  }
  return feature_configs;
}

}  // namespace

ManifestBrokerState::ManifestBrokerState(
    PrefService& local_state,
    std::unique_ptr<ManifestAssetManagerDelegate> delegate,
    on_device_model::ServiceClient::LaunchFn launch_fn,
    component_updater::ComponentUpdateService* component_update_service,
    IsModelEnabledCallback is_model_enabled)
    : local_state_(local_state),
      delegate_(std::move(delegate)),
      service_client_(std::move(launch_fn)),
      component_update_service_(component_update_service),
      is_model_enabled_(std::move(is_model_enabled)),
      usage_tracker_(&local_state),
      model_broker_impl_(
          usage_tracker_,
          base::BindRepeating(
              &ManifestBrokerState::EnsureConsumerInitialization,
              base::Unretained(this)),
          base::BindRepeating(&ManifestBrokerState::AddDownloadProgressObserver,
                              base::Unretained(this)),
          base::BindRepeating(&DiskSpaceStatus::EnsureEvaluated,
                              base::Unretained(&disk_space_status_)),
          base::BindRepeating(&ManifestBrokerState::RecordPostInitEligibility,
                              base::Unretained(this))),
      performance_classifier_(&local_state, service_client_.GetSafeRef()),
      manifest_monitor_(
          local_state,
          performance_classifier_,
          disk_space_status_,
          *delegate_,
          base::BindRepeating(&ManifestBrokerState::OnManifestUpdated,
                              base::Unretained(this))),
      manifest_validator_(access_controller_, model_broker_impl_) {
  CHECK(is_model_enabled_);
  service_disconnect_subscription_ = service_client_.AddOnDisconnectCallback(
      base::BindRepeating(&ManifestBrokerState::OnServiceDisconnected,
                          weak_ptr_factory_.GetWeakPtr()));
  ledger_.Load();
  base::UmaHistogramBoolean(
      "OptimizationGuide.OnDeviceModel.ManifestBrokerInstantiated", true);
}

ManifestBrokerState::~ManifestBrokerState() = default;

void ManifestBrokerState::AddDownloadProgressObserver(
    const std::string& use_case,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer) {
  if (asset_manager_) {
    asset_manager_->AddDownloadProgressObserver(use_case, std::move(observer));
  }
}

void ManifestBrokerState::AddAssetDownloadObserver(
    const std::string& asset_name,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer) {
  if (asset_manager_) {
    asset_manager_->AddAssetDownloadObserver(asset_name, std::move(observer));
  }
}

void ManifestBrokerState::BindModelBroker(
    mojo::PendingReceiver<mojom::ModelBroker> receiver) {
  if (!features::IsOnDeviceExecutionEnabled()) {
    return;
  }
  model_broker_impl_.BindBroker(std::move(receiver));
}

void ManifestBrokerState::BindModelBrokerDebug(
    base::PassKey<on_device_internals::PageHandler> key,
    mojo::PendingReceiver<mojom::ModelBrokerDebug> receiver) {
  receivers_.Add(this, std::move(receiver));
}

OnDeviceModelControl* ManifestBrokerState::GetModelControl() {
  return this;
}

std::unique_ptr<OnDeviceSession> ManifestBrokerState::StartSession(
    mojom::OnDeviceFeature feature,
    const SessionConfigParams& config_params,
    base::WeakPtr<OptimizationGuideLogger> logger) {
  if (!features::IsOnDeviceExecutionEnabled()) {
    return nullptr;
  }
  TRACE_EVENT("optimization_guide", "ManifestBrokerState::StartSession",
              "feature", base::ToString(feature));
  OnDeviceModelEligibilityReason reason = GetOnDeviceModelEligibility(feature);
  LogEligibilityReason(feature, reason);
  usage_tracker_.RaisePriority(ToUseCaseName(feature),
                               UsageTracker::Priority::kUserBlocking);

  // Return if we cannot do anything more for right now.
  if (reason != OnDeviceModelEligibilityReason::kSuccess) {
    // Trigger initialization while still uninitialized (`kUnknown`), or
    // re-evaluate disk space on transient failures (`kTransientError`) where
    // `RaisePriority()` above is a no-op if priority was already high. Avoid
    // periodic disk-space checks for permanent or in-progress reasons.
    auto unavailable_reason = AvailabilityFromEligibilityReason(reason);
    if (unavailable_reason == mojom::ModelUnavailableReason::kUnknown ||
        unavailable_reason == mojom::ModelUnavailableReason::kTransientError) {
      EnsureInitialization(BrokerInit::TaskCallback());
      disk_space_status_.EnsureEvaluated();
    }
    VLOG(1) << "Failed to create Session:" << reason;
    return nullptr;
  }
  // Client should be non-null because GetOnDeviceModelEligibility above
  // succeeded.
  return model_broker_impl_.GetSolutionProvider(feature)
      .local_subscriber()
      .client()
      ->CreateSession(config_params, logger);
}

OnDeviceModelEligibilityReason ManifestBrokerState::GetOnDeviceModelEligibility(
    mojom::OnDeviceFeature feature) {
  if (!features::IsOnDeviceExecutionEnabled()) {
    return OnDeviceModelEligibilityReason::kFeatureNotEnabled;
  }
  TRACE_EVENT("optimization_guide",
              "ManifestBrokerState::GetOnDeviceModelEligibility", "feature",
              base::ToString(feature));
  // TODO(holte): We many want to flush factory to avoid kUnknown responses,
  // but we might not actually need to.  Things should be moving away from
  // this interface already.
  // if (asset_manager_) {
  //   asset_manager_->factory_->UpdateSolutions();
  // }

  return model_broker_impl_.GetSolutionProvider(feature).eligibility();
}

void ManifestBrokerState::GetOnDeviceModelEligibilityAsync(
    mojom::OnDeviceFeature feature,
    const on_device_model::Capabilities& capabilities,
    base::OnceCallback<void(OnDeviceModelEligibilityReason)> callback) {
  if (!features::IsOnDeviceExecutionEnabled()) {
    std::move(callback).Run(OnDeviceModelEligibilityReason::kFeatureNotEnabled);
    return;
  }
  auto on_init =
      base::BindOnce(&ManifestBrokerState::FinishGetOnDeviceModelEligibility,
                     weak_ptr_factory_.GetWeakPtr(), feature, capabilities,
                     std::move(callback));
  if (!broker_init_.is_complete() || !asset_manager_ ||
      GetOnDeviceModelEligibility(feature) ==
          OnDeviceModelEligibilityReason::kSuccess) {
    EnsureConsumerInitialization(std::move(on_init));
    return;
  }
  PromoteInitialization();
  disk_space_status_.EnsureEvaluated(base::BindOnce(
      [](base::WeakPtr<ManifestBrokerState> self,
         BrokerInit::TaskCallback callback) {
        if (self) {
          self->broker_init_.QueueConsumerTask(std::move(callback));
        }
      },
      weak_ptr_factory_.GetWeakPtr(), std::move(on_init)));
}

void ManifestBrokerState::PromoteInitialization() {
  // Hurry initialization disk checks, manifest loading, and performance class.
  if (!manifest_initialization_complete_) {
    delegate_->SetDiskSpaceCheckPriority(
        ManifestMonitorDelegate::DiskSpaceCheckReason::kInitialization,
        /*user_visible=*/true);
  }
  performance_classifier_.EnsurePerformanceClassAvailable(base::DoNothing());
  manifest_monitor_.RaiseLoadPriority();
}

void ManifestBrokerState::EnsureInitialization(
    BrokerInit::TaskCallback callback) {
  PromoteInitialization();
  if (callback) {
    broker_init_.QueueTask(std::move(callback));
  }
}

void ManifestBrokerState::OnDiskSpaceEvaluated() {
  if (asset_manager_) {
    asset_manager_->OnDiskSpaceEvaluated();
  }
}

void ManifestBrokerState::EnsureConsumerInitialization(
    BrokerInit::TaskCallback callback) {
  PromoteInitialization();
  broker_init_.QueueConsumerTask(std::move(callback));
}

void ManifestBrokerState::OnManifestUpdated(std::optional<Manifest> manifest) {
  TRACE_EVENT("optimization_guide", "ManifestBrokerState::OnManifestUpdated");
  manifest_initialization_complete_ = false;
  if (!manifest.has_value()) {
    // `std::nullopt` only arrives before any manifest is selected (when no
    // manifest is installed or loading fails), so finish init with features
    // unavailable and leave installed models alone.
    CHECK(!asset_manager_);
    model_broker_impl_.SetFeatureConfigs(base::unexpected(
        ModelBrokerImpl::ConfigUnavailableReason::kManifestUnavailable));
    for (mojom::OnDeviceFeature feature : OnDeviceFeatureSet::All()) {
      model_broker_impl_.GetSolutionProvider(feature).Update(base::unexpected(
          OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled));
    }
    FinishManifestInitialization();
    NotifyObserversOfBrokerStateChange();
    return;
  }

  model_broker_impl_.SetFeatureConfigs(GetFeatureConfigs(*manifest));

  // Make sure the ledger tracks all assets and current asset IDs before
  // creating or updating the solution factory and asset manager.
  ledger_.TrackAssets(*manifest);

  // Init will complete the first time we finish loading all available assets
  // for a manifest.
  const bool has_assets = manifest->HasAssets();
  auto manifest_state = std::make_unique<PerManifestState>(
      std::move(*manifest), usage_tracker_, model_broker_impl_, service_client_,
      access_controller_, performance_classifier_,
      base::BindOnce(&ManifestBrokerState::OnSolutionFactoryInit,
                     weak_ptr_factory_.GetWeakPtr(), has_assets),
      base::BindRepeating(
          &ManifestBrokerState::NotifyObserversOfBrokerStateChange,
          weak_ptr_factory_.GetWeakPtr()));
  if (!asset_manager_) {
    asset_manager_ = std::make_unique<ManifestAssetManager>(
        *local_state_, usage_tracker_, ledger_, disk_space_status_, *delegate_,
        component_update_service_, model_observers_, std::move(manifest_state),
        base::BindRepeating(&ManifestBrokerState::ScheduleModelsChangedCheck,
                            weak_ptr_factory_.GetWeakPtr()));
  } else {
    asset_manager_->UpdateManifestState(std::move(manifest_state));
  }
  NotifyObserversOfBrokerStateChange();
}

void ManifestBrokerState::FinishManifestInitialization() {
  manifest_initialization_complete_ = true;
  delegate_->SetDiskSpaceCheckPriority(
      ManifestMonitorDelegate::DiskSpaceCheckReason::kInitialization,
      /*user_visible=*/false);
  // Schedule the post-init flush before completing `broker_init_` so it runs
  // ahead of any queued `GetModels()` ThreadPool replies on this sequence.
  ScheduleModelsChangedCheck();
  broker_init_.Complete(GetPossibleOnDeviceCapabilities());
}

void ManifestBrokerState::OnSolutionFactoryInit(bool has_assets) {
  TRACE_EVENT("optimization_guide",
              "ManifestBrokerState::OnSolutionFactoryInit");
  if (!broker_init_.is_complete()) {
    base::UmaHistogramLongTimes100(
        base::StrCat(
            {"OptimizationGuide.OnDeviceModel.ManifestBrokerInitLatency.",
             has_assets ? "ActiveManifest" : "UninstallManifest"}),
        construction_timer_.Elapsed());
  }
  FinishManifestInitialization();

  if (manifest_monitor_.manifest().has_value()) {
    const auto& manifest = *manifest_monitor_.manifest();
    const auto& category_config = manifest.GetDeviceCategoryConfig();
    if (category_config.has_validations()) {
      manifest_validator_.MaybeExecuteValidationTask(
          category_config.validations());
    }
  }
  NotifyObserversOfBrokerStateChange();
}

on_device_model::Capabilities
ManifestBrokerState::GetPossibleOnDeviceCapabilities() const {
  // `ManifestMonitor` only notifies after perf class is available.
  CHECK(performance_classifier_.IsPerformanceClassAvailable());
  return performance_classifier_.GetPossibleOnDeviceCapabilities();
}

void ManifestBrokerState::FinishGetOnDeviceModelEligibility(
    mojom::OnDeviceFeature feature,
    const on_device_model::Capabilities& capabilities,
    base::OnceCallback<void(optimization_guide::OnDeviceModelEligibilityReason)>
        callback,
    const on_device_model::Capabilities& possible_capabilities) {
  // If this device will never support the requested capabilities, return not
  // available.
  OnDeviceModelEligibilityReason reason =
      !possible_capabilities.HasAll(capabilities)
          ? OnDeviceModelEligibilityReason::kModelAdaptationNotAvailable
          : GetOnDeviceModelEligibility(feature);
  RecordPostInitEligibility(
      ToUseCaseName(feature),
      ModelBrokerImpl::EligibilityRequestType::kCheckAvailability, reason);
  std::move(callback).Run(reason);
}

void ManifestBrokerState::RecordPostInitEligibility(
    const std::string& use_case,
    ModelBrokerImpl::EligibilityRequestType request_type,
    OnDeviceModelEligibilityReason reason) {
  // Skip recording while a replacement manifest reload is in flight so
  // transient reload states never consume a feature's one-shot slot.
  if (!manifest_initialization_complete_) {
    return;
  }
  std::optional<mojom::OnDeviceFeature> feature =
      asset_manager_ ? asset_manager_->ResolveFeatureForUseCase(use_case)
                     : GetFeatureForUseCase(use_case);
  if (!feature.has_value()) {
    return;
  }
  OnDeviceFeatureSet& recorded_features =
      request_type ==
              ModelBrokerImpl::EligibilityRequestType::kCheckAvailability
          ? recorded_availability_eligibility_features_
          : recorded_asset_request_eligibility_features_;
  if (recorded_features.Has(*feature)) {
    return;
  }
  recorded_features.Put(*feature);
  LogPostInitEligibilityReason(request_type, *feature, reason);
}

void ManifestBrokerState::OnServiceDisconnected(
    on_device_model::ServiceDisconnectReason reason) {
  TRACE_EVENT("optimization_guide",
              "ManifestBrokerState::OnServiceDisconnected", "reason", reason);
  switch (reason) {
    case on_device_model::ServiceDisconnectReason::kGpuBlocked:
    case on_device_model::ServiceDisconnectReason::kGpuBlockedCpuAdapter:
    case on_device_model::ServiceDisconnectReason::kGpuConfigError:
      access_controller_.OnGpuBlocked();
      if (asset_manager_) {
        asset_manager_->RefreshSolutions();
      }
      break;
    // Below errors will be tracked by the related model disconnects, so they
    // are not handled specifically here.
    case on_device_model::ServiceDisconnectReason::kFailedToLoadLibrary:
    case on_device_model::ServiceDisconnectReason::kUnspecified:
      break;
  }
}

void ManifestBrokerState::GetStateInfo(
    mojom::ModelBrokerDebug::GetStateInfoCallback callback) {
  auto result = mojom::BrokerStateInfo::New();
  result->is_asset_manager_initialized = asset_manager_ != nullptr;
  result->properties.push_back(
      mojom::BrokerPropertyInfo::New("Broker Type", "ManifestBrokerState"));
  base::Extend(result->properties,
               performance_classifier_.GetBrokerProperties());
  base::Extend(result->properties, manifest_monitor_.GetBrokerProperties());
  result->use_cases = model_broker_impl_.GetBrokerUseCaseInfo();

  result->model_crash_count = local_state_->GetInteger(
      model_execution::prefs::localstate::kOnDeviceModelCrashCount);
  result->max_model_crash_count = GetOnDeviceModelCrashCountBeforeDisable();

  std::vector<std::pair<mojom::BrokerModelInfoPtr, base::FilePath>>
      models_with_paths;
  if (asset_manager_) {
    result->assets = asset_manager_->GetBrokerAssets();
    models_with_paths = asset_manager_->GetBrokerModels();
  }

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
      base::BindOnce(
          [](mojom::BrokerStateInfoPtr result,
             std::vector<std::pair<mojom::BrokerModelInfoPtr, base::FilePath>>
                 models_with_paths) {
            for (auto& [model_info, path] : models_with_paths) {
              if (!path.empty()) {
                model_info->folder_size =
                    static_cast<uint64_t>(base::ComputeDirectorySize(path));
              }
              result->models.push_back(std::move(model_info));
            }
            return result;
          },
          std::move(result), std::move(models_with_paths)),
      std::move(callback));
}

void ManifestBrokerState::SetUseCaseRequested(const std::string& use_case,
                                              bool requested) {
  usage_tracker_.SetPriority(use_case,
                             requested ? UsageTracker::Priority::kUserBlocking
                                       : UsageTracker::Priority::kEvictable);
  if (!requested && asset_manager_) {
    asset_manager_->RecomputeAssetPriorities();
  }
}

void ManifestBrokerState::UninstallModels() {
  usage_tracker_.ClearAllUseCaseUsages();
  EnsureInitialization(base::BindOnce(
      [](base::WeakPtr<ManifestBrokerState> self,
         const on_device_model::Capabilities&) {
        if (self && self->asset_manager_) {
          self->asset_manager_->UninstallAllAssets();
        }
      },
      weak_ptr_factory_.GetWeakPtr()));
}

ManifestBrokerState::CapabilityList ManifestBrokerState::GetVisibleCapabilities(
    ModelSet model_set) const {
  if (!asset_manager_) {
    return {};
  }
  auto models = asset_manager_->GetCapabilities();
  std::erase_if(models, [&](const auto& entry) {
    if (entry.first.status !=
        OnDeviceModelControl::ModelStatus::kDownloadable) {
      return false;
    }
    return model_set == ModelSet::kInstalledOrInProgress ||
           !is_model_enabled_.Run(entry.first.base_model, entry.first.category);
  });
  return models;
}

void ManifestBrokerState::InstallCapability(OnDeviceBaseModel base_model) {
  EnsureInitialization(base::BindOnce(
      [](base::WeakPtr<ManifestBrokerState> self, OnDeviceBaseModel base_model,
         const on_device_model::Capabilities&) {
        if (self && self->asset_manager_ &&
            self->GetModelStatus(ModelSet::kAll, base_model).has_value()) {
          self->asset_manager_->InstallCapability(base_model);
        }
      },
      weak_ptr_factory_.GetWeakPtr(), base_model));
}

void ManifestBrokerState::UninstallCapability(OnDeviceBaseModel base_model) {
  EnsureInitialization(base::BindOnce(
      [](base::WeakPtr<ManifestBrokerState> self, OnDeviceBaseModel base_model,
         const on_device_model::Capabilities&) {
        if (self && self->asset_manager_ &&
            self->GetModelStatus(ModelSet::kInstalledOrInProgress, base_model)
                .has_value()) {
          self->asset_manager_->UninstallCapability(base_model);
        }
      },
      weak_ptr_factory_.GetWeakPtr(), base_model));
}

void ManifestBrokerState::GetModels(ModelSet model_set,
                                    ModelsCallback callback) {
  EnsureInitialization(base::BindOnce(
      [](base::WeakPtr<ManifestBrokerState> self, ModelSet model_set,
         ModelsCallback callback, const on_device_model::Capabilities&) {
        CapabilityList models_with_paths;
        if (self) {
          models_with_paths = self->GetVisibleCapabilities(model_set);
          self->GetModelsChangedNotifier(model_set)
              .ResetBaselineIfChangedWhilePaused(models_with_paths);
        }
        base::ThreadPool::PostTaskAndReplyWithResult(
            FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
            base::BindOnce(
                [](std::vector<std::pair<ModelInfo, base::FilePath>>
                       models_with_paths) {
                  std::vector<ModelInfo> result;
                  result.reserve(models_with_paths.size());
                  for (auto& [model_info, path] : models_with_paths) {
                    model_info.size_bytes =
                        path.empty() ? 0
                                     : static_cast<uint64_t>(
                                           base::ComputeDirectorySize(path));
                    result.push_back(std::move(model_info));
                  }
                  return result;
                },
                std::move(models_with_paths)),
            std::move(callback));
      },
      weak_ptr_factory_.GetWeakPtr(), model_set, std::move(callback)));
}

std::optional<OnDeviceModelControl::ModelStatus>
ManifestBrokerState::GetModelStatus(ModelSet model_set,
                                    OnDeviceBaseModel base_model) const {
  if (!broker_init_.is_complete()) {
    return std::nullopt;
  }
  for (const auto& [model_info, _] : GetVisibleCapabilities(model_set)) {
    if (model_info.base_model == base_model) {
      return model_info.status;
    }
  }
  return std::nullopt;
}

OnDeviceModelControl::ModelInstallState
ManifestBrokerState::GetModelInstallState(OnDeviceBaseModel base_model) const {
  return AssetLedger::GetModelInstallState(*local_state_, base_model);
}

void ManifestBrokerState::AddObserver(
    OnDeviceModelControl::Observer* observer) {
  model_observers_.AddObserver(observer);
}

void ManifestBrokerState::RemoveObserver(
    OnDeviceModelControl::Observer* observer) {
  model_observers_.RemoveObserver(observer);
}

ManifestBrokerState::ModelsChangedNotifier::ModelsChangedNotifier(
    const ManifestBrokerState& state,
    ModelSet model_set)
    : state_(state), model_set_(model_set) {
  callbacks_.set_removal_callback(base::BindRepeating(
      &ModelsChangedNotifier::OnCallbackRemoved, base::Unretained(this)));
}

ManifestBrokerState::ModelsChangedNotifier::~ModelsChangedNotifier() = default;

base::CallbackListSubscription
ManifestBrokerState::ModelsChangedNotifier::AddCallback(
    base::RepeatingClosure callback) {
  const bool was_empty = callbacks_.empty();
  auto subscription = callbacks_.Add(std::move(callback));
  if (was_empty && state_->CanNotifyModelsChanged()) {
    last_notified_capabilities_ = state_->GetVisibleCapabilities(model_set_);
  }
  return subscription;
}

void ManifestBrokerState::ModelsChangedNotifier::ScheduleCheck() {
  if (callbacks_.empty() || !state_->CanNotifyModelsChanged() ||
      check_pending_) {
    return;
  }
  check_pending_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ModelsChangedNotifier::Flush,
                                weak_ptr_factory_.GetWeakPtr()));
}

void ManifestBrokerState::ModelsChangedNotifier::
    ResetBaselineIfChangedWhilePaused(const CapabilityList& observed) {
  if (!callbacks_.empty() && !state_->CanNotifyModelsChanged() &&
      last_notified_capabilities_.has_value() &&
      observed != *last_notified_capabilities_) {
    last_notified_capabilities_.reset();
  }
}

void ManifestBrokerState::ModelsChangedNotifier::Flush() {
  check_pending_ = false;
  if (callbacks_.empty() || !state_->CanNotifyModelsChanged()) {
    return;
  }
  CapabilityList current = state_->GetVisibleCapabilities(model_set_);
  if (last_notified_capabilities_.has_value() &&
      current == *last_notified_capabilities_) {
    return;
  }
  last_notified_capabilities_ = std::move(current);
  callbacks_.Notify();
}

void ManifestBrokerState::ModelsChangedNotifier::OnCallbackRemoved() {
  if (callbacks_.empty()) {
    last_notified_capabilities_.reset();
  }
}

ManifestBrokerState::ModelsChangedNotifier&
ManifestBrokerState::GetModelsChangedNotifier(ModelSet model_set) {
  switch (model_set) {
    case ModelSet::kInstalledOrInProgress:
      return installed_models_changed_notifier_;
    case ModelSet::kAll:
      return all_models_changed_notifier_;
  }
}

base::CallbackListSubscription ManifestBrokerState::AddModelsChangedCallback(
    ModelSet model_set,
    base::RepeatingClosure callback) {
  return GetModelsChangedNotifier(model_set).AddCallback(std::move(callback));
}

bool ManifestBrokerState::CanNotifyModelsChanged() const {
  return manifest_initialization_complete_ &&
         (!asset_manager_ ||
          !asset_manager_->HasPendingCapabilityRegistrations());
}

void ManifestBrokerState::ScheduleModelsChangedCheck() {
  installed_models_changed_notifier_.ScheduleCheck();
  all_models_changed_notifier_.ScheduleCheck();
}

void ManifestBrokerState::ResetModelCrashCount() {
  local_state_->SetInteger(
      model_execution::prefs::localstate::kOnDeviceModelCrashCount, 0);
}

void ManifestBrokerState::AddObserver(
    mojo::PendingRemote<mojom::ModelBrokerDebugObserver> observer) {
  debug_observers_.Add(std::move(observer));
}

void ManifestBrokerState::NotifyObserversOfBrokerStateChange() {
  for (auto& observer : debug_observers_) {
    observer->OnBrokerStateChanged();
  }
}

}  // namespace optimization_guide
