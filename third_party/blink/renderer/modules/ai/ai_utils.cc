// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/ai_utils.h"

#include <algorithm>
#include <iterator>

#include "base/memory/raw_ptr.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom-blink.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_create_core_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_message_content.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_message_type.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_tool_call.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_tool_call_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_performance_preference.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_language_model_message_value.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/deprecation/deprecation.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/modules/ai/ai_features.h"
#include "third_party/blink/renderer/modules/ai/language_model_tool_call.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

bool ContainsNoneType(const base::Value& value) {
  if (value.type() == base::Value::Type::NONE) {
    return true;
  }

  if (value.is_dict()) {
    for (const auto [key, val] : value.GetDict()) {
      if (ContainsNoneType(val)) {
        return true;
      }
    }
  } else if (value.is_list()) {
    for (const auto& item : value.GetList()) {
      if (ContainsNoneType(item)) {
        return true;
      }
    }
  }

  return false;
}

mojom::blink::PerformancePreference ToMojoPerformancePreference(
    V8PerformancePreference preference) {
  switch (preference.AsEnum()) {
    case V8PerformancePreference::Enum::kAuto:
      return mojom::blink::PerformancePreference::kAuto;
    case V8PerformancePreference::Enum::kSpeed:
      return mojom::blink::PerformancePreference::kSpeed;
    case V8PerformancePreference::Enum::kCapability:
      return mojom::blink::PerformancePreference::kCapability;
  }
}

namespace {

mojom::blink::AISummarizerType ToMojoSummarizerType(V8SummarizerType type) {
  switch (type.AsEnum()) {
    case V8SummarizerType::Enum::kTldr:
      return mojom::blink::AISummarizerType::kTLDR;
    case V8SummarizerType::Enum::kKeyPoints:
      return mojom::blink::AISummarizerType::kKeyPoints;
    case V8SummarizerType::Enum::kTeaser:
      return mojom::blink::AISummarizerType::kTeaser;
    case V8SummarizerType::Enum::kHeadline:
      return mojom::blink::AISummarizerType::kHeadline;
  }
}

mojom::blink::AISummarizerFormat ToMojoSummarizerFormat(
    V8SummarizerFormat format) {
  switch (format.AsEnum()) {
    case V8SummarizerFormat::Enum::kPlainText:
      return mojom::blink::AISummarizerFormat::kPlainText;
    case V8SummarizerFormat::Enum::kMarkdown:
      return mojom::blink::AISummarizerFormat::kMarkDown;
  }
}

mojom::blink::AISummarizerLength ToMojoSummarizerLength(
    V8SummarizerLength length) {
  switch (length.AsEnum()) {
    case V8SummarizerLength::Enum::kShort:
      return mojom::blink::AISummarizerLength::kShort;
    case V8SummarizerLength::Enum::kMedium:
      return mojom::blink::AISummarizerLength::kMedium;
    case V8SummarizerLength::Enum::kLong:
      return mojom::blink::AISummarizerLength::kLong;
  }
}

mojom::blink::AIWriterTone ToMojoWriterTone(V8WriterTone tone) {
  switch (tone.AsEnum()) {
    case V8WriterTone::Enum::kFormal:
      return mojom::blink::AIWriterTone::kFormal;
    case V8WriterTone::Enum::kNeutral:
      return mojom::blink::AIWriterTone::kNeutral;
    case V8WriterTone::Enum::kCasual:
      return mojom::blink::AIWriterTone::kCasual;
  }
}

mojom::blink::AIWriterFormat ToMojoWriterFormat(V8WriterFormat format) {
  switch (format.AsEnum()) {
    case V8WriterFormat::Enum::kPlainText:
      return mojom::blink::AIWriterFormat::kPlainText;
    case V8WriterFormat::Enum::kMarkdown:
      return mojom::blink::AIWriterFormat::kMarkdown;
  }
}

mojom::blink::AIWriterLength ToMojoWriterLength(V8WriterLength length) {
  switch (length.AsEnum()) {
    case V8WriterLength::Enum::kShort:
      return mojom::blink::AIWriterLength::kShort;
    case V8WriterLength::Enum::kMedium:
      return mojom::blink::AIWriterLength::kMedium;
    case V8WriterLength::Enum::kLong:
      return mojom::blink::AIWriterLength::kLong;
  }
}

mojom::blink::AIRewriterTone ToMojoRewriterTone(V8RewriterTone tone) {
  switch (tone.AsEnum()) {
    case V8RewriterTone::Enum::kAsIs:
      return mojom::blink::AIRewriterTone::kAsIs;
    case V8RewriterTone::Enum::kMoreFormal:
      return mojom::blink::AIRewriterTone::kMoreFormal;
    case V8RewriterTone::Enum::kMoreCasual:
      return mojom::blink::AIRewriterTone::kMoreCasual;
  }
}

mojom::blink::AIRewriterFormat ToMojoRewriterFormat(V8RewriterFormat format) {
  switch (format.AsEnum()) {
    case V8RewriterFormat::Enum::kAsIs:
      return mojom::blink::AIRewriterFormat::kAsIs;
    case V8RewriterFormat::Enum::kPlainText:
      return mojom::blink::AIRewriterFormat::kPlainText;
    case V8RewriterFormat::Enum::kMarkdown:
      return mojom::blink::AIRewriterFormat::kMarkdown;
  }
}

mojom::blink::AIRewriterLength ToMojoRewriterLength(V8RewriterLength length) {
  switch (length.AsEnum()) {
    case V8RewriterLength::Enum::kAsIs:
      return mojom::blink::AIRewriterLength::kAsIs;
    case V8RewriterLength::Enum::kShorter:
      return mojom::blink::AIRewriterLength::kShorter;
    case V8RewriterLength::Enum::kLonger:
      return mojom::blink::AIRewriterLength::kLonger;
  }
}

mojom::blink::AISummarizerCreateOptionsPtr ToMojoSummarizerCreateOptionsImpl(
    const SummarizerCreateCoreOptions* options,
    const String& shared_context) {
  return mojom::blink::AISummarizerCreateOptions::New(
      shared_context, ToMojoSummarizerType(options->type()),
      ToMojoSummarizerFormat(options->format()),
      ToMojoSummarizerLength(options->length()),
      ToMojoPerformancePreference(options->preference()),
      ToMojoLanguageCodes(options->getExpectedInputLanguagesOr({})),
      ToMojoLanguageCodes(options->getExpectedContextLanguagesOr({})),
      mojom::blink::AILanguageCode::New(
          options->getOutputLanguageOr(g_empty_string)));
}

mojom::blink::AIWriterCreateOptionsPtr ToMojoWriterCreateOptionsImpl(
    const WriterCreateCoreOptions* options,
    const String& shared_context) {
  return mojom::blink::AIWriterCreateOptions::New(
      shared_context, ToMojoWriterTone(options->tone()),
      ToMojoWriterFormat(options->format()),
      ToMojoWriterLength(options->length()),
      ToMojoLanguageCodes(options->getExpectedInputLanguagesOr({})),
      ToMojoLanguageCodes(options->getExpectedContextLanguagesOr({})),
      mojom::blink::AILanguageCode::New(
          options->getOutputLanguageOr(g_empty_string)));
}

mojom::blink::AIRewriterCreateOptionsPtr ToMojoRewriterCreateOptionsImpl(
    const RewriterCreateCoreOptions* options,
    const String& shared_context) {
  return mojom::blink::AIRewriterCreateOptions::New(
      shared_context, ToMojoRewriterTone(options->tone()),
      ToMojoRewriterFormat(options->format()),
      ToMojoRewriterLength(options->length()),
      ToMojoLanguageCodes(options->getExpectedInputLanguagesOr({})),
      ToMojoLanguageCodes(options->getExpectedContextLanguagesOr({})),
      mojom::blink::AILanguageCode::New(
          options->getOutputLanguageOr(g_empty_string)));
}

mojom::blink::AIProofreaderCreateOptionsPtr ToMojoProofreaderCreateOptionsImpl(
    const ProofreaderCreateCoreOptions* options) {
  return mojom::blink::AIProofreaderCreateOptions::New(
      options->includeCorrectionTypes(),
      options->includeCorrectionExplanations(),
      mojom::blink::AILanguageCode::New(
          options->getCorrectionExplanationLanguageOr(g_empty_string)),
      ToMojoLanguageCodes(options->getExpectedInputLanguagesOr({})));
}

mojom::blink::AILanguageModelPromptType ToMojoInputType(
    V8LanguageModelMessageType type) {
  switch (type.AsEnum()) {
    case V8LanguageModelMessageType::Enum::kText:
      return mojom::blink::AILanguageModelPromptType::kText;
    case V8LanguageModelMessageType::Enum::kAudio:
      return mojom::blink::AILanguageModelPromptType::kAudio;
    case V8LanguageModelMessageType::Enum::kImage:
      return mojom::blink::AILanguageModelPromptType::kImage;
    case V8LanguageModelMessageType::Enum::kToolCall:
      return mojom::blink::AILanguageModelPromptType::kToolCall;
    case V8LanguageModelMessageType::Enum::kToolResponse:
      return mojom::blink::AILanguageModelPromptType::kToolResponse;
    case V8LanguageModelMessageType::Enum::kThought:
      return mojom::blink::AILanguageModelPromptType::kThought;
  }
}

}  // namespace

mojom::blink::AILanguageModelSamplingMode ConvertSamplingModeToMojo(
    V8LanguageModelSamplingMode sampling_mode) {
  switch (sampling_mode.AsEnum()) {
    case V8LanguageModelSamplingMode::Enum::kMostPredictable:
      return mojom::blink::AILanguageModelSamplingMode::kMostPredictable;
    case V8LanguageModelSamplingMode::Enum::kPredictable:
      return mojom::blink::AILanguageModelSamplingMode::kPredictable;
    case V8LanguageModelSamplingMode::Enum::kBalanced:
      return mojom::blink::AILanguageModelSamplingMode::kBalanced;
    case V8LanguageModelSamplingMode::Enum::kCreative:
      return mojom::blink::AILanguageModelSamplingMode::kCreative;
    case V8LanguageModelSamplingMode::Enum::kMostCreative:
      return mojom::blink::AILanguageModelSamplingMode::kMostCreative;
    case V8LanguageModelSamplingMode::Enum::kSlightlyPredictable:
      return mojom::blink::AILanguageModelSamplingMode::kSlightlyPredictable;
    case V8LanguageModelSamplingMode::Enum::kSlightlyCreative:
      return mojom::blink::AILanguageModelSamplingMode::kSlightlyCreative;
  }
  NOTREACHED();
}

std::optional<V8LanguageModelSamplingMode> ConvertSamplingModeToV8(
    std::optional<mojom::blink::AILanguageModelSamplingMode> sampling_mode) {
  if (!sampling_mode.has_value()) {
    return std::nullopt;
  }
  switch (sampling_mode.value()) {
    case mojom::blink::AILanguageModelSamplingMode::kMostPredictable:
      return V8LanguageModelSamplingMode(
          V8LanguageModelSamplingMode::Enum::kMostPredictable);
    case mojom::blink::AILanguageModelSamplingMode::kPredictable:
      return V8LanguageModelSamplingMode(
          V8LanguageModelSamplingMode::Enum::kPredictable);
    case mojom::blink::AILanguageModelSamplingMode::kBalanced:
      return V8LanguageModelSamplingMode(
          V8LanguageModelSamplingMode::Enum::kBalanced);
    case mojom::blink::AILanguageModelSamplingMode::kCreative:
      return V8LanguageModelSamplingMode(
          V8LanguageModelSamplingMode::Enum::kCreative);
    case mojom::blink::AILanguageModelSamplingMode::kMostCreative:
      return V8LanguageModelSamplingMode(
          V8LanguageModelSamplingMode::Enum::kMostCreative);
    case mojom::blink::AILanguageModelSamplingMode::kSlightlyPredictable:
      return V8LanguageModelSamplingMode(
          V8LanguageModelSamplingMode::Enum::kSlightlyPredictable);
    case mojom::blink::AILanguageModelSamplingMode::kSlightlyCreative:
      return V8LanguageModelSamplingMode(
          V8LanguageModelSamplingMode::Enum::kSlightlyCreative);
  }
  NOTREACHED();
}

mojom::blink::AILanguageModelThinkingEffort ConvertThinkingEffortToMojo(
    V8LanguageModelThinkingEffort effort) {
  switch (effort.AsEnum()) {
    case V8LanguageModelThinkingEffort::Enum::kNone:
      return mojom::blink::AILanguageModelThinkingEffort::kNone;
    case V8LanguageModelThinkingEffort::Enum::kLow:
      return mojom::blink::AILanguageModelThinkingEffort::kLow;
    case V8LanguageModelThinkingEffort::Enum::kMedium:
      return mojom::blink::AILanguageModelThinkingEffort::kMedium;
    case V8LanguageModelThinkingEffort::Enum::kHigh:
      return mojom::blink::AILanguageModelThinkingEffort::kHigh;
  }
  NOTREACHED();
}

V8LanguageModelThinkingEffort ConvertThinkingEffortToV8(
    mojom::blink::AILanguageModelThinkingEffort effort) {
  switch (effort) {
    case mojom::blink::AILanguageModelThinkingEffort::kNone:
      return V8LanguageModelThinkingEffort(
          V8LanguageModelThinkingEffort::Enum::kNone);
    case mojom::blink::AILanguageModelThinkingEffort::kLow:
      return V8LanguageModelThinkingEffort(
          V8LanguageModelThinkingEffort::Enum::kLow);
    case mojom::blink::AILanguageModelThinkingEffort::kMedium:
      return V8LanguageModelThinkingEffort(
          V8LanguageModelThinkingEffort::Enum::kMedium);
    case mojom::blink::AILanguageModelThinkingEffort::kHigh:
      return V8LanguageModelThinkingEffort(
          V8LanguageModelThinkingEffort::Enum::kHigh);
  }
  NOTREACHED();
}

Vector<mojom::blink::AILanguageCodePtr> ToMojoLanguageCodes(
    const Vector<String>& language_codes) {
  Vector<mojom::blink::AILanguageCodePtr> result;
  result.reserve(language_codes.size());
  std::ranges::transform(
      language_codes, std::back_inserter(result),
      [](const String& language_code) {
        return mojom::blink::AILanguageCode::New(language_code);
      });
  return result;
}

Vector<mojom::blink::AILanguageModelExpectedPtr> ToMojoExpectations(
    const HeapVector<Member<LanguageModelExpected>>& expected_inputs) {
  Vector<mojom::blink::AILanguageModelExpectedPtr> result;
  result.reserve(expected_inputs.size());
  std::ranges::transform(
      expected_inputs, std::back_inserter(result),
      [](const Member<LanguageModelExpected>& expected_input) {
        auto value = mojom::blink::AILanguageModelExpected::New();
        value->type = ToMojoInputType(expected_input->type());
        if (expected_input->hasLanguages()) {
          value->languages = ToMojoLanguageCodes(expected_input->languages());
        }
        return value;
      });
  return result;
}

base::expected<mojom::blink::AILanguageModelSamplingParamsPtr,
               SamplingParamsOptionError>
ResolveSamplingParamsOption(const LanguageModelCreateCoreOptions* options,
                            ExecutionContext* execution_context) {
  if (!options || (!options->hasTopK() && !options->hasTemperature())) {
    return nullptr;
  }

  if (options->hasTopK()) {
    Deprecation::CountDeprecation(
        execution_context, mojom::blink::WebFeature::kLanguageModel_TopK);
  }
  if (options->hasTemperature()) {
    Deprecation::CountDeprecation(
        execution_context,
        mojom::blink::WebFeature::kLanguageModel_Temperature);
  }

  if (options->hasSamplingMode() ||
      !RuntimeEnabledFeatures::AIPromptAPILegacyParamsEnabled(
          execution_context)) {
    return nullptr;
  }

  // Both temperature and topK are optional, but must be provided together.
  if (options->hasTopK() != options->hasTemperature()) {
    return base::unexpected(
        SamplingParamsOptionError::kOnlyOneOfTopKAndTemperatureIsProvided);
  }

  // The `topK` value must be greater than 1.
  if (options->topK() < 1) {
    return base::unexpected(SamplingParamsOptionError::kInvalidTopK);
  }

  // The `temperature` value must be greater than 0.
  if (options->temperature() < 0) {
    return base::unexpected(SamplingParamsOptionError::kInvalidTemperature);
  }

  return mojom::blink::AILanguageModelSamplingParams::New(
      options->topK(), options->temperature());
}

mojom::blink::AISummarizerCreateOptionsPtr ToMojoSummarizerCreateOptions(
    const SummarizerCreateOptions* options) {
  return ToMojoSummarizerCreateOptionsImpl(
      options, options->getSharedContextOr(g_empty_string));
}

mojom::blink::AISummarizerCreateOptionsPtr ToMojoSummarizerCreateOptions(
    const SummarizerCreateCoreOptions* core_options) {
  return ToMojoSummarizerCreateOptionsImpl(core_options, g_empty_string);
}

mojom::blink::AIWriterCreateOptionsPtr ToMojoWriterCreateOptions(
    const WriterCreateOptions* options) {
  return ToMojoWriterCreateOptionsImpl(
      options, options->getSharedContextOr(g_empty_string));
}

mojom::blink::AIWriterCreateOptionsPtr ToMojoWriterCreateOptions(
    const WriterCreateCoreOptions* core_options) {
  return ToMojoWriterCreateOptionsImpl(core_options, g_empty_string);
}

mojom::blink::AIRewriterCreateOptionsPtr ToMojoRewriterCreateOptions(
    const RewriterCreateOptions* options) {
  return ToMojoRewriterCreateOptionsImpl(
      options, options->getSharedContextOr(g_empty_string));
}

mojom::blink::AIRewriterCreateOptionsPtr ToMojoRewriterCreateOptions(
    const RewriterCreateCoreOptions* core_options) {
  return ToMojoRewriterCreateOptionsImpl(core_options, g_empty_string);
}

mojom::blink::AIProofreaderCreateOptionsPtr ToMojoProofreaderCreateOptions(
    const ProofreaderCreateOptions* options) {
  return ToMojoProofreaderCreateOptionsImpl(options);
}

mojom::blink::AIProofreaderCreateOptionsPtr ToMojoProofreaderCreateOptions(
    const ProofreaderCreateCoreOptions* core_options) {
  return ToMojoProofreaderCreateOptionsImpl(core_options);
}

std::optional<Vector<String>> ValidateAndCanonicalizeBCP47Languages(
    v8::Isolate* isolate,
    const Vector<String>& languages) {
  Vector<String> canonicalized_languages;
  for (const String& language : languages) {
    // Throws RangeError if `language` is not a valid language tag.
    v8::Maybe<std::string> maybe_canonical_language =
        isolate->ValidateAndCanonicalizeUnicodeLocaleId(language.Ascii());
    if (maybe_canonical_language.IsNothing()) {
      return std::nullopt;
    }

    String canonical_language(maybe_canonical_language.FromJust());

    if (!canonicalized_languages.Contains(canonical_language)) {
      canonicalized_languages.emplace_back(std::move(canonical_language));
    }
  }
  return canonicalized_languages;
}

bool RequiresUserActivation(Availability availability) {
  return availability == Availability::kDownloadable;
}

bool MeetsUserActivationRequirements(LocalDOMWindow* window) {
  LocalFrame* frame = window->GetFrame();
  if (!frame) {
    return false;
  }

  if (base::FeatureList::IsEnabled(kAIRelaxUserActivationReqs)) {
    return frame->HasStickyUserActivation();
  } else {
    return LocalFrame::ConsumeTransientUserActivation(frame);
  }
}

RunOnDestruction::RunOnDestruction(base::OnceClosure callback)
    : callback_(std::move(callback)) {}

RunOnDestruction::~RunOnDestruction() {
  if (!callback_.is_null()) {
    std::move(callback_).Run();
  }
}

void RunOnDestruction::Reset() {
  callback_.Reset();
}

HeapVector<Member<LanguageModelMessageContent>> ConvertMojoToolCallsToMessages(
    ScriptState* script_state,
    const Vector<mojom::blink::ToolCallPtr>& tool_calls,
    ExceptionState& exception_state) {
  HeapVector<Member<LanguageModelMessageContent>> messages;

  // Must be called with active V8 context.
  ScriptState::Scope scope(script_state);
  v8::Isolate* isolate = script_state->GetIsolate();
  v8::Local<v8::Context> context = script_state->GetContext();

  std::unique_ptr<WebV8ValueConverter> converter =
      Platform::Current()->CreateWebV8ValueConverter();

  for (const auto& tc : tool_calls) {
    v8::Local<v8::Value> arguments_v8 =
        converter->ToV8Value(tc->arguments, context);
    if (arguments_v8.IsEmpty()) {
      exception_state.ThrowTypeError(
          "Failed to convert tool call arguments to JavaScript value");
      messages.clear();
      return messages;
    }

    // Create init dictionary for the interface.
    auto* tool_call_init = LanguageModelToolCallInit::Create();
    tool_call_init->setCallId(tc->call_id);
    tool_call_init->setName(tc->name);
    ScriptObject arguments_object(isolate, arguments_v8);
    tool_call_init->setArguments(arguments_object);

    auto* tool_call =
        LanguageModelToolCall::Create(tool_call_init, exception_state);
    if (exception_state.HadException()) {
      // Propagate exception to caller.
      messages.clear();
      return messages;
    }

    if (!tool_call) {
      exception_state.ThrowTypeError("Failed to create tool call object");
      messages.clear();
      return messages;
    }

    auto* content = LanguageModelMessageContent::Create();
    content->setType(V8LanguageModelMessageType(
        V8LanguageModelMessageType::Enum::kToolCall));
    content->setValue(
        MakeGarbageCollected<V8LanguageModelMessageValue>(tool_call));
    messages.push_back(content);
  }

  return messages;
}

bool IsAdScriptInStack(ExecutionContext* execution_context) {
  auto* window = DynamicTo<LocalDOMWindow>(execution_context);
  if (!window || !window->GetFrame()) {
    return false;
  }
  return window->GetFrame()->IsAdScriptInStack();
}

void ReportAiCpuTiming(ExecutionContext* execution_context,
                       bool is_ad_script_in_stack,
                       base::TimeDelta execution_duration) {
  if (execution_duration <= base::TimeDelta()) {
    return;
  }
  auto* window = DynamicTo<LocalDOMWindow>(execution_context);
  if (!window || !window->GetFrame()) {
    return;
  }
  LocalFrame* frame = window->GetFrame();
  frame->Client()->DidChangeCpuTiming(
      execution_duration, (frame->IsAdFrame() || is_ad_script_in_stack)
                              ? execution_duration
                              : base::TimeDelta());
}

}  // namespace blink
