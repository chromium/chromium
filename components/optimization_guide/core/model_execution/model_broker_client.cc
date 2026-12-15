// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/model_broker_client.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/extend.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/to_string.h"
#include "base/trace_event/trace_event.h"
#include "base/types/pass_key.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_context.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/core/model_execution/session_impl.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/proto/on_device_model_execution_config.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/pending_remote.h"

namespace optimization_guide {

namespace {

// TODO(crbug.com/582309438): Pass `OnDeviceBaseModel` directly on
// `mojom::ModelSolutionConfig` from `ManifestSolutionFactory` instead of
// string-matching `base_model_name` via `ConvertComponentKeyToEnum()`, keeping
// `model_versions`'s `base_model_name` unchanged for MQLS telemetry.
OnDeviceBaseModel GetBaseModelFromVersions(
    const proto::OnDeviceModelVersions& versions) {
  return ConvertComponentKeyToEnum(versions.on_device_model_service_version()
                                       .on_device_base_model_metadata()
                                       .base_model_name());
}

std::unique_ptr<OnDeviceSession> CreateSessionWithParams(
    const SessionConfigParams& config_params,
    base::WeakPtr<OptimizationGuideLogger> logger,
    base::WeakPtr<ModelClient> client) {
  if (!client) {
    return nullptr;
  }
  return client->CreateSession(config_params, logger);
}

void RunAll(std::vector<base::OnceClosure> closures) {
  for (auto& closure : closures) {
    std::move(closure).Run();
  }
}

}  // namespace

class ModelClient::OnDeviceOptionsClient final
    : public OnDeviceOptions::Client {
 public:
  explicit OnDeviceOptionsClient(Lease lease) : lease_(std::move(lease)) {}
  ~OnDeviceOptionsClient() override;

  std::unique_ptr<Client> Clone() const override {
    return std::make_unique<OnDeviceOptionsClient>(lease_.Clone());
  }

  bool ShouldUse() override { return lease_.client() != nullptr; }

  void StartSession(
      mojo::PendingReceiver<on_device_model::mojom::Session> pending,
      on_device_model::mojom::SessionParamsPtr params) override {
    lease_.client()->solution().CreateSession(std::move(pending),
                                              std::move(params));
  }

  void OnResponseCompleted() override {
    // An execution can finish after `ModelClient` is destroyed by
    // `Unavailable()` or pipe disconnect. Only report completion if the client
    // is still alive.
    if (ModelClient* client = lease_.client()) {
      client->solution().ReportHealthyCompletion();
    }
  }

 private:
  Lease lease_;
};

ModelClient::OnDeviceOptionsClient::~OnDeviceOptionsClient() = default;

ModelClient::Lease::Lease() = default;

ModelClient::Lease::Lease(base::WeakPtr<ModelClient> client)
    : client_(std::move(client)) {
  if (client_) {
    client_->AddLease();
  }
}

ModelClient::Lease::~Lease() {
  if (client_) {
    client_->ReleaseLease();
  }
}

ModelClient::Lease::Lease(Lease&& other) noexcept
    : client_(std::move(other.client_)) {}

ModelClient::Lease& ModelClient::Lease::operator=(Lease&& other) {
  if (this == &other) {
    return *this;
  }
  base::WeakPtr<ModelClient> next_client = std::move(other.client_);
  if (client_) {
    client_->ReleaseLease();
  }
  client_ = std::move(next_client);
  return *this;
}

ModelClient::Lease ModelClient::Lease::Clone() const {
  return Lease(client_);
}

ModelClient::ModelClient(mojo::PendingRemote<mojom::ModelSolution> remote,
                         mojom::ModelSolutionConfigPtr config,
                         on_device_model::Capabilities device_capabilities,
                         base::OnceClosure on_disconnect)
    : remote_(std::move(remote)),
      feature_adapter_(base::MakeRefCounted<OnDeviceModelFeatureAdapter>(
          *config->feature_config
               .As<proto::OnDeviceModelExecutionFeatureConfig>())),
      model_versions_(
          *config->model_versions.As<proto::OnDeviceModelVersions>()),
      base_model_(GetBaseModelFromVersions(model_versions_)),
      capabilities_(config->model_capabilities),
      supports_decision_sessions_(config->supports_decision_sessions),
      feature_(ToOnDeviceFeature(feature_adapter_->config().feature())
                   .value_or(mojom::OnDeviceFeature::kTest)),
      on_disconnect_(std::move(on_disconnect)) {
  // `remote_` is destroyed in `~ModelClient()`, canceling any pending
  // disconnect notification before `this` is freed.
  remote_.set_disconnect_handler(base::BindOnce(
      &ModelClient::OnDisconnect, weak_ptr_factory_.GetWeakPtr()));
  // Tool use is assumed supported since it is gated by RuntimeEnabledFeatures
  // in Blink. TODO(crbug.com/422803232): Expose actual model tool use
  // capability from model metadata instead of assuming support.
  capabilities_.RetainAll(device_capabilities);
  capabilities_.Put(on_device_model::CapabilityFlags::kToolUse);
}
ModelClient::~ModelClient() = default;

ModelClient::Lease ModelClient::AcquireLease() {
  return Lease(weak_ptr_factory_.GetWeakPtr());
}

void ModelClient::Drain(base::OnceClosure on_drained) {
  CHECK(HasLeases());
  CHECK(!draining_);
  draining_ = true;
  on_disconnect_ = std::move(on_drained);
}

void ModelClient::OnDisconnect() {
  TRACE_EVENT("optimization_guide", "ModelClient::OnDisconnect");
  CHECK(on_disconnect_);
  std::move(on_disconnect_).Run();
}

void ModelClient::AddLease() {
  ++lease_count_;
}

void ModelClient::ReleaseLease() {
  CHECK_GT(lease_count_, 0u);
  if (--lease_count_ == 0 && draining_) {
    CHECK(on_disconnect_);
    std::move(on_disconnect_).Run();
  }
}

std::unique_ptr<OnDeviceSession> ModelClient::CreateSession(
    const SessionConfigParams& config_params,
    base::WeakPtr<OptimizationGuideLogger> logger) {
  TRACE_EVENT("optimization_guide", "ModelClient::CreateSession");
  OnDeviceOptions opts;
  opts.model_client =
      std::make_unique<ModelClient::OnDeviceOptionsClient>(AcquireLease());
  opts.model_versions = model_versions_;
  opts.base_model = base_model_;
  opts.adapter = feature_adapter_;
  opts.token_limits = feature_adapter_->GetTokenLimits();
  opts.logger = logger;
  opts.session_params = config_params;
  if (!opts.session_params.sampling_params) {
    opts.session_params.sampling_params =
        feature_adapter_->GetDefaultSamplingParams();
  }
  return std::make_unique<SessionImpl>(feature_, std::move(opts));
}

ModelSubscriberImpl::ModelSubscriberImpl() = default;
ModelSubscriberImpl::~ModelSubscriberImpl() {
  TRACE_EVENT("optimization_guide", "ModelSubscriberImpl::~ModelSubscriberImpl",
              perfetto::TerminatingFlow::FromPointer(this));
}

void ModelSubscriberImpl::CreateSession(
    const SessionConfigParams& config_params,
    CreateSessionCallback callback,
    base::WeakPtr<OptimizationGuideLogger> logger) {
  WaitForClient(base::BindOnce(&CreateSessionWithParams, config_params, logger)
                    .Then(std::move(callback)));
}

void ModelSubscriberImpl::WaitForClient(ClientCallback callback,
                                        bool fail_on_transient_error) {
  TRACE_EVENT("optimization_guide", "ModelSubscriberImpl::WaitForClient",
              perfetto::Flow::FromPointer(this));
  callbacks_.emplace_back(std::move(callback),
                          fail_on_transient_error
                              ? WaitPolicy::kFailOnTransientError
                              : WaitPolicy::kWaitThroughTransientError);
  RunAll(FlushModelClientCallbacks());
}

void ModelSubscriberImpl::GetClientIfAvailable(ClientCallback callback) {
  TRACE_EVENT("optimization_guide", "ModelSubscriberImpl::GetClientIfAvailable",
              perfetto::Flow::FromPointer(this));
  callbacks_.emplace_back(std::move(callback),
                          WaitPolicy::kFailOnAnyUnavailable);
  RunAll(FlushModelClientCallbacks());
}

void ModelSubscriberImpl::CanCreateSession(
    const on_device_model::Capabilities& capabilities,
    CanCreateSessionCallback callback) {
  TRACE_EVENT("optimization_guide", "ModelSubscriberImpl::CanCreateSession",
              perfetto::Flow::FromPointer(this));
  if (!features::IsOnDeviceExecutionEnabled()) {
    std::move(callback).Run(
        mojom::ModelUnavailableReason::kNotSupported,
        mojom::ModelNotSupportedDetailedReason::kFeatureNotEnabled);
    return;
  }

  can_create_session_callbacks_.emplace_back(capabilities, std::move(callback));
  RunAll(FlushCanCreateSessionCallbacks());
}

void ModelSubscriberImpl::Unavailable(mojom::ModelUnavailableInfoPtr info) {
  CHECK(info);
  TRACE_EVENT("optimization_guide", "ModelSubscriberImpl::Unavailable",
              perfetto::Flow::FromPointer(this), "reason", info->reason);
  unavailable_info_ = std::move(info);
  client_.reset();
  draining_clients_.clear();
  RunAll(FlushAllCallbacks());
}

void ModelSubscriberImpl::Available(
    mojom::ModelSolutionConfigPtr config,
    mojo::PendingRemote<mojom::ModelSolution> remote) {
  TRACE_EVENT("optimization_guide", "ModelSubscriberImpl::Available",
              perfetto::Flow::FromPointer(this));
  unavailable_info_.reset();
  if (client_) {
    if (client_->HasLeases()) {
      client_->Drain(base::BindOnce(&ModelSubscriberImpl::OnDrainingClientDone,
                                    base::Unretained(this),
                                    client_->GetWeakPtr()));
      draining_clients_.insert(std::move(client_));
    } else {
      client_.reset();
    }
  }
  client_ = std::make_unique<ModelClient>(
      std::move(remote), std::move(config),
      capabilities_.value_or(on_device_model::Capabilities()),
      base::BindOnce(&ModelSubscriberImpl::OnClientDisconnected,
                     base::Unretained(this)));
  RunAll(FlushAllCallbacks());
}

void ModelSubscriberImpl::OnClientDisconnected() {
  TRACE_EVENT("optimization_guide", "ModelSubscriberImpl::OnClientDisconnected",
              perfetto::Flow::FromPointer(this));
  client_.reset();
}

void ModelSubscriberImpl::OnDrainingClientDone(
    base::WeakPtr<ModelClient> client) {
  TRACE_EVENT("optimization_guide", "ModelSubscriberImpl::OnDrainingClientDone",
              perfetto::Flow::FromPointer(this));
  size_t erased = draining_clients_.erase(client.get());
  CHECK_EQ(erased, 1u);
}

void ModelSubscriberImpl::CapabilitiesUpdated(
    const on_device_model::Capabilities& capabilities) {
  TRACE_EVENT("optimization_guide", "ModelSubscriberImpl::CapabilitiesUpdated",
              perfetto::Flow::FromPointer(this));
  capabilities_ = capabilities;
  RunAll(FlushCanCreateSessionCallbacks());
}

std::vector<base::OnceClosure>
ModelSubscriberImpl::FlushModelClientCallbacks() {
  std::vector<base::OnceClosure> closures;
  if (client_) {
    base::WeakPtr<ModelClient> client = client_->GetWeakPtr();
    for (auto& [callback, _] : std::exchange(callbacks_, {})) {
      closures.push_back(base::BindOnce(std::move(callback), client));
    }
  } else if (unavailable_info_) {
    const mojom::ModelUnavailableReason reason = unavailable_info_->reason;
    std::erase_if(callbacks_, [&](auto& entry) {
      auto& [callback, policy] = entry;
      bool should_fail = false;
      switch (policy) {
        case WaitPolicy::kWaitThroughTransientError:
          should_fail = reason == mojom::ModelUnavailableReason::kNotSupported;
          break;
        case WaitPolicy::kFailOnTransientError:
          should_fail =
              reason == mojom::ModelUnavailableReason::kNotSupported ||
              reason == mojom::ModelUnavailableReason::kTransientError;
          break;
        case WaitPolicy::kFailOnAnyUnavailable:
          should_fail = true;
          break;
      }
      if (!should_fail) {
        return false;
      }
      closures.push_back(base::BindOnce(std::move(callback), nullptr));
      return true;
    });
  }
  return closures;
}

std::vector<base::OnceClosure>
ModelSubscriberImpl::FlushCanCreateSessionCallbacks() {
  std::vector<base::OnceClosure> closures;
  // Wait until `CapabilitiesUpdated()` has reported device capabilities and
  // either `Available()` or `Unavailable()` has reported the solution state.
  const bool is_solution_state_known =
      client_ != nullptr || static_cast<bool>(unavailable_info_);
  if (!capabilities_.has_value() || !is_solution_state_known) {
    return closures;
  }

  for (auto& [capability, callback] :
       std::exchange(can_create_session_callbacks_, {})) {
    std::optional<mojom::ModelUnavailableReason> unavailable_reason =
        unavailable_info_ ? std::optional(unavailable_info_->reason)
                          : std::nullopt;
    std::optional<mojom::ModelNotSupportedDetailedReason> detailed_reason =
        (unavailable_reason == mojom::ModelUnavailableReason::kNotSupported ||
         unavailable_reason == mojom::ModelUnavailableReason::kTransientError)
            ? unavailable_info_->detailed_reason
            : std::nullopt;

    if ((client_ && !client_->capabilities().HasAll(capability)) ||
        !capabilities_.value().HasAll(capability)) {
      unavailable_reason = mojom::ModelUnavailableReason::kNotSupported;
      detailed_reason =
          mojom::ModelNotSupportedDetailedReason::kModelAdaptationNotAvailable;
    }

    closures.push_back(base::BindOnce(std::move(callback), unavailable_reason,
                                      detailed_reason));
  }
  return closures;
}

std::vector<base::OnceClosure> ModelSubscriberImpl::FlushAllCallbacks() {
  std::vector<base::OnceClosure> closures = FlushModelClientCallbacks();
  base::Extend(closures, FlushCanCreateSessionCallbacks());
  return closures;
}

ModelSubscriber::ModelSubscriber(
    mojo::PendingReceiver<mojom::ModelSubscriber> pending)
    : receiver_(this, std::move(pending)) {
  receiver_.set_disconnect_handler(
      base::BindOnce(&ModelSubscriber::OnDisconnect, base::Unretained(this)));
}
ModelSubscriber::~ModelSubscriber() = default;

void ModelSubscriber::OnDisconnect() {
  TRACE_EVENT("optimization_guide", "ModelSubscriber::OnDisconnect");
  // Disconnects only occur if `BindModelBroker()` rejected the initial
  // connection (e.g. on-device execution is disabled or stubbed out) or if
  // `ModelBrokerImpl` is destroyed during browser shutdown.
  capabilities_.emplace();
  Unavailable(mojom::ModelUnavailableInfo::New(
      mojom::ModelUnavailableReason::kNotSupported,
      /*detailed_reason=*/std::nullopt));
}

ModelBrokerClient::ModelBrokerClient(
    mojo::PendingRemote<mojom::ModelBroker> remote,
    base::WeakPtr<OptimizationGuideLogger> logger)
    : logger_(logger), remote_(std::move(remote)) {
  // Disconnects occur if `BindModelBroker()` rejected the initial connection
  // (e.g. on-device execution is disabled or stubbed out) or if
  // `ModelBrokerImpl` is destroyed during browser shutdown.
  remote_.set_disconnect_handler(
      base::BindOnce(&ModelBrokerClient::OnDisconnect, base::Unretained(this)));
}
ModelBrokerClient::~ModelBrokerClient() = default;

void ModelBrokerClient::OnDisconnect() {
  TRACE_EVENT("optimization_guide", "ModelBrokerClient::OnDisconnect");
  for (auto& [_, callback] :
       std::exchange(pending_availability_callbacks_, {})) {
    std::move(callback).Run(mojom::ModelUnavailableInfo::New(
        mojom::ModelUnavailableReason::kNotSupported,
        /*detailed_reason=*/std::nullopt));
  }
}

void ModelBrokerClient::OnCheckAvailabilityReply(
    uint64_t request_id,
    mojom::ModelUnavailableInfoPtr unavailable_info) {
  auto it = pending_availability_callbacks_.find(request_id);
  CHECK(it != pending_availability_callbacks_.end());
  CheckAvailabilityCallback callback = std::move(it->second);
  pending_availability_callbacks_.erase(it);
  std::move(callback).Run(std::move(unavailable_info));
}

ModelSubscriber& ModelBrokerClient::GetSubscriber(const std::string& use_case) {
  std::unique_ptr<ModelSubscriber>& ptr = subscribers_[use_case];
  if (!ptr) {
    TRACE_EVENT("optimization_guide", "ModelBrokerClient::CreateSubscriber",
                "use_case", use_case);
    mojo::PendingRemote<mojom::ModelSubscriber> pending;
    ptr = std::make_unique<ModelSubscriber>(
        pending.InitWithNewPipeAndPassReceiver());
    remote_->Subscribe(mojom::ModelSubscriptionOptions::New(use_case),
                       std::move(pending));
  }
  return *ptr;
}

ModelSubscriber& ModelBrokerClient::GetSubscriber(
    mojom::OnDeviceFeature feature) {
  return GetSubscriber(ToUseCaseName(feature));
}

void ModelBrokerClient::RequestAssetsFor(const std::string& use_case,
                                         mojom::AssetRequestPriority priority) {
  remote_->RequestAssetsFor(use_case, priority);
}

void ModelBrokerClient::RequestAssetsFor(mojom::OnDeviceFeature feature,
                                         mojom::AssetRequestPriority priority) {
  TRACE_EVENT("optimization_guide", "ModelBrokerClient::RequestAssetsFor");
  RequestAssetsFor(ToUseCaseName(feature), priority);
}

bool ModelBrokerClient::HasSubscriber(const std::string& use_case) {
  return subscribers_.contains(use_case);
}

bool ModelBrokerClient::HasSubscriber(mojom::OnDeviceFeature feature) {
  return HasSubscriber(ToUseCaseName(feature));
}

void ModelBrokerClient::CheckAvailability(
    const std::string& use_case,
    const on_device_model::Capabilities& capabilities,
    CheckAvailabilityCallback callback) {
  TRACE_EVENT("optimization_guide", "ModelBrokerClient::CheckAvailability",
              "use_case", use_case);
  if (!features::IsOnDeviceExecutionEnabled()) {
    std::move(callback).Run(mojom::ModelUnavailableInfo::New(
        mojom::ModelUnavailableReason::kNotSupported,
        mojom::ModelNotSupportedDetailedReason::kFeatureNotEnabled));
    return;
  }
  if (!remote_.is_connected()) {
    std::move(callback).Run(mojom::ModelUnavailableInfo::New(
        mojom::ModelUnavailableReason::kNotSupported,
        /*detailed_reason=*/std::nullopt));
    return;
  }
  uint64_t request_id = next_availability_request_id_++;
  pending_availability_callbacks_.emplace(request_id, std::move(callback));
  remote_->CheckAvailability(
      use_case, capabilities,
      base::BindOnce(&ModelBrokerClient::OnCheckAvailabilityReply,
                     base::Unretained(this), request_id));
}

void ModelBrokerClient::CheckAvailability(
    mojom::OnDeviceFeature feature,
    const on_device_model::Capabilities& capabilities,
    CheckAvailabilityCallback callback) {
  CheckAvailability(ToUseCaseName(feature), capabilities, std::move(callback));
}

void ModelBrokerClient::CreateSession(const std::string& use_case,
                                      const SessionConfigParams& config_params,
                                      CreateSessionCallback callback) {
  RequestAssetsFor(use_case);
  GetSubscriber(use_case).CreateSession(std::move(config_params),
                                        std::move(callback), logger_);
}

void ModelBrokerClient::CreateSession(mojom::OnDeviceFeature feature,
                                      const SessionConfigParams& config_params,
                                      CreateSessionCallback callback) {
  CreateSession(ToUseCaseName(feature), std::move(config_params),
                std::move(callback));
}

void ModelBrokerClient::GetConfig(mojom::OnDeviceFeature feature,
                                  GetConfigCallback callback) {
  remote_->GetConfig(feature, mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                                  std::move(callback), std::nullopt));
}

void ModelBrokerClient::AddModelDownloadProgressObserver(
    const std::string& use_case,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer) {
  remote_->AddModelDownloadProgressObserver(use_case, std::move(observer));
}
}  // namespace optimization_guide
