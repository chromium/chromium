// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/public/cpp/features.h"

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"

namespace on_device_model::features {

namespace {

constexpr base::FeatureParam<ConversationModel>::Option
    kConversationModelOptions[] = {
        {ConversationModel::kAll, "all"},
        {ConversationModel::kLegacy, "legacy"},
        {ConversationModel::kGemma4, "gemma4"},
};

}  // namespace

BASE_FEATURE(kAIApiFoundationalModel, base::FEATURE_DISABLED_BY_DEFAULT);

bool IsGemma4Enabled() {
  return base::FeatureList::IsEnabled(kAIApiFoundationalModel) &&
         base::GetFieldTrialParamValueByFeature(kAIApiFoundationalModel,
                                                "model_version") == "v4";
}

BASE_FEATURE(kUseFakeChromeML, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kOnDeviceModelForceCpuBackend, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kOnDeviceModelCpuBackend, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kOnDeviceModelConversationBackend,
             base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<ConversationModel> kOnDeviceModelConversationModel{
    &kOnDeviceModelConversationBackend, "model", ConversationModel::kAll,
    &kConversationModelOptions};

bool IsConversationBackendEnabled() {
  if (!base::FeatureList::IsEnabled(kOnDeviceModelConversationBackend)) {
    return false;
  }
  switch (kOnDeviceModelConversationModel.Get()) {
    case ConversationModel::kAll:
      return true;
    case ConversationModel::kLegacy:
      return !IsGemma4Enabled();
    case ConversationModel::kGemma4:
      return IsGemma4Enabled();
  }
}

BASE_FEATURE(kOnDeviceModelGpuProgramCache, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kOnDeviceModelGpuWeightCache, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kOnDeviceModelSpeculativeDecoding,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kOnDeviceModelAudioCpuThreads, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<int> kOnDeviceModelAudioCpuNumThreads{
    &kOnDeviceModelAudioCpuThreads, "num_threads", 0};

BASE_FEATURE(kOnDeviceModelAsrDecoderPrefill,
             base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<int> kOnDeviceModelAsrDecoderPrefillBackoff{
    &kOnDeviceModelAsrDecoderPrefill, "decoder_prefill_backoff", -1};

BASE_FEATURE(kOnDeviceModelAsrTokenStability,
             base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<int> kOnDeviceModelAsrInterimTokenHoldback{
    &kOnDeviceModelAsrTokenStability, "interim_token_holdback", 0};

const base::FeatureParam<int> kOnDeviceModelAsrInterimReleaseSilenceMs{
    &kOnDeviceModelAsrTokenStability, "interim_release_silence_ms", 0};

const base::FeatureParam<int> kOnDeviceModelAsrInterimStabilitySteps{
    &kOnDeviceModelAsrTokenStability, "interim_stability_steps", 0};

BASE_FEATURE(kOnDeviceModelAsrSpeculativeDecoding,
             base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<bool> kOnDeviceModelAsrEnableDraftVerification{
    &kOnDeviceModelAsrSpeculativeDecoding, "enable_draft_verification", true};

const base::FeatureParam<int> kOnDeviceModelAsrInterimDecoderPrefillBackoff{
    &kOnDeviceModelAsrSpeculativeDecoding, "decoder_prefill_backoff", -1};

const base::FeatureParam<int> kOnDeviceModelAsrFinalDecoderPrefillBackoff{
    &kOnDeviceModelAsrSpeculativeDecoding, "final_decoder_prefill_backoff", -2};

BASE_FEATURE(kTextSafetyScanLanguageDetection,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kOnDeviceModelPerformanceParams, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<std::string> kPerformanceClassListForOnDeviceModel{
    &kOnDeviceModelPerformanceParams,
    "compatible_on_device_performance_classes", "3,4,5,6"};

const base::FeatureParam<std::string>
    kLowTierPerformanceClassListForOnDeviceModel{
        &kOnDeviceModelPerformanceParams,
        "compatible_low_tier_on_device_performance_classes", "3,4"};

const base::FeatureParam<std::string> kPerformanceClassListForImageInput{
    &kOnDeviceModelPerformanceParams,
    "compatible_on_device_performance_classes_image_input", "3,4,5,6"};

}  // namespace on_device_model::features
