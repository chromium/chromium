// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MODEL_BROKER_CLIENT_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MODEL_BROKER_CLIENT_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/unique_ptr_adapters.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "components/optimization_guide/core/model_execution/multimodal_message.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_execution.h"
#include "components/optimization_guide/core/model_execution/on_device_model_feature_adapter.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/optimization_guide/proto/model_quality_metadata.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/on_device_model/public/mojom/download_observer.mojom.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace optimization_guide {

// Encapsulates a connection to a single `mojom::ModelSolution` along with its
// parsed feature adapter and metadata. Owned by `ModelSubscriberImpl`, which
// moves replaced clients into a draining set until all active session leases
// are released or the underlying solution disconnects.
class ModelClient final {
 public:
  // Keeps a draining `ModelClient` alive inside `ModelSubscriberImpl` while
  // sessions using it are active. Leases become empty if the `ModelClient` is
  // destroyed on `Unavailable()`, pipe disconnect, or subscriber teardown.
  class Lease {
   public:
    Lease();
    ~Lease();
    Lease(const Lease&) = delete;
    Lease& operator=(const Lease&) = delete;
    Lease(Lease&& other) noexcept;
    Lease& operator=(Lease&& other);

    ModelClient* client() { return client_.get(); }
    const ModelClient* client() const { return client_.get(); }
    Lease Clone() const;

   private:
    friend class ModelClient;
    explicit Lease(base::WeakPtr<ModelClient> client);

    base::WeakPtr<ModelClient> client_;
  };

  ModelClient(mojo::PendingRemote<mojom::ModelSolution> remote,
              mojom::ModelSolutionConfigPtr config,
              on_device_model::Capabilities device_capabilities,
              base::OnceClosure on_disconnect = base::DoNothing());
  ~ModelClient();

  ModelClient(const ModelClient&) = delete;
  ModelClient& operator=(const ModelClient&) = delete;

  // Construct a session for this capability.
  std::unique_ptr<OnDeviceSession> CreateSession(
      const SessionConfigParams& config_params,
      base::WeakPtr<OptimizationGuideLogger> logger);

  Lease AcquireLease();
  bool HasLeases() const { return lease_count_ > 0; }
  // Transitions this client to draining mode, replacing `on_disconnect` with
  // `on_drained` to run when all active leases are released or the remote pipe
  // disconnects. Requires `HasLeases()`.
  void Drain(base::OnceClosure on_drained);

  base::WeakPtr<ModelClient> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  mojom::ModelSolution& solution() { return *remote_; }

  const OnDeviceModelFeatureAdapter& feature_adapter() const {
    return *feature_adapter_;
  }

  // The intersection of model capabilities and device capabilities.
  const on_device_model::Capabilities& capabilities() const {
    return capabilities_;
  }

  const TokenLimits& token_limits() const {
    return feature_adapter_->GetTokenLimits();
  }

  const std::optional<SamplingParamsConfig> GetSamplingParamsConfig() const {
    return feature_adapter_->GetSamplingParamsConfig();
  }

  const std::optional<const optimization_guide::proto::Any> GetFeatureMetadata()
      const {
    return feature_adapter_->GetFeatureMetadata();
  }

  OnDeviceBaseModel base_model() const { return base_model_; }

  // Whether `solution()` supports `CreateDecisionSession()`.
  bool supports_decision_sessions() const {
    return supports_decision_sessions_;
  }

 private:
  class OnDeviceOptionsClient;

  void OnDisconnect();
  void AddLease();
  void ReleaseLease();

  mojo::Remote<mojom::ModelSolution> remote_;
  scoped_refptr<const OnDeviceModelFeatureAdapter> feature_adapter_;
  proto::OnDeviceModelVersions model_versions_;
  OnDeviceBaseModel base_model_ = OnDeviceBaseModel::kUnknown;
  on_device_model::Capabilities capabilities_;
  bool supports_decision_sessions_;
  mojom::OnDeviceFeature feature_;
  size_t lease_count_ = 0;
  bool draining_ = false;
  base::OnceClosure on_disconnect_;
  base::WeakPtrFactory<ModelClient> weak_ptr_factory_{this};
};

class ModelSubscriberImpl : public mojom::ModelSubscriber {
 public:
  ModelSubscriberImpl();
  ~ModelSubscriberImpl() override;

  using CreateSessionResult = std::unique_ptr<OnDeviceSession>;
  using CreateSessionCallback = base::OnceCallback<void(CreateSessionResult)>;
  using ClientCallback = base::OnceCallback<void(base::WeakPtr<ModelClient>)>;
  using CanCreateSessionCallback = base::OnceCallback<void(
      std::optional<mojom::ModelUnavailableReason>,
      std::optional<mojom::ModelNotSupportedDetailedReason>)>;

  // Get info about whether the model is / will be available. Null when a
  // solution is available or availability has not been reported yet.
  const mojom::ModelUnavailableInfo* unavailable_info() const {
    return unavailable_info_.get();
  }
  std::optional<mojom::ModelUnavailableReason> unavailable_reason() const {
    return unavailable_info_ ? std::optional(unavailable_info_->reason)
                             : std::nullopt;
  }

  ModelClient* client() { return client_.get(); }

  // Creates and returns a session via callback as soon as a model is available.
  // Calls the callback with nullptr if the state become NotSupported.
  void CreateSession(const SessionConfigParams& config_params,
                     CreateSessionCallback callback,
                     base::WeakPtr<OptimizationGuideLogger> logger);

  // Wait for the client to be available and call the callback with a reference.
  // Calls the callback with nullptr if the state becomes `kNotSupported`, or
  // `kTransientError` when `fail_on_transient_error` is true.
  void WaitForClient(ClientCallback callback,
                     bool fail_on_transient_error = true);

  // Returns the client via `callback` once initial availability is known, or
  // nullptr if the model is currently unavailable for any reason (without
  // waiting for asset downloads or usage).
  void GetClientIfAvailable(ClientCallback callback);

  // Check whether a session can be created with the given capabilities, and
  // return the reason if not.
  void CanCreateSession(const on_device_model::Capabilities& capabilities,
                        CanCreateSessionCallback callback);

 protected:
  // mojom::ModelSubscriber
  void Unavailable(mojom::ModelUnavailableInfoPtr info) override;
  void Available(mojom::ModelSolutionConfigPtr config,
                 mojo::PendingRemote<mojom::ModelSolution> remote) override;
  void CapabilitiesUpdated(
      const on_device_model::Capabilities& capabilities) override;

  // Collect ready client callbacks to run once `this` is no longer needed on
  // the stack.
  [[nodiscard]] std::vector<base::OnceClosure> FlushModelClientCallbacks();

  // Collect ready `CanCreateSession()` callbacks to run once `this` is no
  // longer needed on the stack.
  [[nodiscard]] std::vector<base::OnceClosure> FlushCanCreateSessionCallbacks();

  // Collect all ready callbacks from both queues.
  [[nodiscard]] std::vector<base::OnceClosure> FlushAllCallbacks();

  enum class WaitPolicy {
    kWaitThroughTransientError,
    kFailOnTransientError,
    kFailOnAnyUnavailable,
  };

  void OnClientDisconnected();
  void OnDrainingClientDone(base::WeakPtr<ModelClient> client);

  std::vector<std::pair<ClientCallback, WaitPolicy>> callbacks_;
  mojom::ModelUnavailableInfoPtr unavailable_info_;
  std::vector<
      std::pair<on_device_model::Capabilities, CanCreateSessionCallback>>
      can_create_session_callbacks_;
  std::optional<on_device_model::Capabilities> capabilities_;
  std::unique_ptr<ModelClient> client_;
  base::flat_set<std::unique_ptr<ModelClient>, base::UniquePtrComparator>
      draining_clients_;
};

class ModelSubscriber final : public ModelSubscriberImpl {
 public:
  explicit ModelSubscriber(
      mojo::PendingReceiver<mojom::ModelSubscriber> pending);
  ~ModelSubscriber() override;

 private:
  void OnDisconnect();
  mojo::Receiver<mojom::ModelSubscriber> receiver_;
};

class ModelBrokerClient final {
 public:
  explicit ModelBrokerClient(mojo::PendingRemote<mojom::ModelBroker> remote,
                             base::WeakPtr<OptimizationGuideLogger> logger);
  ~ModelBrokerClient();

  using CreateSessionResult = ModelSubscriber::CreateSessionResult;
  using CreateSessionCallback = ModelSubscriber::CreateSessionCallback;
  using CheckAvailabilityCallback =
      base::OnceCallback<void(mojom::ModelUnavailableInfoPtr)>;

  // Get or create the subscriber for the given key.
  ModelSubscriber& GetSubscriber(const std::string& use_case);
  ModelSubscriber& GetSubscriber(mojom::OnDeviceFeature feature);

  // Request that the model assets for this feature be made available at
  // `priority`. Defaults to `kUserBlocking` for immediate foreground download.
  void RequestAssetsFor(const std::string& use_case,
                        mojom::AssetRequestPriority priority =
                            mojom::AssetRequestPriority::kUserBlocking);
  void RequestAssetsFor(mojom::OnDeviceFeature feature,
                        mojom::AssetRequestPriority priority =
                            mojom::AssetRequestPriority::kUserBlocking);

  // Whether the subscriber for this key already exists.
  bool HasSubscriber(const std::string& use_case);
  bool HasSubscriber(mojom::OnDeviceFeature feature);

  // Checks whether a session can be created with the given capabilities without
  // triggering asset downloads.
  void CheckAvailability(const std::string& use_case,
                         const on_device_model::Capabilities& capabilities,
                         CheckAvailabilityCallback callback);
  void CheckAvailability(mojom::OnDeviceFeature feature,
                         const on_device_model::Capabilities& capabilities,
                         CheckAvailabilityCallback callback);

  // Async session creation.
  void CreateSession(const std::string& use_case,
                     const SessionConfigParams& config_params,
                     CreateSessionCallback callback);
  void CreateSession(mojom::OnDeviceFeature feature,
                     const SessionConfigParams& config_params,
                     CreateSessionCallback callback);

  using GetConfigCallback =
      base::OnceCallback<void(std::optional<mojo_base::ProtoWrapper>)>;
  void GetConfig(mojom::OnDeviceFeature feature, GetConfigCallback callback);

  // Add DownloadProgressObserver.
  void AddModelDownloadProgressObserver(
      const std::string& use_case,
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer);

  // The logger for this client. Callers outside of //components should use
  // this rather than OptimizationGuideLogger::GetInstance(): in component
  // builds each shared library links its own copy of the singleton, and only
  // the one owned by the browser layer is observed by the internals page.
  base::WeakPtr<OptimizationGuideLogger> logger() const { return logger_; }

 private:
  void OnDisconnect();
  void OnCheckAvailabilityReply(
      uint64_t request_id,
      mojom::ModelUnavailableInfoPtr unavailable_info);

  base::WeakPtr<OptimizationGuideLogger> logger_;

  absl::flat_hash_map<std::string, std::unique_ptr<ModelSubscriber>>
      subscribers_;
  uint64_t next_availability_request_id_ = 0;
  base::flat_map<uint64_t, CheckAvailabilityCallback>
      pending_availability_callbacks_;
  mojo::Remote<mojom::ModelBroker> remote_;
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MODEL_BROKER_CLIENT_H_
