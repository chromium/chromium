// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/on_device_model_names.h"

namespace optimization_guide {

// LINT.IfChange(OnDeviceBaseModelName)
std::string ConvertBaseModelToUmaModelName(OnDeviceBaseModel base_model) {
  switch (base_model) {
    case OnDeviceBaseModel::kV3NanoCpu:
      return "V3NanoCpu";
    case OnDeviceBaseModel::kV3NanoGpu:
      return "V3NanoGpu";
    case OnDeviceBaseModel::kGemma4:
      return "Gemma4";
    case OnDeviceBaseModel::kGemma4_4B:
      return "Gemma4_4B";
    case OnDeviceBaseModel::kGemma4_12B:
      return "Gemma4_12B";
    case OnDeviceBaseModel::kClassifier:
      return "Classifier";
    case OnDeviceBaseModel::kLanguageDetection:
      return "LanguageDetection";
    case OnDeviceBaseModel::kProofreaderSmallExpert:
      return "ProofreaderSmallExpert";
    case OnDeviceBaseModel::kSpeechRecognitionSmallExpert:
      return "SpeechRecognitionSmallExpert";
    case OnDeviceBaseModel::kSpeechRecognitionPolisher:
      return "SpeechRecognitionPolisher";
    case OnDeviceBaseModel::kSummarizerSmallExpert:
      return "SummarizerSmallExpert";
    case OnDeviceBaseModel::kLayaEnWint8:
      return "LayaEnWint8";
    case OnDeviceBaseModel::kLayaMlWint8:
      return "LayaMlWint8";
    case OnDeviceBaseModel::kUnknown:
      return "Unknown";
  }
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/histograms.xml:OnDeviceBaseModelName)

// LINT.IfChange(OnDeviceBaseModelEnum)
std::optional<OnDeviceBaseModel> ConvertIntToBaseModel(int value) {
  switch (value) {
    case static_cast<int>(OnDeviceBaseModel::kUnknown):
    case static_cast<int>(OnDeviceBaseModel::kV3NanoCpu):
    case static_cast<int>(OnDeviceBaseModel::kV3NanoGpu):
    case static_cast<int>(OnDeviceBaseModel::kGemma4):
    case static_cast<int>(OnDeviceBaseModel::kGemma4_4B):
    case static_cast<int>(OnDeviceBaseModel::kGemma4_12B):
    case static_cast<int>(OnDeviceBaseModel::kClassifier):
    case static_cast<int>(OnDeviceBaseModel::kLanguageDetection):
    case static_cast<int>(OnDeviceBaseModel::kProofreaderSmallExpert):
    case static_cast<int>(OnDeviceBaseModel::kSpeechRecognitionSmallExpert):
    case static_cast<int>(OnDeviceBaseModel::kSpeechRecognitionPolisher):
    case static_cast<int>(OnDeviceBaseModel::kSummarizerSmallExpert):
    case static_cast<int>(OnDeviceBaseModel::kLayaEnWint8):
    case static_cast<int>(OnDeviceBaseModel::kLayaMlWint8):
      return static_cast<OnDeviceBaseModel>(value);
    default:
      return std::nullopt;
  }
}
// LINT.ThenChange(//components/optimization_guide/core/model_execution/on_device_model_names.h:OnDeviceBaseModelEnum)

// TODO(crbug.com/582309438): Remove hardcoded lookup once a new manifest
// populating `OnDemandComponent::model_id` is synced,
// `GetBaseModelFromVersions()` in `model_broker_client.cc` reads
// `OnDeviceBaseModel` directly from `mojom::ModelSolutionConfig`, and
// pre-existing ledger entries without `model_id` no longer need a fallback.
OnDeviceBaseModel ConvertComponentKeyToEnum(const std::string& key) {
  if (key == "nano_v3_gpu_component") {
    return OnDeviceBaseModel::kV3NanoGpu;
  } else if (key == "nano_v3_cpu_component") {
    return OnDeviceBaseModel::kV3NanoCpu;
  } else if (key == "gemma4_component") {
    return OnDeviceBaseModel::kGemma4;
  } else if (key == "classifier_component") {
    return OnDeviceBaseModel::kClassifier;
  } else if (key == "language_detection_model_component") {
    return OnDeviceBaseModel::kLanguageDetection;
  } else if (key == "proofreader_small_expert_model_component") {
    return OnDeviceBaseModel::kProofreaderSmallExpert;
  } else if (key == "speech_recognition_small_expert_model_component") {
    return OnDeviceBaseModel::kSpeechRecognitionSmallExpert;
  } else if (key == "summarizer_small_expert_model_component") {
    return OnDeviceBaseModel::kSummarizerSmallExpert;
  } else if (key == "laya_en_wint8_component") {
    return OnDeviceBaseModel::kLayaEnWint8;
  } else if (key == "laya_ml_wint8_component") {
    return OnDeviceBaseModel::kLayaMlWint8;
  } else {
    return OnDeviceBaseModel::kUnknown;
  }
}

// TODO(crbug.com/582309438): Remove once a new manifest populating
// `OnDemandComponent::ui_metadata` is synced.
std::optional<OnDeviceModelCategory> GetOnDeviceModelCategory(
    OnDeviceBaseModel base_model) {
  switch (base_model) {
    case OnDeviceBaseModel::kGemma4:
    case OnDeviceBaseModel::kV3NanoGpu:
    case OnDeviceBaseModel::kV3NanoCpu:
      return OnDeviceModelCategory::kGeneralPurpose;
    case OnDeviceBaseModel::kProofreaderSmallExpert:
      return OnDeviceModelCategory::kProofreading;
    case OnDeviceBaseModel::kSummarizerSmallExpert:
      return OnDeviceModelCategory::kSummarizing;
    case OnDeviceBaseModel::kSpeechRecognitionSmallExpert:
      return OnDeviceModelCategory::kLiveTranscription;
    case OnDeviceBaseModel::kUnknown:
    case OnDeviceBaseModel::kGemma4_4B:
    case OnDeviceBaseModel::kGemma4_12B:
    case OnDeviceBaseModel::kClassifier:
    case OnDeviceBaseModel::kLanguageDetection:
    case OnDeviceBaseModel::kSpeechRecognitionPolisher:
    case OnDeviceBaseModel::kLayaEnWint8:
    case OnDeviceBaseModel::kLayaMlWint8:
      return std::nullopt;
  }
}

}  // namespace optimization_guide
