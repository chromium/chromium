// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_ANDROID_MODEL_BROKER_ANDROID_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_ANDROID_MODEL_BROKER_ANDROID_H_

#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/feature_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/token.h"
#include "base/types/expected.h"
#include "components/optimization_guide/core/model_execution/android/android_manifest.h"
#include "components/optimization_guide/core/model_execution/broker_init.h"
#include "components/optimization_guide/core/model_execution/model_broker_impl.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/usage_tracker.h"
#include "components/optimization_guide/proto/android_solution_config.pb.h"
#include "components/optimization_guide/proto/model_execution.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "services/on_device_model/on_device_model_mojom_impl.h"
#include "services/on_device_model/public/mojom/download_observer.mojom.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"

namespace on_device_model {
struct AICoreModelSpec;
class OnDeviceModelMojomImpl;
}  // namespace on_device_model

namespace base {
class FilePath;
class SequencedTaskRunner;
}  // namespace base

namespace optimization_guide {

namespace features {
BASE_DECLARE_FEATURE(kAICorePrompt);
BASE_DECLARE_FEATURE(kAICoreTest);
BASE_DECLARE_FEATURE(kAndroidModelConfigComponentLoading);
}  // namespace features

class ModelBrokerAndroid;
class ManifestProvider;

// A implementation of OnDeviceCapability for Android.
class ModelBrokerAndroid final : public OnDeviceCapability,
                                 mojom::ModelBrokerDebug {
 public:
  class SolutionFactory;

  // Subscribes to the provider when on-device execution and component config
  // loading are enabled. `manifest_provider` must not be null.
  ModelBrokerAndroid(PrefService& local_state,
                     std::unique_ptr<ManifestProvider> manifest_provider);
  ~ModelBrokerAndroid() override;

  // OnDeviceCapability:
  void BindModelBroker(
      mojo::PendingReceiver<mojom::ModelBroker> receiver) override;
  void BindModelBrokerDebug(
      base::PassKey<on_device_internals::PageHandler> key,
      mojo::PendingReceiver<mojom::ModelBrokerDebug> receiver) override;

  // mojom::ModelBrokerDebug
  void GetStateInfo(
      mojom::ModelBrokerDebug::GetStateInfoCallback callback) override;
  void SetUseCaseRequested(const std::string& use_case,
                           bool requested) override;
  void UninstallModels() override;
  void ResetModelCrashCount() override;
  void AddObserver(
      mojo::PendingRemote<mojom::ModelBrokerDebugObserver>) override;
  void AddAssetDownloadObserver(
      const std::string& asset_name,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer)
      override;

  // Handles a manifest load result. On success, activates the loaded snapshot
  // and updates solution providers. On failure, preserves the current manifest.
  // Sessions backed by a replaced snapshot cannot start new executions, but
  // in-flight executions can finish.
  void OnManifestLoaded(
      base::expected<AndroidManifest, AndroidManifest::LoadResult> manifest);

  // Returns whether `manifest_id` matches the active manifest's snapshot ID.
  // Used by solutions to detect replacement.
  bool IsManifestActive(const base::Token& manifest_id) const;

  // Returns whether `spec` matches the active model spec for `aicore_feature`.
  // Used by solutions to detect model changes.
  bool IsModelSpecActive(proto::ModelExecutionFeature aicore_feature,
                         const ::on_device_model::AICoreModelSpec& spec) const;

  mojo::Remote<on_device_model::mojom::OnDeviceModel>& GetOrCreateModelRemote(
      proto::ModelExecutionFeature feature);

  // Runs `callback` after earlier manifest loads have been processed.
  void FlushManifestLoadsForTesting(base::OnceClosure callback);

 private:
  struct ModelService {
    ModelService();
    ~ModelService();
    ModelService(ModelService&&);
    ModelService& operator=(ModelService&&);

    std::unique_ptr<on_device_model::OnDeviceModelMojomImpl> impl;
    mojo::Remote<on_device_model::mojom::OnDeviceModel> remote;
  };

  // Initialize SolutionFactory, if not already initialized.
  void EnsureSolutionFactory(BrokerInit::TaskCallback done_callback);

  // Called when CheckModelStatus completes. Fires all pending init callbacks.
  void OnStatusCheckComplete();

  void OnModelDisconnected(
      proto::ModelExecutionFeature feature,
      base::WeakPtr<on_device_model::mojom::OnDeviceModel> model);

  void AddModelDownloadProgressObserver(
      const std::string& use_case,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer);

  void OnDownloadProgressUpdated(int64_t downloaded_bytes, int64_t total_bytes);

  void OnManifestReady(base::FilePath directory);
  void OnComponentManifestLoaded(
      base::expected<proto::AndroidSolutionConfig, AndroidManifest::LoadResult>
          config);

  const raw_ref<PrefService> local_state_;

  // Tracks which assets have been used recently.
  UsageTracker usage_tracker_;

  // Must outlive `impl_` so Mojo receivers are closed before queued
  // `BrokerInit` tasks holding response callbacks are destroyed.
  BrokerInit broker_init_;

  // Tracks and updates the broker subscribers.
  ModelBrokerImpl impl_;

  // Stores the solution configs for Android model execution. Initialized lazily
  // from built-ins unless component configs arrive first; replaced on component
  // updates.
  std::optional<AndroidManifest> manifest_;

  // Supplies notifications when component config directories become available.
  std::unique_ptr<ManifestProvider> manifest_provider_;
  base::CallbackListSubscription manifest_ready_subscription_;
  // Loads component configs in notification order.
  scoped_refptr<base::SequencedTaskRunner> manifest_task_runner_;

  // The factory for building solutions.
  // Creating this object may be expensive, so it is lazy-initialized.
  // Must be destroyed before usage_tracker.
  std::unique_ptr<SolutionFactory> solution_factory_;

  // The on-device model services, keyed by feature.
  absl::flat_hash_map<proto::ModelExecutionFeature, ModelService>
      model_services_;

  mojo::ReceiverSet<ModelBrokerDebug> receivers_;

  // Observers for download progress updates.
  mojo::RemoteSet<on_device_model::mojom::DownloadObserver> download_observers_;

  // Whether a fresh download is actively reporting progress. Set to true when
  // the first OnDownloadProgressUpdated call is received, indicating that a
  // real download is in progress with progress callbacks. Used to decide
  // whether to send an initial zero-progress event to late-joining observers.
  bool has_active_download_progress_ = false;

  // Whether the model was already downloaded. Used to send 0% and 100% progress
  // to observers added after the model became available.
  bool model_already_downloaded_ = false;

  base::WeakPtrFactory<ModelBrokerAndroid> weak_ptr_factory_{this};
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_ANDROID_MODEL_BROKER_ANDROID_H_
