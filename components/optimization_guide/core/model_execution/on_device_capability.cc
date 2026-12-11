// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/on_device_capability.h"

#include "components/optimization_guide/public/mojom/model_broker.mojom-shared.h"

namespace optimization_guide {

std::ostream& operator<<(std::ostream& out,
                         const OnDeviceModelEligibilityReason& val) {
  switch (val) {
    case OnDeviceModelEligibilityReason::kUnknown:
      return out << "Unknown";
    case OnDeviceModelEligibilityReason::kSuccess:
      return out << "Success";
    case OnDeviceModelEligibilityReason::kFeatureNotEnabled:
      return out << "FeatureNotEnabled";
    case OnDeviceModelEligibilityReason::kDeprecatedModelNotAvailable:
      return out << "ModelNotAvailable";
    case OnDeviceModelEligibilityReason::kConfigNotAvailableForFeature:
      return out << "ConfigNotAvailableForFeature";
    case OnDeviceModelEligibilityReason::kGpuBlocked:
      return out << "GpuBlocked";
    case OnDeviceModelEligibilityReason::kTooManyRecentCrashes:
      return out << "TooManyRecentCrashes";
    case OnDeviceModelEligibilityReason::kSafetyModelNotAvailable:
      return out << "SafetyModelNotAvailable";
    case OnDeviceModelEligibilityReason::kSafetyConfigNotAvailableForFeature:
      return out << "SafetyConfigNotAvailableForFeature";
    case OnDeviceModelEligibilityReason::kLanguageDetectionModelNotAvailable:
      return out << "LanguageDetectionModelNotAvailable";
    case OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled:
      return out << "FeatureExecutionNotEnabled";
    case OnDeviceModelEligibilityReason::kModelAdaptationNotAvailable:
      return out << "ModelAdaptationNotAvailable";
    case OnDeviceModelEligibilityReason::kValidationPending:
      return out << "ValidationPending";
    case OnDeviceModelEligibilityReason::kValidationFailed:
      return out << "ValidationFailed";
    case OnDeviceModelEligibilityReason::kModelToBeInstalled:
      return out << "ModelToBeInstalled";
    case OnDeviceModelEligibilityReason::kModelNotEligible:
      return out << "ModelNotEligible";
    case OnDeviceModelEligibilityReason::kInsufficientDiskSpace:
      return out << "InsufficientDiskSpace";
    case OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed:
      return out << "NoOnDeviceFeatureUsed";
    case OnDeviceModelEligibilityReason::kInsufficientDiskSpaceForCaches:
      return out << "InsufficientDiskSpaceForCaches";
    case OnDeviceModelEligibilityReason::kMeteredNetwork:
      return out << "MeteredNetwork";
  }
  return out;
}

std::optional<mojom::ModelUnavailableReason> AvailabilityFromEligibilityReason(
    OnDeviceModelEligibilityReason reason) {
  switch (reason) {
    case OnDeviceModelEligibilityReason::kUnknown:
      return mojom::ModelUnavailableReason::kUnknown;
    case OnDeviceModelEligibilityReason::kSuccess:
      return std::nullopt;
    // Permanent errors.
    case OnDeviceModelEligibilityReason::kDeprecatedModelNotAvailable:
    case OnDeviceModelEligibilityReason::kFeatureNotEnabled:
    case OnDeviceModelEligibilityReason::kGpuBlocked:
    case OnDeviceModelEligibilityReason::kTooManyRecentCrashes:
    case OnDeviceModelEligibilityReason::kSafetyConfigNotAvailableForFeature:
    case OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled:
    case OnDeviceModelEligibilityReason::kValidationFailed:
    case OnDeviceModelEligibilityReason::kModelNotEligible:
    // This is returned if the device will never support a capability.
    case OnDeviceModelEligibilityReason::kModelAdaptationNotAvailable:
      return mojom::ModelUnavailableReason::kNotSupported;
    // Transient errors.
    case OnDeviceModelEligibilityReason::kInsufficientDiskSpace:
    case OnDeviceModelEligibilityReason::kInsufficientDiskSpaceForCaches:
    case OnDeviceModelEligibilityReason::kMeteredNetwork:
      return mojom::ModelUnavailableReason::kTransientError;
    // Errors solved by request.
    case OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed:
      return mojom::ModelUnavailableReason::kPendingUsage;
    // Errors solved by waiting.
    case OnDeviceModelEligibilityReason::kConfigNotAvailableForFeature:
    case OnDeviceModelEligibilityReason::kSafetyModelNotAvailable:
    case OnDeviceModelEligibilityReason::kLanguageDetectionModelNotAvailable:
    case OnDeviceModelEligibilityReason::kValidationPending:
    case OnDeviceModelEligibilityReason::kModelToBeInstalled:
      return mojom::ModelUnavailableReason::kPendingAssets;
  }
}

std::optional<mojom::ModelNotSupportedDetailedReason>
NotSupportedDetailedReasonFromEligibilityReason(
    OnDeviceModelEligibilityReason reason) {
  switch (reason) {
    // NotSupported errors.
    case OnDeviceModelEligibilityReason::kDeprecatedModelNotAvailable:
      NOTREACHED();
    case OnDeviceModelEligibilityReason::kFeatureNotEnabled:
      return mojom::ModelNotSupportedDetailedReason::kFeatureNotEnabled;
    case OnDeviceModelEligibilityReason::kGpuBlocked:
      return mojom::ModelNotSupportedDetailedReason::kGpuBlocked;
    case OnDeviceModelEligibilityReason::kTooManyRecentCrashes:
      return mojom::ModelNotSupportedDetailedReason::kTooManyRecentCrashes;
    case OnDeviceModelEligibilityReason::kSafetyConfigNotAvailableForFeature:
      return mojom::ModelNotSupportedDetailedReason::
          kSafetyConfigNotAvailableForFeature;
    case OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled:
      return mojom::ModelNotSupportedDetailedReason::
          kFeatureExecutionNotEnabled;
    case OnDeviceModelEligibilityReason::kValidationFailed:
      return mojom::ModelNotSupportedDetailedReason::kValidationFailed;
    case OnDeviceModelEligibilityReason::kModelNotEligible:
      return mojom::ModelNotSupportedDetailedReason::kModelNotEligible;
    case OnDeviceModelEligibilityReason::kInsufficientDiskSpace:
      return mojom::ModelNotSupportedDetailedReason::kInsufficientDiskSpace;
    case OnDeviceModelEligibilityReason::kInsufficientDiskSpaceForCaches:
      return mojom::ModelNotSupportedDetailedReason::
          kInsufficientDiskSpaceForCaches;
    case OnDeviceModelEligibilityReason::kMeteredNetwork:
      return mojom::ModelNotSupportedDetailedReason::kMeteredNetwork;
    case OnDeviceModelEligibilityReason::kModelAdaptationNotAvailable:
      return mojom::ModelNotSupportedDetailedReason::
          kModelAdaptationNotAvailable;
    case OnDeviceModelEligibilityReason::kUnknown:
    case OnDeviceModelEligibilityReason::kSuccess:
      return std::nullopt;
    case OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed:
    case OnDeviceModelEligibilityReason::kConfigNotAvailableForFeature:
    case OnDeviceModelEligibilityReason::kSafetyModelNotAvailable:
    case OnDeviceModelEligibilityReason::kLanguageDetectionModelNotAvailable:
    case OnDeviceModelEligibilityReason::kValidationPending:
    case OnDeviceModelEligibilityReason::kModelToBeInstalled:
      CHECK_NE(AvailabilityFromEligibilityReason(reason).value(),
               mojom::ModelUnavailableReason::kNotSupported);
      CHECK_NE(AvailabilityFromEligibilityReason(reason).value(),
               mojom::ModelUnavailableReason::kTransientError);
      return std::nullopt;
  };
}

OptimizationGuideModelStreamingExecutionResult::
    OptimizationGuideModelStreamingExecutionResult() = default;

OptimizationGuideModelStreamingExecutionResult::
    OptimizationGuideModelStreamingExecutionResult(
        base::expected<const StreamingResponse, OnDeviceError> response,
        bool provided_by_on_device,
        std::unique_ptr<proto::ModelExecutionInfo> execution_info,
        base::TimeDelta execution_duration)
    : response(response),
      provided_by_on_device(provided_by_on_device),
      execution_info(std::move(execution_info)),
      execution_duration(execution_duration) {}

OptimizationGuideModelStreamingExecutionResult::
    ~OptimizationGuideModelStreamingExecutionResult() = default;

OptimizationGuideModelStreamingExecutionResult::
    OptimizationGuideModelStreamingExecutionResult(
        OptimizationGuideModelStreamingExecutionResult&& src) = default;

OnDeviceBaseModel OnDeviceSession::GetBaseModel() const {
  return OnDeviceBaseModel::kUnknown;
}

void OnDeviceModelControl::Observer::OnModelInstalled(
    OnDeviceBaseModel base_model) {}

void OnDeviceModelControl::Observer::OnModelUninstalled(
    OnDeviceBaseModel base_model) {}

OnDeviceModelControl::ModelInfo::ModelInfo(OnDeviceBaseModel base_model,
                                           ModelStatus status,
                                           uint64_t size_bytes,
                                           OnDeviceModelCategory category,
                                           std::string display_name)
    : base_model(base_model),
      status(status),
      size_bytes(size_bytes),
      category(category),
      display_name(std::move(display_name)) {}

OnDeviceModelControl::ModelInfo::ModelInfo(const ModelInfo&) = default;
OnDeviceModelControl::ModelInfo& OnDeviceModelControl::ModelInfo::operator=(
    const ModelInfo&) = default;
OnDeviceModelControl::ModelInfo::ModelInfo(ModelInfo&&) = default;
OnDeviceModelControl::ModelInfo& OnDeviceModelControl::ModelInfo::operator=(
    ModelInfo&&) = default;
OnDeviceModelControl::ModelInfo::~ModelInfo() = default;

OnDeviceCapability::OnDeviceCapability() = default;
OnDeviceCapability::~OnDeviceCapability() = default;

mojo::PendingRemote<mojom::ModelBroker>
OnDeviceCapability::BindAndPassRemoteBroker() {
  mojo::PendingRemote<mojom::ModelBroker> remote;
  BindModelBroker(remote.InitWithNewPipeAndPassReceiver());
  return remote;
}

OnDeviceModelControl* OnDeviceCapability::GetModelControl() {
  return nullptr;
}

std::unique_ptr<OnDeviceSession> OnDeviceCapability::StartSession(
    mojom::OnDeviceFeature feature,
    const SessionConfigParams& config_params,
    base::WeakPtr<OptimizationGuideLogger> logger) {
  return nullptr;
}

void OnDeviceCapability::AddOnDeviceModelAvailabilityChangeObserver(
    mojom::OnDeviceFeature feature,
    OnDeviceModelAvailabilityObserver* observer) {}

void OnDeviceCapability::RemoveOnDeviceModelAvailabilityChangeObserver(
    mojom::OnDeviceFeature feature,
    OnDeviceModelAvailabilityObserver* observer) {}

OnDeviceModelEligibilityReason OnDeviceCapability::GetOnDeviceModelEligibility(
    mojom::OnDeviceFeature feature) {
  return OnDeviceModelEligibilityReason::kFeatureNotEnabled;
}

void OnDeviceCapability::GetOnDeviceModelEligibilityAsync(
    mojom::OnDeviceFeature feature,
    const on_device_model::Capabilities& capabilities,
    base::OnceCallback<void(OnDeviceModelEligibilityReason)> callback) {
  std::move(callback).Run(OnDeviceModelEligibilityReason::kFeatureNotEnabled);
}

}  // namespace optimization_guide
