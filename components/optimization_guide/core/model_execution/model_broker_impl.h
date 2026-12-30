// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MODEL_BROKER_IMPL_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MODEL_BROKER_IMPL_H_

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "base/types/id_type.h"
#include "components/optimization_guide/core/model_execution/broker_init.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "components/optimization_guide/public/mojom/model_broker_debug.mojom-forward.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "services/on_device_model/public/cpp/capabilities.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"

namespace optimization_guide {

class UsageTracker;

// A ModelBroker implementation that serves solutions fed to it.
class ModelBrokerImpl final : public mojom::ModelBroker {
 public:
  // A function that calls `BrokerInit::TaskCallback` once some init has been
  // completed. Any task queue backing this callback must outlive
  // `ModelBrokerImpl` so Mojo receivers are closed before queued response
  // callbacks are dropped.
  using EnsureInitCallback =
      base::RepeatingCallback<void(BrokerInit::TaskCallback)>;

  // A function that refreshes cached availability state (e.g. disk space) if
  // stale and runs the closure once updated.
  using RefreshCallback = base::RepeatingCallback<void(base::OnceClosure)>;

  // Outcome of a post-init `ModelBroker::GetConfig()` lookup.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(ModelBrokerGetConfigResult)
  enum class GetConfigResult {
    kAvailable = 0,
    kMissingInManifest = 1,
    kManifestUnavailable = 2,
    kDeviceNotCapable = 3,
    kInsufficientDisk = 4,
    kDisallowedByPolicy = 5,
    kDisallowedByUser = 6,
    kMaxValue = kDisallowedByUser,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:OptimizationGuideModelBrokerGetConfigResult)

  // Broker-wide reason why no feature configs are available for the current
  // manifest.
  enum class ConfigUnavailableReason {
    kManifestUnavailable,
    kDeviceNotCapable,
    kInsufficientDisk,
    kDisallowedByPolicy,
    kDisallowedByUser,
  };

  using FeatureConfigMap = base::flat_map<mojom::OnDeviceFeature, proto::Any>;
  using FeatureConfigs =
      base::expected<FeatureConfigMap, ConfigUnavailableReason>;

  enum class EligibilityRequestType {
    kCheckAvailability,
    kRequestAssets,
  };

  // Notifies the broker owner of the post-init eligibility reason evaluated
  // for a `CheckAvailability()` or `RequestAssetsFor()` request.
  using EligibilityCallback =
      base::RepeatingCallback<void(const std::string& use_case,
                                   EligibilityRequestType request_type,
                                   OnDeviceModelEligibilityReason reason)>;

  // A set of (references to) compatible, versioned dependencies that implement
  // an OnDeviceFeature.
  // e.g. "You can summarize with this model by building the prompt this way."
  class Solution : public mojom::ModelSolution {
   public:
    using Id = base::IdTypeU64<Solution>;

    // Constructs a solution with the default null ID (0); providers treat
    // repeated updates with null IDs as redundant while `IsValid()` remains
    // true.
    Solution();
    explicit Solution(Id id);
    ~Solution() override;

    // Identifies the underlying solution so redundant updates with the same
    // identity do not replace an already-valid current solution.
    Id id() const { return id_; }

    // Whether all of the dependencies are still available.
    virtual bool IsValid() const = 0;

    // Creates a config describing this solution;
    virtual mojom::ModelSolutionConfigPtr MakeConfig() const = 0;
    // Returns the model capabilities supported by this solution.
    virtual on_device_model::Capabilities GetCapabilities() const = 0;

   private:
    Id id_;
  };

  using MaybeSolution =
      base::expected<std::unique_ptr<Solution>, OnDeviceModelEligibilityReason>;

  // Keeps subscribers updated with the current solution.
  class SolutionProvider final {
   public:
    explicit SolutionProvider(const std::string& use_case);
    ~SolutionProvider();

    void AddSubscriber(mojo::PendingRemote<mojom::ModelSubscriber> pending,
                       const on_device_model::Capabilities& capabilities);

    void Update(MaybeSolution solution);

    OnDeviceModelEligibilityReason eligibility() const {
      return current_.error_or(OnDeviceModelEligibilityReason::kSuccess);
    }
    bool HasValidSolution() const {
      return current_.has_value() && (*current_)->solution->IsValid();
    }
    OnDeviceModelEligibilityReason EvaluateAvailability(
        const on_device_model::Capabilities& required_capabilities) const;
    // The local subscriber is a special subscriber that gets updated
    // synchronously.
    ModelSubscriberImpl& local_subscriber() { return local_subscriber_; }

   private:
    struct SolutionEntry {
      SolutionEntry(std::unique_ptr<Solution> solution,
                    base::RepeatingClosure on_disconnect);
      ~SolutionEntry();

      // `receivers` binds raw pointers to `solution`, so declare `solution`
      // first to ensure `receivers` is destroyed first.
      std::unique_ptr<Solution> solution;
      mojo::ReceiverSet<mojom::ModelSolution> receivers;
    };

    bool IsRedundant(const MaybeSolution& solution) const;
    void PruneDrainingSolutions();
    void UpdateSubscribers();
    void UpdateSubscriber(mojom::ModelSubscriber& client);
    void UpdatePossibleCapabilities(
        mojom::ModelSubscriber& subscriber,
        const on_device_model::Capabilities& capabilities);

    std::string use_case_;
    mojo::RemoteSet<mojom::ModelSubscriber> subscribers_;
    ModelSubscriberImpl local_subscriber_;
    base::expected<std::unique_ptr<SolutionEntry>,
                   OnDeviceModelEligibilityReason>
        current_ = base::unexpected(OnDeviceModelEligibilityReason::kUnknown);
    std::vector<std::unique_ptr<SolutionEntry>> draining_solutions_;
    base::WeakPtrFactory<SolutionProvider> weak_ptr_factory_{this};
  };

  ModelBrokerImpl(
      UsageTracker& usage_tracker,
      EnsureInitCallback ensure_init_callback,
      AddDownloadProgressObserverCallback
          add_download_progress_observer_callback,
      RefreshCallback refresh_callback = RefreshCallback(),
      EligibilityCallback eligibility_callback = EligibilityCallback());
  ~ModelBrokerImpl() override;

  void BindBroker(mojo::PendingReceiver<mojom::ModelBroker> receiver);

  // Get (or construct) the solution provider for the feature.
  SolutionProvider& GetSolutionProvider(const std::string& use_case);
  SolutionProvider& GetSolutionProvider(mojom::OnDeviceFeature feature);

  // Generates a unique solution ID for this broker.
  Solution::Id GenerateSolutionId();

  // Sets the feature configs for the current manifest, or the broker-wide
  // reason why configs are unavailable.
  void SetFeatureConfigs(FeatureConfigs feature_configs);

  std::vector<mojom::BrokerUseCaseInfoPtr> GetBrokerUseCaseInfo() const;

 private:
  // mojom::ModelBroker:
  void Subscribe(
      mojom::ModelSubscriptionOptionsPtr options,
      mojo::PendingRemote<mojom::ModelSubscriber> subscriber) override;
  void GetConfig(mojom::OnDeviceFeature feature,
                 GetConfigCallback callback) override;
  void CheckAvailability(const std::string& use_case,
                         const on_device_model::Capabilities& capabilities,
                         CheckAvailabilityCallback callback) override;
  void RequestAssetsFor(const std::string& use_case,
                        mojom::AssetRequestPriority priority) override;

  void AddModelDownloadProgressObserver(
      const std::string& use_case,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer)
      override;

  // Finishes `AddModelDownloadProgressObserver` after initialization is
  // finished.
  void AddModelDownloadProgressObserverInternal(
      const std::string& use_case,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer,
      mojo::ReportBadMessageCallback bad_message_callback,
      const on_device_model::Capabilities& capabilities);
  // Finishes `Subscribe` after initialization is finished.
  void SubscribeInternal(mojom::ModelSubscriptionOptionsPtr options,
                         mojo::PendingRemote<mojom::ModelSubscriber> subscriber,
                         mojo::ReportBadMessageCallback bad_message_callback,
                         const on_device_model::Capabilities& capabilities);
  void FinishSubscribe(const std::string& use_case,
                       mojo::PendingRemote<mojom::ModelSubscriber> subscriber,
                       const on_device_model::Capabilities& capabilities);
  // Finishes `RequestAssetsFor` after initialization is finished.
  void RequestAssetsForInternal(
      const std::string& use_case,
      mojom::AssetRequestPriority priority,
      mojo::ReportBadMessageCallback bad_message_callback,
      const on_device_model::Capabilities& capabilities);
  // Evaluates post-init eligibility for `RequestAssetsFor()` after raising
  // priority (and completing any stale refresh) and notifies
  // `eligibility_callback_`.
  void FinishRequestAssetsForEligibility(
      const std::string& use_case,
      const on_device_model::Capabilities& capabilities);

  // Finishes `GetConfig` after initialization is finished.
  void GetConfigInternal(mojom::OnDeviceFeature feature,
                         GetConfigCallback callback,
                         const on_device_model::Capabilities& capabilities);
  // Finishes `CheckAvailability` after initialization is finished.
  void CheckAvailabilityInternal(
      const std::string& use_case,
      const on_device_model::Capabilities& required_capabilities,
      CheckAvailabilityCallback callback,
      mojo::ReportBadMessageCallback bad_message_callback,
      const on_device_model::Capabilities& possible_capabilities);
  void OnCheckAvailabilityRefreshed(
      uint64_t request_id,
      const std::string& use_case,
      const on_device_model::Capabilities& required_capabilities,
      const on_device_model::Capabilities& possible_capabilities);
  void FinishCheckAvailability(
      const std::string& use_case,
      const on_device_model::Capabilities& required_capabilities,
      CheckAvailabilityCallback callback,
      const on_device_model::Capabilities& possible_capabilities);
  OnDeviceModelEligibilityReason EvaluateAvailability(
      const std::string& use_case,
      const on_device_model::Capabilities& required_capabilities,
      const on_device_model::Capabilities& possible_capabilities) const;

  raw_ref<UsageTracker> usage_tracker_;
  EnsureInitCallback ensure_init_callback_;
  AddDownloadProgressObserverCallback add_download_progress_observer_callback_;
  RefreshCallback refresh_callback_;
  EligibilityCallback eligibility_callback_;
  FeatureConfigs feature_configs_;
  OnDeviceFeatureSet recorded_get_config_features_;
  std::map<std::string, SolutionProvider> solution_providers_;
  Solution::Id::Generator solution_id_generator_;
  uint64_t next_availability_request_id_ = 0;
  base::flat_map<uint64_t, CheckAvailabilityCallback>
      pending_availability_callbacks_;
  // Must be destroyed before `pending_availability_callbacks_` so Mojo
  // receivers close before any pending reply callbacks are dropped.
  mojo::ReceiverSet<mojom::ModelBroker> receivers_;
  base::WeakPtrFactory<ModelBrokerImpl> weak_ptr_factory_{this};
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MODEL_BROKER_IMPL_H_
