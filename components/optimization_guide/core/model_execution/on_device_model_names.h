// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_ON_DEVICE_MODEL_NAMES_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_ON_DEVICE_MODEL_NAMES_H_

#include <optional>
#include <string>

#include "base/files/file_path.h"

namespace optimization_guide {

// LINT.IfChange(OnDeviceBaseModelEnum)
// Enums for the base model that is installed on-device.
// These must remain in sync with InstalledModel in
// tools/metrics/histograms/metadata/optimization/enums.xml.
enum class OnDeviceBaseModel {
  kUnknown = 0,
  // Base models served by a legacy model manager, no longer emitted.
  // kXxs = 1,
  // kXs = 2,
  // kV2Nano = 3,
  // kV3Nano = 4,
  kV3NanoCpu = 5,
  kV3NanoGpu = 6,
  kGemma4 = 7,
  kClassifier = 8,
  kLanguageDetection = 9,
  kProofreaderSmallExpert = 10,
  kSpeechRecognitionSmallExpert = 11,
  kSummarizerSmallExpert = 12,
  kLayaEnWint8 = 13,
  kLayaMlWint8 = 14,
  kGemma4_4B = 15,
  kGemma4_12B = 16,
  kSpeechRecognitionPolisher = 17,
  kMaxValue = kSpeechRecognitionPolisher,
};
// LINT.ThenChange(
//     //tools/metrics/histograms/metadata/optimization/enums.xml:OnDeviceBaseModelEnum,
//     //components/optimization_guide/proto/manifest.proto:OnDeviceBaseModelEnum,
//     //components/optimization_guide/core/model_execution/on_device_model_names.cc:OnDeviceBaseModelEnum,
//     //components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager.cc:OnDeviceBaseModelEnum
// )

// Converts an OnDeviceBaseModel enum to the UMA BaseModel variant name.
// These must remain in sync with BaseModel variants in
// tools/metrics/histograms/metadata/optimization/histograms.xml.
std::string ConvertBaseModelToUmaModelName(OnDeviceBaseModel base_model);

// Converts an integer to OnDeviceBaseModel if it matches a valid enumerator,
// or std::nullopt otherwise (including reserved values 1..4).
std::optional<OnDeviceBaseModel> ConvertIntToBaseModel(int value);

// Converts a component key string (from manifest) to the OnDeviceBaseModel
// enum. Used as a fallback when `OnDemandComponent::model_id` is not set.
// TODO(crbug.com/582309438): Remove once all manifests populate
// `OnDemandComponent::model_id`, `GetBaseModelFromVersions()` in
// `model_broker_client.cc` is migrated to receive `OnDeviceBaseModel` via
// `mojom::ModelSolutionConfig`, and pre-existing ledger entries without
// `model_id` no longer need to be recognized.
OnDeviceBaseModel ConvertComponentKeyToEnum(const std::string& key);

// User-visible grouping of base models. Models that are not mapped to a
// category return std::nullopt and are hidden from user-facing surfaces until
// approved.
// LINT.IfChange(OnDeviceModelCategory)
enum class OnDeviceModelCategory {
  kGeneralPurpose = 0,
  kProofreading = 1,
  kSummarizing = 2,
  kLiveTranscription = 3,
  kMaxValue = kLiveTranscription,
};
// LINT.ThenChange(//chrome/browser/resources/settings/ai_page/on_device_ai_browser_proxy.ts:OnDeviceModelCategory)

// Returns the hardcoded user-visible category for `base_model`, or
// std::nullopt if the model should be hidden from user-facing surfaces.
// TODO(crbug.com/582309438): Move model UI categories into the manifest as
// explicit data.
std::optional<OnDeviceModelCategory> GetOnDeviceModelCategory(
    OnDeviceBaseModel base_model);

// Files expected to be in the on-device model bundle.
inline constexpr base::FilePath::CharType kWeightsFile[] =
    FILE_PATH_LITERAL("weights.bin");
inline constexpr base::FilePath::CharType kWeightCacheFile[] =
    FILE_PATH_LITERAL("cache.bin");
inline constexpr base::FilePath::CharType kEncoderCacheFile[] =
    FILE_PATH_LITERAL("encoder_cache.bin");
inline constexpr base::FilePath::CharType kAdapterCacheFile[] =
    FILE_PATH_LITERAL("adapter_cache.bin");
inline constexpr base::FilePath::CharType kProgramCacheFile[] =
    FILE_PATH_LITERAL("program_cache.bin");
inline constexpr base::FilePath::CharType kMtpDrafterCacheFile[] =
    FILE_PATH_LITERAL("mtp_drafter_cache.bin");
inline constexpr base::FilePath::CharType kMtpDrafterProgramCacheFile[] =
    FILE_PATH_LITERAL("mtp_drafter_program_cache.bin");
inline constexpr base::FilePath::CharType kOnDeviceModelExecutionConfigFile[] =
    FILE_PATH_LITERAL("on_device_model_execution_config.pb");
inline constexpr base::FilePath::CharType
    kOnDeviceModelAdaptationWeightsFile[] =
        FILE_PATH_LITERAL("adaptation_weights.bin");

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_ON_DEVICE_MODEL_NAMES_H_
