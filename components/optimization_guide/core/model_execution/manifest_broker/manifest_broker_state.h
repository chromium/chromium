// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_BROKER_STATE_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_BROKER_STATE_H_

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/timer/elapsed_timer.h"
#include "components/component_updater/component_updater_service.h"
#include "components/optimization_guide/core/model_execution/broker_init.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/asset_ledger.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/disk_space_status.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_monitor.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_validation.h"
#include "components/optimization_guide/core/model_execution/model_broker_impl.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/core/model_execution/on_device_model_access_controller.h"
#include "components/optimization_guide/core/model_execution/on_device_model_download_progress_manager.h"
#include "components/optimization_guide/core/model_execution/performance_class.h"
#include "components/optimization_guide/core/model_execution/usage_tracker.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "mojo/public/cpp/bindings/remote_set.h"

class PrefService;

namespace optimization_guide {

// This holds the state for the manifest based on-device model broker.
class ManifestBrokerState final : public OnDeviceCapability,
                                  public OnDeviceModelControl,
                                  mojom::ModelBrokerDebug {
 public:
  // Callback returning whether a `kDownloadable` model from the manifest is
  // enabled for user-facing `OnDeviceModelControl` surfaces (e.g. client-side
  // feature flags). Only gates `kDownloadable` visibility in `GetModels()`,
  // `GetModelStatus()`, and `AddModelsChangedCallback()`, as well as
  // `InstallCapability()`; does not hide or block uninstall of
  // installed/in-progress models, and does not gate background downloads or
  // execution.
  using IsModelEnabledCallback =
      base::RepeatingCallback<bool(OnDeviceBaseModel, OnDeviceModelCategory)>;

  ManifestBrokerState(
      PrefService& local_state,
      std::unique_ptr<ManifestAssetManagerDelegate> delegate,
      on_device_model::ServiceClient::LaunchFn launch_fn,
      component_updater::ComponentUpdateService* component_update_service,
      IsModelEnabledCallback is_model_enabled);
  ~ManifestBrokerState() override;

  // OnDeviceCapability
  void BindModelBroker(
      mojo::PendingReceiver<mojom::ModelBroker> receiver) override;
  void BindModelBrokerDebug(
      base::PassKey<on_device_internals::PageHandler> key,
      mojo::PendingReceiver<mojom::ModelBrokerDebug> receiver) override;
  OnDeviceModelControl* GetModelControl() override;
  std::unique_ptr<OnDeviceSession> StartSession(
      mojom::OnDeviceFeature feature,
      const SessionConfigParams& config_params,
      base::WeakPtr<OptimizationGuideLogger> logger) override;
  OnDeviceModelEligibilityReason GetOnDeviceModelEligibility(
      mojom::OnDeviceFeature feature) override;
  void GetOnDeviceModelEligibilityAsync(
      mojom::OnDeviceFeature feature,
      const on_device_model::Capabilities& capabilities,
      base::OnceCallback<void(OnDeviceModelEligibilityReason)> callback)
      override;

  // OnDeviceModelControl
  void InstallCapability(OnDeviceBaseModel base_model) override;
  void UninstallCapability(OnDeviceBaseModel base_model) override;
  void GetModels(ModelSet model_set, ModelsCallback callback) override;
  std::optional<ModelStatus> GetModelStatus(
      ModelSet model_set,
      OnDeviceBaseModel base_model) const override;
  ModelInstallState GetModelInstallState(
      OnDeviceBaseModel base_model) const override;
  void AddObserver(OnDeviceModelControl::Observer* observer) override;
  void RemoveObserver(OnDeviceModelControl::Observer* observer) override;
  base::CallbackListSubscription AddModelsChangedCallback(
      ModelSet model_set,
      base::RepeatingClosure callback) override;

  // mojom::ModelBrokerDebug, OnDeviceModelControl
  void UninstallModels() override;

  // mojom::ModelBrokerDebug
  void GetStateInfo(
      mojom::ModelBrokerDebug::GetStateInfoCallback callback) override;
  void SetUseCaseRequested(const std::string& use_case,
                           bool requested) override;
  void ResetModelCrashCount() override;
  void AddObserver(
      mojo::PendingRemote<mojom::ModelBrokerDebugObserver> observer) override;
  void AddAssetDownloadObserver(
      const std::string& asset_name,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer)
      override;

  PerformanceClassifier& performance_classifier() {
    return performance_classifier_;
  }

 private:
  // Promotes initialization priority for disk checks, performance class, and
  // manifest loading.
  void PromoteInitialization();
  // Ensure any delayed initialization tasks are complete, then call `callback`.
  void EnsureInitialization(BrokerInit::TaskCallback callback);
  // Escalates initialization on behalf of an active consumer.
  void EnsureConsumerInitialization(BrokerInit::TaskCallback callback);
  // Called when `disk_space_status_` refreshes free disk space.
  void OnDiskSpaceEvaluated();
  // Called by ManifestMonitor when the manifest changes or is unavailable.
  void OnManifestUpdated(std::optional<Manifest> manifest);
  // Clears initialization disk-check priority and resolves queued init tasks.
  void FinishManifestInitialization();
  // Called whenever a PerManifestState's solution factory finishes loading its
  // initial asset states and solution configs.
  void OnSolutionFactoryInit(bool has_assets);

  on_device_model::Capabilities GetPossibleOnDeviceCapabilities() const;

  void FinishGetOnDeviceModelEligibility(
      mojom::OnDeviceFeature feature,
      const on_device_model::Capabilities& capabilities,
      base::OnceCallback<
          void(optimization_guide::OnDeviceModelEligibilityReason)> callback,
      const on_device_model::Capabilities& possible_capabilities);

  // Records the first post-init eligibility reason per request type and feature
  // for this broker lifetime, skipping transient replacement manifest reloads.
  void RecordPostInitEligibility(
      const std::string& use_case,
      ModelBrokerImpl::EligibilityRequestType request_type,
      OnDeviceModelEligibilityReason reason);

  // Handle unexpected service disconnects.
  void OnServiceDisconnected(on_device_model::ServiceDisconnectReason reason);

  void AddDownloadProgressObserver(
      const std::string& use_case,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer);

  using CapabilityList =
      std::vector<std::pair<OnDeviceModelControl::ModelInfo, base::FilePath>>;

  // Coalesces and deduplicates `AddModelsChangedCallback()` notifications for a
  // single `ModelSet`, keeping a cached snapshot only while at least one
  // subscriber for that set is active.
  class ModelsChangedNotifier {
   public:
    ModelsChangedNotifier(const ManifestBrokerState& state, ModelSet model_set);
    ~ModelsChangedNotifier();
    ModelsChangedNotifier(const ModelsChangedNotifier&) = delete;
    ModelsChangedNotifier& operator=(const ModelsChangedNotifier&) = delete;

    base::CallbackListSubscription AddCallback(base::RepeatingClosure callback);
    void ScheduleCheck();
    // Clears the cached baseline if subscribers exist, notifications are
    // paused, and `observed` differs from the cached snapshot, so callbacks
    // fire once settled to heal the caller.
    void ResetBaselineIfChangedWhilePaused(const CapabilityList& observed);

   private:
    void Flush();
    void OnCallbackRemoved();

    const raw_ref<const ManifestBrokerState> state_;
    const ModelSet model_set_;
    base::RepeatingClosureList callbacks_;
    std::optional<CapabilityList> last_notified_capabilities_;
    bool check_pending_ = false;
    base::WeakPtrFactory<ModelsChangedNotifier> weak_ptr_factory_{this};
  };

  // Returns `asset_manager_` capabilities in `model_set`, omitting
  // `kDownloadable` models under `ModelSet::kInstalledOrInProgress` (without
  // calling `is_model_enabled_`) or when disabled by `is_model_enabled_`.
  CapabilityList GetVisibleCapabilities(ModelSet model_set) const;

  ModelsChangedNotifier& GetModelsChangedNotifier(ModelSet model_set);
  bool CanNotifyModelsChanged() const;
  void ScheduleModelsChangedCheck();

  // Notify `debug_observers_` of changes to the broker's internal state.
  void NotifyObserversOfBrokerStateChange();

  const base::ElapsedTimer construction_timer_;
  raw_ref<PrefService> local_state_;
  std::unique_ptr<ManifestAssetManagerDelegate> delegate_;
  DiskSpaceStatus disk_space_status_{
      *delegate_,
      base::BindRepeating(&ManifestBrokerState::OnDiskSpaceEvaluated,
                          base::Unretained(this))};
  on_device_model::ServiceClient service_client_;
  base::CallbackListSubscription service_disconnect_subscription_;
  const raw_ptr<component_updater::ComponentUpdateService>
      component_update_service_;
  IsModelEnabledCallback is_model_enabled_;
  UsageTracker usage_tracker_;
  OnDeviceModelAccessController access_controller_{*local_state_};
  // Must outlive `model_broker_impl_` so Mojo receivers are closed before
  // queued `BrokerInit` tasks holding response callbacks are destroyed.
  BrokerInit broker_init_;
  ModelBrokerImpl model_broker_impl_;
  PerformanceClassifier performance_classifier_;
  // Unlike `broker_init_`, this resets for each replacement manifest.
  bool manifest_initialization_complete_ = false;
  OnDeviceFeatureSet recorded_availability_eligibility_features_;
  OnDeviceFeatureSet recorded_asset_request_eligibility_features_;
  ManifestMonitor manifest_monitor_;
  ManifestValidator manifest_validator_;
  base::ObserverList<OnDeviceModelControl::Observer> model_observers_;
  ModelsChangedNotifier installed_models_changed_notifier_{
      *this, ModelSet::kInstalledOrInProgress};
  ModelsChangedNotifier all_models_changed_notifier_{*this, ModelSet::kAll};
  AssetLedger ledger_{*local_state_};
  std::unique_ptr<ManifestAssetManager> asset_manager_;
  mojo::ReceiverSet<ModelBrokerDebug> receivers_;
  mojo::RemoteSet<mojom::ModelBrokerDebugObserver> debug_observers_;
  base::WeakPtrFactory<ManifestBrokerState> weak_ptr_factory_{this};
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_BROKER_STATE_H_
