// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/model_broker_impl.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/trace_event/trace_event.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/core/model_execution/usage_tracker.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "components/optimization_guide/public/mojom/model_broker_debug.mojom.h"
#include "mojo/public/cpp/bindings/message.h"

namespace optimization_guide {

namespace {

UsageTracker::Priority ToUsagePriority(mojom::AssetRequestPriority priority) {
  switch (priority) {
    case mojom::AssetRequestPriority::kBestEffort:
      return UsageTracker::Priority::kBestEffort;
    case mojom::AssetRequestPriority::kUserBlocking:
      return UsageTracker::Priority::kUserBlocking;
  }
}

ModelBrokerImpl::GetConfigResult ToGetConfigResult(
    ModelBrokerImpl::ConfigUnavailableReason reason) {
  switch (reason) {
    case ModelBrokerImpl::ConfigUnavailableReason::kManifestUnavailable:
      return ModelBrokerImpl::GetConfigResult::kManifestUnavailable;
    case ModelBrokerImpl::ConfigUnavailableReason::kDeviceNotCapable:
      return ModelBrokerImpl::GetConfigResult::kDeviceNotCapable;
    case ModelBrokerImpl::ConfigUnavailableReason::kInsufficientDisk:
      return ModelBrokerImpl::GetConfigResult::kInsufficientDisk;
    case ModelBrokerImpl::ConfigUnavailableReason::kDisallowedByPolicy:
      return ModelBrokerImpl::GetConfigResult::kDisallowedByPolicy;
    case ModelBrokerImpl::ConfigUnavailableReason::kDisallowedByUser:
      return ModelBrokerImpl::GetConfigResult::kDisallowedByUser;
  }
}

}  // namespace

ModelBrokerImpl::ModelBrokerImpl(
    UsageTracker& usage_tracker,
    EnsureInitCallback ensure_init_callback,
    AddDownloadProgressObserverCallback add_download_progress_observer_callback,
    RefreshCallback refresh_callback,
    EligibilityCallback eligibility_callback)
    : usage_tracker_(usage_tracker),
      ensure_init_callback_(std::move(ensure_init_callback)),
      add_download_progress_observer_callback_(
          std::move(add_download_progress_observer_callback)),
      refresh_callback_(std::move(refresh_callback)),
      eligibility_callback_(std::move(eligibility_callback)) {}

ModelBrokerImpl::~ModelBrokerImpl() {
  TRACE_EVENT("optimization_guide", "ModelBrokerImpl::BindBroker",
              perfetto::TerminatingFlow::FromPointer(this));
}

void ModelBrokerImpl::BindBroker(
    mojo::PendingReceiver<mojom::ModelBroker> receiver) {
  TRACE_EVENT("optimization_guide", "ModelBrokerImpl::BindBroker",
              perfetto::Flow::FromPointer(this));
  receivers_.Add(this, std::move(receiver));
}

void ModelBrokerImpl::Subscribe(
    mojom::ModelSubscriptionOptionsPtr options,
    mojo::PendingRemote<mojom::ModelSubscriber> subscriber) {
  TRACE_EVENT("optimization_guide", "ModelBrokerImpl::Subscribe",
              perfetto::Flow::FromPointer(this));
  ensure_init_callback_.Run(
      base::BindOnce(&ModelBrokerImpl::SubscribeInternal,
                     weak_ptr_factory_.GetWeakPtr(), std::move(options),
                     std::move(subscriber), mojo::GetBadMessageCallback()));
}

void ModelBrokerImpl::SubscribeInternal(
    mojom::ModelSubscriptionOptionsPtr options,
    mojo::PendingRemote<mojom::ModelSubscriber> subscriber,
    mojo::ReportBadMessageCallback bad_message_callback,
    const on_device_model::Capabilities& capabilities) {
  TRACE_EVENT("optimization_guide", "ModelBrokerImpl::SubscribeInternal",
              perfetto::Flow::FromPointer(this));
  const std::string& use_case = options->use_case;
  if (!solution_providers_.contains(use_case) &&
      !GetFeatureForUseCase(use_case)) {
    std::move(bad_message_callback).Run("Unsupported use case");
    return;
  }
  auto& provider = GetSolutionProvider(use_case);
  if (!refresh_callback_ || provider.HasValidSolution()) {
    provider.AddSubscriber(std::move(subscriber), capabilities);
    return;
  }
  refresh_callback_.Run(base::BindOnce(&ModelBrokerImpl::FinishSubscribe,
                                       weak_ptr_factory_.GetWeakPtr(), use_case,
                                       std::move(subscriber), capabilities));
}

void ModelBrokerImpl::FinishSubscribe(
    const std::string& use_case,
    mojo::PendingRemote<mojom::ModelSubscriber> subscriber,
    const on_device_model::Capabilities& capabilities) {
  GetSolutionProvider(use_case).AddSubscriber(std::move(subscriber),
                                              capabilities);
}

void ModelBrokerImpl::GetConfig(mojom::OnDeviceFeature feature,
                                GetConfigCallback callback) {
  TRACE_EVENT("optimization_guide", "ModelBrokerImpl::GetConfig");
  ensure_init_callback_.Run(base::BindOnce(&ModelBrokerImpl::GetConfigInternal,
                                           weak_ptr_factory_.GetWeakPtr(),
                                           feature, std::move(callback)));
}

void ModelBrokerImpl::GetConfigInternal(
    mojom::OnDeviceFeature feature,
    GetConfigCallback callback,
    const on_device_model::Capabilities& capabilities) {
  TRACE_EVENT("optimization_guide", "ModelBrokerImpl::GetConfigInternal");
  std::optional<mojo_base::ProtoWrapper> wrapper;
  GetConfigResult result;
  if (!feature_configs_.has_value()) {
    result = ToGetConfigResult(feature_configs_.error());
  } else if (auto it = feature_configs_->find(feature);
             it != feature_configs_->end()) {
    result = GetConfigResult::kAvailable;
    wrapper.emplace(it->second);
  } else {
    result = GetConfigResult::kMissingInManifest;
  }
  if (!recorded_get_config_features_.Has(feature)) {
    recorded_get_config_features_.Put(feature);
    base::UmaHistogramEnumeration(
        base::StrCat({"OptimizationGuide.ModelExecution."
                      "ModelBrokerGetConfigResult.",
                      GetVariantName(feature)}),
        result);
  }
  std::move(callback).Run(std::move(wrapper));
}

void ModelBrokerImpl::CheckAvailability(
    const std::string& use_case,
    const on_device_model::Capabilities& capabilities,
    CheckAvailabilityCallback callback) {
  TRACE_EVENT("optimization_guide", "ModelBrokerImpl::CheckAvailability",
              perfetto::Flow::FromPointer(this));
  ensure_init_callback_.Run(
      base::BindOnce(&ModelBrokerImpl::CheckAvailabilityInternal,
                     weak_ptr_factory_.GetWeakPtr(), use_case, capabilities,
                     std::move(callback), receivers_.GetBadMessageCallback()));
}

void ModelBrokerImpl::CheckAvailabilityInternal(
    const std::string& use_case,
    const on_device_model::Capabilities& required_capabilities,
    CheckAvailabilityCallback callback,
    mojo::ReportBadMessageCallback bad_message_callback,
    const on_device_model::Capabilities& possible_capabilities) {
  TRACE_EVENT("optimization_guide",
              "ModelBrokerImpl::CheckAvailabilityInternal",
              perfetto::Flow::FromPointer(this));
  if (!solution_providers_.contains(use_case) &&
      !GetFeatureForUseCase(use_case)) {
    std::move(bad_message_callback).Run("Unsupported use case");
    return;
  }
  auto it = solution_providers_.find(use_case);
  const bool has_valid_solution =
      it != solution_providers_.end() && it->second.HasValidSolution();
  if (!refresh_callback_ || has_valid_solution) {
    FinishCheckAvailability(use_case, required_capabilities,
                            std::move(callback), possible_capabilities);
    return;
  }
  uint64_t request_id = next_availability_request_id_++;
  pending_availability_callbacks_.emplace(request_id, std::move(callback));
  refresh_callback_.Run(
      base::BindOnce(&ModelBrokerImpl::OnCheckAvailabilityRefreshed,
                     weak_ptr_factory_.GetWeakPtr(), request_id, use_case,
                     required_capabilities, possible_capabilities));
}

void ModelBrokerImpl::OnCheckAvailabilityRefreshed(
    uint64_t request_id,
    const std::string& use_case,
    const on_device_model::Capabilities& required_capabilities,
    const on_device_model::Capabilities& possible_capabilities) {
  auto it = pending_availability_callbacks_.find(request_id);
  CHECK(it != pending_availability_callbacks_.end());
  CheckAvailabilityCallback callback = std::move(it->second);
  pending_availability_callbacks_.erase(it);
  FinishCheckAvailability(use_case, required_capabilities, std::move(callback),
                          possible_capabilities);
}

void ModelBrokerImpl::FinishCheckAvailability(
    const std::string& use_case,
    const on_device_model::Capabilities& required_capabilities,
    CheckAvailabilityCallback callback,
    const on_device_model::Capabilities& possible_capabilities) {
  OnDeviceModelEligibilityReason reason = EvaluateAvailability(
      use_case, required_capabilities, possible_capabilities);
  if (eligibility_callback_) {
    eligibility_callback_.Run(
        use_case, EligibilityRequestType::kCheckAvailability, reason);
  }
  std::optional<mojom::ModelUnavailableReason> unavailable_reason =
      AvailabilityFromEligibilityReason(reason);
  if (!unavailable_reason.has_value()) {
    std::move(callback).Run(nullptr);
    return;
  }
  std::move(callback).Run(mojom::ModelUnavailableInfo::New(
      *unavailable_reason,
      NotSupportedDetailedReasonFromEligibilityReason(reason)));
}

OnDeviceModelEligibilityReason ModelBrokerImpl::EvaluateAvailability(
    const std::string& use_case,
    const on_device_model::Capabilities& required_capabilities,
    const on_device_model::Capabilities& possible_capabilities) const {
  // Tool use is assumed supported since it is gated by RuntimeEnabledFeatures
  // in Blink, matching `ModelClient`. TODO(crbug.com/422803232): Expose actual
  // model tool use capability from model metadata instead of assuming support.
  on_device_model::Capabilities checked_capabilities = required_capabilities;
  checked_capabilities.Remove(on_device_model::CapabilityFlags::kToolUse);

  if (!possible_capabilities.HasAll(checked_capabilities)) {
    return OnDeviceModelEligibilityReason::kModelAdaptationNotAvailable;
  }
  auto it = solution_providers_.find(use_case);
  if (it == solution_providers_.end()) {
    return OnDeviceModelEligibilityReason::kUnknown;
  }
  return it->second.EvaluateAvailability(checked_capabilities);
}

void ModelBrokerImpl::RequestAssetsFor(const std::string& use_case,
                                       mojom::AssetRequestPriority priority) {
  TRACE_EVENT("optimization_guide", "ModelBrokerImpl::RequestAssetsFor",
              perfetto::Flow::FromPointer(this));
  ensure_init_callback_.Run(
      base::BindOnce(&ModelBrokerImpl::RequestAssetsForInternal,
                     weak_ptr_factory_.GetWeakPtr(), use_case, priority,
                     mojo::GetBadMessageCallback()));
}

void ModelBrokerImpl::RequestAssetsForInternal(
    const std::string& use_case,
    mojom::AssetRequestPriority priority,
    mojo::ReportBadMessageCallback bad_message_callback,
    const on_device_model::Capabilities& capabilities) {
  TRACE_EVENT("optimization_guide", "ModelBrokerImpl::RequestAssetsForInternal",
              perfetto::Flow::FromPointer(this));
  if (!solution_providers_.contains(use_case) &&
      !GetFeatureForUseCase(use_case)) {
    std::move(bad_message_callback).Run("Unsupported use case");
    return;
  }
  usage_tracker_->RaisePriority(use_case, ToUsagePriority(priority));
  if (!eligibility_callback_) {
    if (refresh_callback_) {
      refresh_callback_.Run(base::DoNothing());
    }
    return;
  }
  if (!refresh_callback_) {
    FinishRequestAssetsForEligibility(use_case, capabilities);
    return;
  }
  refresh_callback_.Run(
      base::BindOnce(&ModelBrokerImpl::FinishRequestAssetsForEligibility,
                     weak_ptr_factory_.GetWeakPtr(), use_case, capabilities));
}

void ModelBrokerImpl::FinishRequestAssetsForEligibility(
    const std::string& use_case,
    const on_device_model::Capabilities& capabilities) {
  OnDeviceModelEligibilityReason reason = EvaluateAvailability(
      use_case, on_device_model::Capabilities(), capabilities);
  if (reason == OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed) {
    reason = OnDeviceModelEligibilityReason::kModelToBeInstalled;
  }
  eligibility_callback_.Run(use_case, EligibilityRequestType::kRequestAssets,
                            reason);
}

ModelBrokerImpl::SolutionProvider& ModelBrokerImpl::GetSolutionProvider(
    const std::string& use_case) {
  auto it = solution_providers_.find(use_case);
  if (it == solution_providers_.end()) {
    // TODO(crbug.com/500382778): Avoid unbounded map growth by not adding
    // entries for unsupported use-cases.
    it = solution_providers_.emplace(use_case, use_case).first;
  }
  return it->second;
}

ModelBrokerImpl::SolutionProvider& ModelBrokerImpl::GetSolutionProvider(
    mojom::OnDeviceFeature feature) {
  return GetSolutionProvider(ToUseCaseName(feature));
}

ModelBrokerImpl::Solution::Id ModelBrokerImpl::GenerateSolutionId() {
  return solution_id_generator_.GenerateNextId();
}

void ModelBrokerImpl::SetFeatureConfigs(FeatureConfigs feature_configs) {
  feature_configs_ = std::move(feature_configs);
}

std::vector<mojom::BrokerUseCaseInfoPtr> ModelBrokerImpl::GetBrokerUseCaseInfo()
    const {
  std::vector<mojom::BrokerUseCaseInfoPtr> use_cases;
  for (const auto& [use_case, provider] : solution_providers_) {
    auto info = mojom::BrokerUseCaseInfo::New();
    info->name = use_case;
    info->assets_requested = usage_tracker_->GetPriority(use_case) >=
                             UsageTracker::Priority::kBestEffort;
    info->unavailable_reason =
        AvailabilityFromEligibilityReason(provider.eligibility());
    use_cases.push_back(std::move(info));
  }
  return use_cases;
}

void ModelBrokerImpl::AddModelDownloadProgressObserver(
    const std::string& use_case,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer) {
  TRACE_EVENT("optimization_guide",
              "ModelBrokerImpl::AddModelDownloadProgressObserver",
              perfetto::Flow::FromPointer(this));
  ensure_init_callback_.Run(
      base::BindOnce(&ModelBrokerImpl::AddModelDownloadProgressObserverInternal,
                     weak_ptr_factory_.GetWeakPtr(), use_case,
                     std::move(observer), mojo::GetBadMessageCallback()));
}

void ModelBrokerImpl::AddModelDownloadProgressObserverInternal(
    const std::string& use_case,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer,
    mojo::ReportBadMessageCallback bad_message_callback,
    const on_device_model::Capabilities& capabilities) {
  TRACE_EVENT("optimization_guide",
              "ModelBrokerImpl::AddModelDownloadProgressObserverInternal",
              perfetto::Flow::FromPointer(this));
  if (!solution_providers_.contains(use_case) &&
      !GetFeatureForUseCase(use_case)) {
    std::move(bad_message_callback).Run("Unsupported use case");
    return;
  }
  add_download_progress_observer_callback_.Run(use_case, std::move(observer));
}

ModelBrokerImpl::Solution::Solution() = default;
ModelBrokerImpl::Solution::Solution(Id id) : id_(id) {}
ModelBrokerImpl::Solution::~Solution() = default;

ModelBrokerImpl::SolutionProvider::SolutionEntry::SolutionEntry(
    std::unique_ptr<Solution> solution,
    base::RepeatingClosure on_disconnect)
    : solution(std::move(solution)) {
  receivers.set_disconnect_handler(std::move(on_disconnect));
}

ModelBrokerImpl::SolutionProvider::SolutionEntry::~SolutionEntry() = default;

ModelBrokerImpl::SolutionProvider::SolutionProvider(const std::string& use_case)
    : use_case_(use_case) {}

ModelBrokerImpl::SolutionProvider::~SolutionProvider() {
  TRACE_EVENT("optimization_guide",
              "ModelBrokerImpl::SolutionProvider::~SolutionProvider",
              perfetto::TerminatingFlow::FromPointer(this));
}

bool ModelBrokerImpl::SolutionProvider::IsRedundant(
    const MaybeSolution& solution) const {
  if (!solution.has_value()) {
    return !current_.has_value() && solution.error() == current_.error();
  }
  return current_.has_value() && current_.value()->solution->IsValid() &&
         current_.value()->solution->id() == solution.value()->id();
}

void ModelBrokerImpl::SolutionProvider::PruneDrainingSolutions() {
  std::erase_if(
      draining_solutions_, [](const std::unique_ptr<SolutionEntry>& entry) {
        return entry->receivers.empty() || !entry->solution->IsValid();
      });
}

void ModelBrokerImpl::SolutionProvider::AddSubscriber(
    mojo::PendingRemote<mojom::ModelSubscriber> pending,
    const on_device_model::Capabilities& capabilities) {
  TRACE_EVENT("optimization_guide", "ModelBrokerImpl::AddSubscriber",
              perfetto::Flow::FromPointer(this));
  auto id = subscribers_.Add(std::move(pending));
  UpdatePossibleCapabilities(*subscribers_.Get(id), capabilities);
  UpdateSubscriber(*subscribers_.Get(id));
}

void ModelBrokerImpl::SolutionProvider::Update(MaybeSolution solution) {
  TRACE_EVENT("optimization_guide", "ModelBrokerImpl::SolutionProvider::Update",
              perfetto::Flow::FromPointer(this), "use_case", use_case_);
  CHECK(!solution.has_value() || solution.value());
  PruneDrainingSolutions();
  if (IsRedundant(solution)) {
    return;
  }
  if (solution.has_value()) {
    if (current_.has_value()) {
      draining_solutions_.push_back(std::move(*current_));
    }
    current_ = std::make_unique<SolutionEntry>(
        std::move(solution.value()),
        base::BindRepeating(&SolutionProvider::PruneDrainingSolutions,
                            weak_ptr_factory_.GetWeakPtr()));
  } else {
    draining_solutions_.clear();
    current_ = base::unexpected(solution.error());
  }
  PruneDrainingSolutions();
  UpdateSubscribers();
}

OnDeviceModelEligibilityReason
ModelBrokerImpl::SolutionProvider::EvaluateAvailability(
    const on_device_model::Capabilities& required_capabilities) const {
  if (!current_.has_value()) {
    return current_.error();
  }
  if (!current_.value()->solution->IsValid()) {
    return OnDeviceModelEligibilityReason::kModelToBeInstalled;
  }
  if (!current_.value()->solution->GetCapabilities().HasAll(
          required_capabilities)) {
    return OnDeviceModelEligibilityReason::kModelAdaptationNotAvailable;
  }
  return OnDeviceModelEligibilityReason::kSuccess;
}

void ModelBrokerImpl::SolutionProvider::UpdateSubscribers() {
  for (auto& subscriber : subscribers_) {
    UpdateSubscriber(*subscriber);
  }
  UpdateSubscriber(local_subscriber_);
}

void ModelBrokerImpl::SolutionProvider::UpdateSubscriber(
    mojom::ModelSubscriber& subscriber) {
  TRACE_EVENT("optimization_guide",
              "ModelBrokerImpl::SolutionProvider::UpdateSubscriber",
              perfetto::Flow::FromPointer(this), "use_case", use_case_);
  if (!current_.has_value()) {
    subscriber.Unavailable(mojom::ModelUnavailableInfo::New(
        *AvailabilityFromEligibilityReason(current_.error()),
        NotSupportedDetailedReasonFromEligibilityReason(current_.error())));
    return;
  }
  if (!current_.value()->solution->IsValid()) {
    subscriber.Unavailable(mojom::ModelUnavailableInfo::New(
        mojom::ModelUnavailableReason::kPendingAssets,
        /*detailed_reason=*/std::nullopt));
    return;
  }
  auto config = current_.value()->solution->MakeConfig();
  mojo::PendingRemote<mojom::ModelSolution> pending;
  current_.value()->receivers.Add(current_.value()->solution.get(),
                                  pending.InitWithNewPipeAndPassReceiver());
  subscriber.Available(std::move(config), std::move(pending));
}

void ModelBrokerImpl::SolutionProvider::UpdatePossibleCapabilities(
    mojom::ModelSubscriber& subscriber,
    const on_device_model::Capabilities& capabilities) {
  TRACE_EVENT("optimization_guide",
              "ModelBrokerImpl::SolutionProvider::UpdatePossibleCapabilities",
              perfetto::Flow::FromPointer(this), "use_case", use_case_);
  subscriber.CapabilitiesUpdated(capabilities);
}

}  // namespace optimization_guide
