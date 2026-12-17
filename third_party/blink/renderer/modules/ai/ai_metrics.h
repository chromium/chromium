// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_AI_AI_METRICS_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_AI_AI_METRICS_H_

#include <optional>
#include <string>
#include <string_view>

#include "third_party/blink/public/mojom/ai/ai_language_model.mojom-blink.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_message_content.h"
#include "third_party/blink/renderer/modules/modules_export.h"

namespace blink {

class MODULES_EXPORT AIMetrics {
 public:
  // This class contains all the supported session types.
  // LINT.IfChange(AISessionType)
  enum class AISessionType {
    kLanguageModel = 0,
    kWriter = 1,
    kRewriter = 2,
    kSummarizer = 3,
    kTranslator = 4,
    kLanguageDetector = 5,
    kProofreader = 6,
    // kClassifier = 7,  // Classifier API is deprecated.
    kSemanticEmbedder = 8,
    kDecisionModel = 9,
    kMaxValue = kDecisionModel,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/ai/histograms.xml:SessionType)

  // LINT.IfChange(LanguageModelInputType)
  enum class LanguageModelInputType {
    kText = 0,
    kImage = 1,
    kAudio = 2,
    kToolCall = 3,
    kToolResponse = 4,
    kThought = 5,
    kMaxValue = kThought,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/ai/enums.xml:LanguageModelInputType)

  // LINT.IfChange(LanguageModelInputRole)
  enum class LanguageModelInputRole {
    kSystem = 0,
    kUser = 1,
    kAssistant = 2,
    kMaxValue = kAssistant,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/ai/enums.xml:LanguageModelInputRole)

  // LINT.IfChange(LanguageModelCreateOptionsType)
  enum class LanguageModelCreateOptionsType {
    kNoParams = 0,
    kRawParams = 1,
    kSamplingMode = 2,
    kMaxValue = kSamplingMode,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/ai/enums.xml:LanguageModelCreateOptionsType)

  static std::string_view GetAISessionTypeName(AISessionType session_type);
  static std::string GetAIAPIUsageMetricName(AISessionType session_type);
  static std::string GetAvailabilityMetricName(AISessionType session_type);
  static std::string GetAISessionRequestSizeMetricName(
      AISessionType session_type);
  static std::string GetAISessionResponseStatusMetricName(
      AISessionType session_type);
  static std::string GetAISessionResponseSizeMetricName(
      AISessionType session_type);
  static std::string GetAISessionResponseCallbackCountMetricName(
      AISessionType session_type);
  static std::string GetAISessionFirstResponseTimeMetricName(
      AISessionType session_type);
  static std::string GetAISessionResponseCompleteTimeMetricName(
      AISessionType session_type);
  static std::string GetAISessionContextTokensMetricName(
      AISessionType session_type);
  static std::string GetAISessionResponseTokensMetricName(
      AISessionType session_type);
  static std::string GetAISessionCrashedMetricName(AISessionType session_type);
  static std::string GetAISessionCreateResultMetricName(
      AISessionType session_type);
  static std::string GetAISessionCreateResultMetricName(
      AISessionType session_type,
      std::string_view start_state_suffix);
  static std::string GetAISessionCreateDurationMetricName(
      AISessionType session_type,
      std::string_view start_state_suffix);
  static std::string GetAISessionFirstChunkResultMetricName(
      AISessionType session_type,
      std::string_view start_state_suffix);
  static std::string GetAISessionFirstChunkTimeMetricName(
      AISessionType session_type,
      std::string_view start_state_suffix);

  // Enum mappings from mojo/V8 enums to metric enums. Returns nullopt if the
  // enum is not mapped.
  static LanguageModelInputType ToLanguageModelInputType(
      mojom::blink::AILanguageModelPromptContent::Tag type);
  static LanguageModelInputType ToLanguageModelInputType(
      V8LanguageModelMessageType::Enum type);
  static LanguageModelInputRole ToLanguageModelInputRole(
      mojom::blink::AILanguageModelPromptRole role);
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_AI_AI_METRICS_H_
