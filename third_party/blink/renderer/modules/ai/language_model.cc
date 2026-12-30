// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/language_model.h"

#include <algorithm>
#include <optional>

#include "base/check.h"
#include "base/containers/fixed_flat_set.h"
#include "base/containers/span.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/metrics_hashes.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/types/expected_macros.h"
#include "base/types/pass_key.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-blink.h"
#include "services/on_device_model/public/cpp/features.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_language_model.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom-blink.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-blink.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_throw_dom_exception.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_create_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_expected.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_message.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_message_content.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_message_type.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_sampling_mode.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_thinking_effort.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_tool_call.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_language_model_message_value.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_language_model_prompt.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_languagemodelmessagecontentsequence_string.h"
#include "third_party/blink/renderer/core/dom/abort_signal.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/fileapi/blob.h"
#include "third_party/blink/renderer/core/fileapi/file_reader_client.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/streams/readable_stream_default_controller.h"
#include "third_party/blink/renderer/core/streams/readable_stream_default_controller_with_script_scope.h"
#include "third_party/blink/renderer/modules/ai/ai_context_observer.h"
#include "third_party/blink/renderer/modules/ai/ai_interface_proxy.h"
#include "third_party/blink/renderer/modules/ai/ai_metrics.h"
#include "third_party/blink/renderer/modules/ai/ai_session_metrics.h"
#include "third_party/blink/renderer/modules/ai/ai_utils.h"
#include "third_party/blink/renderer/modules/ai/exception_helpers.h"
#include "third_party/blink/renderer/modules/ai/feedback_helpers.h"
#include "third_party/blink/renderer/modules/ai/language_model_create_client.h"
#include "third_party/blink/renderer/modules/ai/language_model_prompt_builder.h"
#include "third_party/blink/renderer/modules/ai/model_execution_responder.h"
#include "third_party/blink/renderer/modules/canvas/imagebitmap/image_bitmap_source_util.h"
#include "third_party/blink/renderer/modules/event_target_modules_names.h"
#include "third_party/blink/renderer/modules/webaudio/audio_buffer.h"
#include "third_party/blink/renderer/platform/audio/audio_bus.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/to_blink_string.h"
#include "third_party/blink/renderer/platform/bindings/v8_throw_exception.h"
#include "third_party/blink/renderer/platform/blob/blob_data.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_receiver.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

namespace {

using AILanguageModelPromptContentOrError =
    std::variant<mojom::blink::AILanguageModelPromptContentPtr, DOMException*>;

// Thoughts are only valid as an output of a session with thinking enabled.
// Throws a TypeError and returns false otherwise.
bool ValidateExpectedThoughts(const ExecutionContext* execution_context,
                              const LanguageModelCreateCoreOptions* options,
                              ExceptionState& exception_state) {
  auto has_thought = [](const auto& expected_list) {
    return std::ranges::any_of(expected_list, [](const auto& expected) {
      return expected->type() == V8LanguageModelMessageType::Enum::kThought;
    });
  };
  if (options->hasExpectedInputs() && has_thought(options->expectedInputs())) {
    exception_state.ThrowTypeError(
        "\"thought\" is not a valid expectedInputs type.");
    return false;
  }
  if (!options->hasExpectedOutputs() ||
      !has_thought(options->expectedOutputs())) {
    return true;
  }
  // The bindings ignore `thinkingEffort` if the feature is off, so don't
  // mention it in the error.
  if (!RuntimeEnabledFeatures::AIPromptAPIThinkingModeEnabled(
          execution_context)) {
    exception_state.ThrowTypeError(
        "\"thought\" is not a valid expectedOutputs type.");
    return false;
  }
  if (!options->hasThinkingEffort() ||
      options->thinkingEffort() == V8LanguageModelThinkingEffort::Enum::kNone) {
    exception_state.ThrowTypeError(
        "\"thought\" in expectedOutputs requires a thinkingEffort other than "
        "\"none\".");
    return false;
  }
  return true;
}

bool ValidateAndCanonicalizeExpectedInputLanguages(
    v8::Isolate* isolate,
    LanguageModelCreateCoreOptions* options) {
  // Store the change intents, then apply them after everything is validated.
  std::vector<std::tuple<LanguageModelExpected*, Vector<String>>> mutations;
  for (auto& expected : options->getExpectedInputsOr({})) {
    mutations.emplace_back(expected.Get(), Vector<String>());
  }
  for (auto& expected : options->getExpectedOutputsOr({})) {
    mutations.emplace_back(expected.Get(), Vector<String>());
  }
  // Validate and canonicalize the languages.
  for (auto& [original, mutation] : mutations) {
    if (!original->hasLanguages()) {
      continue;
    }
    std::optional<Vector<String>> canonical =
        ValidateAndCanonicalizeBCP47Languages(isolate, original->languages());
    if (!canonical.has_value()) {
      return false;
    }
    mutation = *std::move(canonical);
  }
  // Mutate the original input.
  for (const auto& [original, canonical] : mutations) {
    original->setLanguages(canonical);
  }
  return true;
}

void RejectResolver(ScriptPromiseResolverBase* resolver,
                    const ScriptValue& value) {
  resolver->Reject(value);
}

// Logs (mojo converted) prompt message metrics.
void LogPromptMessageMetrics(
    ExecutionContext* execution_context,
    const Vector<mojom::blink::AILanguageModelPromptPtr>& prompts) {
  bool has_prefix = false;
  for (const auto& prompt : prompts) {
    if (prompt->is_prefix) {
      has_prefix = true;
    }
    std::string prefix =
        base::StrCat({AIMetrics::GetAIAPIUsageMetricName(
                          AIMetrics::AISessionType::kLanguageModel),
                      ".Messages"});
    base::UmaHistogramEnumeration(
        base::StrCat({prefix, ".Role"}),
        AIMetrics::ToLanguageModelInputRole(prompt->role));
    for (const auto& content : prompt->content) {
      base::UmaHistogramEnumeration(
          base::StrCat({prefix, ".Type"}),
          AIMetrics::ToLanguageModelInputType(content->which()));
      if (content->is_text()) {
        base::UmaHistogramCounts1M(
            base::StrCat({prefix, ".Text.Length"}),
            static_cast<int>(content->get_text().length()));
      }
    }
  }
  if (has_prefix && execution_context) {
    UseCounter::Count(execution_context,
                      WebFeature::kLanguageModel_Prompt_Prefix);
  }
}

// Logs create option metrics.
void LogCreateOptionMetrics(
    const LanguageModelCreateCoreOptions& create_options,
    const std::string& function_name) {
  std::string prefix =
      base::StrCat({AIMetrics::GetAIAPIUsageMetricName(
                        AIMetrics::AISessionType::kLanguageModel),
                    ".", function_name});

  AIMetrics::LanguageModelCreateOptionsType options_type =
      AIMetrics::LanguageModelCreateOptionsType::kNoParams;
  if (create_options.hasSamplingMode()) {
    options_type = AIMetrics::LanguageModelCreateOptionsType::kSamplingMode;
  } else if (create_options.hasTopK() || create_options.hasTemperature()) {
    options_type = AIMetrics::LanguageModelCreateOptionsType::kRawParams;
  }
  base::UmaHistogramEnumeration(base::StrCat({prefix, ".OptionsType"}),
                                options_type);

  // TODO(crbug.com/496663356): Only log when params are supported, not ignored?
  if (create_options.hasTopK()) {
    base::UmaHistogramCounts1000(base::StrCat({prefix, ".TopK"}),
                                 static_cast<int>(create_options.topK()));
  }
  // TODO(crbug.com/496663356): Only log when params are supported, not ignored?
  if (create_options.hasTemperature()) {
    // Temperature is generally in the range of [0.0,2.0].
    base::UmaHistogramCustomCounts(
        base::StrCat({prefix, ".TemperatureX1000"}),
        static_cast<int>(create_options.temperature() * 1000.0f), 1, 2000, 200);
  }

  if (create_options.hasSamplingMode()) {
    base::UmaHistogramEnumeration(
        base::StrCat({prefix, ".SamplingMode"}),
        ConvertSamplingModeToMojo(create_options.samplingMode()));
  }
  if (create_options.hasThinkingEffort()) {
    base::UmaHistogramEnumeration(
        base::StrCat({prefix, ".ThinkingEffort"}),
        ConvertThinkingEffortToMojo(create_options.thinkingEffort()));
  }
  // Logs metrics for a list of expected inputs or outputs.
  auto log_expected_metrics =
      [&](const std::string& expected_type,
          const HeapVector<Member<LanguageModelExpected>>& expected_inputs) {
        for (const auto& input : expected_inputs) {
          if (input->hasType()) {
            base::UmaHistogramEnumeration(
                base::StrCat({prefix, ".", expected_type, ".Type"}),
                AIMetrics::ToLanguageModelInputType(input->type().AsEnum()));
          }
          for (const auto& lang : input->getLanguagesOr(Vector<String>())) {
            base::UmaHistogramSparse(
                base::StrCat({prefix, ".", expected_type, ".Language"}),
                static_cast<base::HistogramBase::Sample32>(
                    base::HashMetricName(lang.Ascii())));
          }
        }
      };

  // LINT.IfChange(LanguageModelExpectedInputOrOutput)
  if (create_options.hasExpectedInputs()) {
    log_expected_metrics("ExpectedInputs", create_options.expectedInputs());
  }
  if (create_options.hasExpectedOutputs()) {
    log_expected_metrics("ExpectedOutputs", create_options.expectedOutputs());
  }
  // LINT.ThenChange(//tools/metrics/histograms/metadata/ai/histograms.xml:LanguageModelExpectedInputOrOutput)
}

class CloneLanguageModelClient
    : public GarbageCollected<CloneLanguageModelClient>,
      public mojom::blink::AIManagerCreateLanguageModelClient,
      public AIContextObserver<LanguageModel> {
 public:
  CloneLanguageModelClient(ScriptState* script_state,
                           LanguageModel* language_model,
                           ScriptPromiseResolver<LanguageModel>* resolver,
                           AbortSignal* signal,
                           base::PassKey<LanguageModel>)
      : AIContextObserver(script_state, language_model, resolver, signal),
        language_model_(language_model),
        receiver_(this, language_model->GetExecutionContext()) {
    mojo::PendingRemote<mojom::blink::AIManagerCreateLanguageModelClient>
        client_remote;
    receiver_.Bind(client_remote.InitWithNewPipeAndPassReceiver(),
                   language_model->GetTaskRunner());
    receiver_.set_disconnect_handler(
        BindOnce(&CloneLanguageModelClient::OnConnectionError,
                 WrapWeakPersistent(this)));
    language_model_->GetAILanguageModelRemote()->Fork(std::move(client_remote));
  }
  ~CloneLanguageModelClient() override = default;

  CloneLanguageModelClient(const CloneLanguageModelClient&) = delete;
  CloneLanguageModelClient& operator=(const CloneLanguageModelClient&) = delete;

  void Trace(Visitor* visitor) const override {
    AIContextObserver::Trace(visitor);
    visitor->Trace(language_model_);
    visitor->Trace(receiver_);
  }

  // mojom::blink::AIManagerCreateLanguageModelClient implementation.
  void OnResult(
      mojo::PendingRemote<mojom::blink::AILanguageModel> language_model_remote,
      mojom::blink::AILanguageModelInstanceInfoPtr info) override {
    if (!GetResolver()) {
      return;
    }

    CHECK(info);
    if (language_model_->samplingMode().has_value()) {
      info->sampling_mode =
          ConvertSamplingModeToMojo(*language_model_->samplingMode());
    }
    if (!info->thinking_effort) {
      info->thinking_effort =
          ConvertThinkingEffortToMojo(language_model_->thinkingEffort());
    }
    LanguageModel* cloned_language_model = MakeGarbageCollected<LanguageModel>(
        language_model_->GetExecutionContext(),
        std::move(language_model_remote), language_model_->GetTaskRunner(),
        std::move(info), language_model_->has_context());
    GetResolver()->Resolve(cloned_language_model);
    Cleanup();
  }

  void OnError(mojom::blink::AIManagerCreateClientError error,
               mojom::blink::QuotaErrorInfoPtr quota_error_info) override {
    if (!GetResolver()) {
      return;
    }

    GetResolver()->RejectWithDOMException(
        DOMExceptionCode::kInvalidStateError,
        kExceptionMessageUnableToCloneSession);
    Cleanup();
  }

  void OnConnectionError() {
    OnError(mojom::blink::AIManagerCreateClientError::kUnableToCreateSession,
            /*quota_error_info=*/nullptr);
  }

  void ResetReceiver() override { receiver_.reset(); }

 private:
  Member<LanguageModel> language_model_;
  HeapMojoReceiver<mojom::blink::AIManagerCreateLanguageModelClient,
                   CloneLanguageModelClient>
      receiver_;
};

class AppendClient : public GarbageCollected<AppendClient>,
                     public mojom::blink::ModelStreamingResponder,
                     public AIContextObserver<IDLUndefined> {
 public:
  AppendClient(
      ScriptState* script_state,
      LanguageModel* language_model,
      ScriptPromiseResolver<IDLUndefined>* resolver,
      Vector<mojom::blink::AILanguageModelPromptPtr> prompts,
      AbortSignal* signal,
      base::OnceCallback<void(mojom::blink::ModelExecutionContextInfoPtr)>
          complete_callback,
      base::RepeatingClosure overflow_callback,
      bool is_ad_script_in_stack)
      : AIContextObserver(script_state, language_model, resolver, signal),
        language_model_(language_model),
        complete_callback_(std::move(complete_callback)),
        overflow_callback_(overflow_callback),
        receiver_(this, language_model->GetExecutionContext()),
        is_ad_script_in_stack_(is_ad_script_in_stack) {
    mojo::PendingRemote<mojom::blink::ModelStreamingResponder> client_remote;
    receiver_.Bind(client_remote.InitWithNewPipeAndPassReceiver(),
                   language_model->GetTaskRunner());
    receiver_.set_disconnect_handler(
        BindOnce(&AppendClient::OnConnectionError, WrapWeakPersistent(this)));
    language_model_->GetAILanguageModelRemote()->Append(
        std::move(prompts), std::move(client_remote));
  }
  ~AppendClient() override = default;

  AppendClient(const AppendClient&) = delete;
  AppendClient& operator=(const AppendClient&) = delete;

  // Helper function to make MeasureInputUsageClient with no return type.
  static void Create(
      ScriptState* script_state,
      LanguageModel* language_model,
      ScriptPromiseResolver<IDLUndefined>* resolver,
      AbortSignal* signal,
      base::OnceCallback<void(mojom::blink::ModelExecutionContextInfoPtr)>
          complete_callback,
      base::RepeatingClosure overflow_callback,
      bool is_ad_script_in_stack,
      Vector<mojom::blink::AILanguageModelPromptPtr> input) {
    if (!language_model->GetAILanguageModelRemote()) {
      resolver->Reject(CreateSessionDestroyedException());
      return;
    }
    LogPromptMessageMetrics(ExecutionContext::From(script_state), input);
    MakeGarbageCollected<AppendClient>(
        std::move(script_state), std::move(language_model), std::move(resolver),
        std::move(input), std::move(signal), std::move(complete_callback),
        std::move(overflow_callback), is_ad_script_in_stack);
  }

  void Trace(Visitor* visitor) const override {
    AIContextObserver::Trace(visitor);
    visitor->Trace(language_model_);
    visitor->Trace(receiver_);
  }

  // mojom::blink::ModelStreamingResponder implementation.
  void OnCompletion(
      mojom::blink::ModelExecutionContextInfoPtr context_info) override {
    if (!GetResolver()) {
      return;
    }

    if (complete_callback_) {
      std::move(complete_callback_).Run(std::move(context_info));
    }

    GetResolver()->Resolve();
    Cleanup();
  }

  void OnError(ModelStreamingResponseStatus status,
               mojom::blink::QuotaErrorInfoPtr quota_error_info) override {
    if (GetResolver()) {
      GetResolver()->Reject(ConvertModelStreamingResponseErrorToDOMException(
          status, std::move(quota_error_info)));
    }
    Cleanup();
  }

  void OnConnectionError() {
    OnError(ModelStreamingResponseStatus::kErrorSessionDestroyed,
            /*quota_error_info=*/nullptr);
  }

  void OnStreaming(const String& text) override {
    NOTREACHED() << "Append() should not invoke `OnStreaming()`";
  }

  void OnStreamingThought(const String& text) override {
    NOTREACHED() << "Append() should not invoke `OnStreamingThought()`";
  }

  void OnToolCalls(Vector<mojom::blink::ToolCallPtr> tool_calls) override {
    NOTREACHED() << "Append() should not invoke `OnToolCalls()`";
  }

  void OnContextOverflow() override {
    if (overflow_callback_) {
      overflow_callback_.Run();
    }
  }

  void OnExecutionDuration(base::TimeDelta execution_duration) override {
    ReportAiCpuTiming(language_model_->GetExecutionContext(),
                      is_ad_script_in_stack_, execution_duration);
  }

  void ResetReceiver() override { receiver_.reset(); }

 private:
  Member<LanguageModel> language_model_;
  base::OnceCallback<void(mojom::blink::ModelExecutionContextInfoPtr)>
      complete_callback_;
  base::RepeatingClosure overflow_callback_;
  HeapMojoReceiver<mojom::blink::ModelStreamingResponder, AppendClient>
      receiver_;
  const bool is_ad_script_in_stack_;
};

// Parses `constraint` from `options` if available. On success or if no
// constraint is present returns true, returns false and throws an exception on
// failure.
bool ParseConstraint(
    ScriptState* script_state,
    const LanguageModelPromptOptions* options,
    ExceptionState& exception_state,
    on_device_model::mojom::blink::ResponseConstraintPtr& constraint) {
  if (!options->hasResponseConstraint()) {
    return true;
  }

  if (!RuntimeEnabledFeatures::AIPromptAPIStructuredOutputEnabled(
          ExecutionContext::From(script_state))) {
    exception_state.ThrowDOMException(DOMExceptionCode::kNotSupportedError,
                                      "responseConstraint is not supported");
    return false;
  }

  v8::Local<v8::Object> value = options->responseConstraint().V8Object();
  if (value->IsRegExp()) {
    constraint = on_device_model::mojom::blink::ResponseConstraint::NewRegex(
        ToBlinkString<String>(script_state->GetIsolate(),
                              value.As<v8::RegExp>()->GetSource(),
                              ExternalMode::kDoNotExternalize));
  } else if (value->IsObject()) {
    String stringified_schema = ValidateAndStringifyObject(
        options->responseConstraint(), script_state, exception_state);
    if (!stringified_schema) {
      // ValidateAndStringifyObject throws an exception when it returns
      // a null string.
      return false;
    }
    constraint =
        on_device_model::mojom::blink::ResponseConstraint::NewJsonSchema(
            stringified_schema);
  } else {
    exception_state.ThrowTypeError("Constraint type is not supported");
    return false;
  }
  return true;
}

// Gets the stringified schema that should be used to append to the prompt.
// Returns an empty string if no schema should be added to the prompt.
String GetSchemaForInput(
    const on_device_model::mojom::blink::ResponseConstraintPtr& constraint,
    const LanguageModelPromptOptions* options) {
  if (options->omitResponseConstraintInput() || !constraint ||
      !constraint->is_json_schema()) {
    return "";
  }
  return constraint->get_json_schema();
}

void RecordInputConversionFailure(base::WeakPtr<AIFirstChunkRecorder> recorder,
                                  const AbortSignal* signal) {
  if (!recorder) {
    return;
  }
  recorder->RecordFailure(
      (signal && signal->aborted())
          ? AISessionFirstChunkResult::kAbortedOrContextDestroyed
          : AISessionFirstChunkResult::kErrorInvalidRequest);
}

}  // namespace

// Tool calls accumulated for a single prompt() call and owned by its responder
// callbacks so failed, aborted, or overlapping requests cannot leak tool calls
// across turns.
class LanguageModelPromptToolCalls final
    : public GarbageCollected<LanguageModelPromptToolCalls> {
 public:
  void OnToolCalls(Vector<mojom::blink::ToolCallPtr> tool_calls) {
    for (auto& tool_call : tool_calls) {
      tool_calls_.push_back(std::move(tool_call));
    }
  }

  const Vector<mojom::blink::ToolCallPtr>& tool_calls() const {
    return tool_calls_;
  }

  void Trace(Visitor*) const {}

 private:
  Vector<mojom::blink::ToolCallPtr> tool_calls_;
};

// static
mojom::blink::AILanguageModelPromptRole LanguageModel::ConvertRoleToMojo(
    V8LanguageModelMessageRole role) {
  switch (role.AsEnum()) {
    case V8LanguageModelMessageRole::Enum::kSystem:
      return mojom::blink::AILanguageModelPromptRole::kSystem;
    case V8LanguageModelMessageRole::Enum::kUser:
      return mojom::blink::AILanguageModelPromptRole::kUser;
    case V8LanguageModelMessageRole::Enum::kAssistant:
      return mojom::blink::AILanguageModelPromptRole::kAssistant;
  }
  NOTREACHED();
}

LanguageModel::LanguageModel(
    ExecutionContext* execution_context,
    mojo::PendingRemote<mojom::blink::AILanguageModel> pending_remote,
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    blink::mojom::blink::AILanguageModelInstanceInfoPtr info,
    bool has_context,
    AISessionStartState session_start_state)
    : ExecutionContextClient(execution_context),
      task_runner_(task_runner),
      language_model_remote_(execution_context),
      info_(std::move(info)),
      has_context_(has_context),
      first_chunk_tracker_(AIMetrics::AISessionType::kLanguageModel,
                           session_start_state) {
  CHECK(info_);
  language_model_remote_.Bind(std::move(pending_remote), task_runner);
}

void LanguageModel::MaybeWarnNonBalancedSamplingForThinking() const {
  if (thinkingEffort().AsEnum() == V8LanguageModelThinkingEffort::Enum::kNone ||
      info_->sampling_mode ==
          mojom::blink::AILanguageModelSamplingMode::kBalanced) {
    return;
  }
  if (ExecutionContext* execution_context = GetExecutionContext()) {
    execution_context->AddConsoleMessage(
        mojom::blink::ConsoleMessageSource::kJavaScript,
        mojom::blink::ConsoleMessageLevel::kWarning,
        "Thinking mode works best with the default (\"balanced\") sampling "
        "configuration. Using custom sampling options may degrade reasoning "
        "quality.");
  }
}

void LanguageModel::Trace(Visitor* visitor) const {
  EventTarget::Trace(visitor);
  ExecutionContextClient::Trace(visitor);
  visitor->Trace(language_model_remote_);
}

const AtomicString& LanguageModel::InterfaceName() const {
  return event_target_names::kAILanguageModel;
}

ExecutionContext* LanguageModel::GetExecutionContext() const {
  return ExecutionContextClient::GetExecutionContext();
}

// static
ScriptPromise<LanguageModel> LanguageModel::create(
    ScriptState* script_state,
    LanguageModelCreateOptions* options,
    ExceptionState& exception_state) {
  MaybeRequestFeedback(script_state, AIMetrics::AISessionType::kLanguageModel);
  if (!script_state->ContextIsValid()) {
    ThrowInvalidContextException(exception_state);
    return EmptyPromise();
  }

  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  if (!ValidateExpectedThoughts(execution_context, options, exception_state) ||
      !ValidateAndCanonicalizeExpectedInputLanguages(script_state->GetIsolate(),
                                                     options)) {
    AISessionCreateRecorder::RecordImmediateFailure(
        AIMetrics::AISessionType::kLanguageModel,
        AISessionCreateResult::kInvalidOptions);
    return EmptyPromise();
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<LanguageModel>>(script_state);
  auto promise = resolver->Promise();

  // Block access if the Permission Policy is not enabled.
  if (!execution_context->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kLanguageModel)) {
    AISessionCreateRecorder::RecordImmediateFailure(
        AIMetrics::AISessionType::kLanguageModel,
        AISessionCreateResult::kPermissionsPolicyBlocked);
    resolver->Reject(MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kNotAllowedError, kExceptionMessagePermissionPolicy));
    return promise;
  }

  LogCreateOptionMetrics(*options, "create");
  if (options->hasTemperature()) {
    UseCounter::Count(execution_context,
                      WebFeature::kLanguageModel_Create_Temperature);
  }
  if (options->hasTopK()) {
    UseCounter::Count(execution_context,
                      WebFeature::kLanguageModel_Create_TopK);
  }
  if (options->hasThinkingEffort()) {
    UseCounter::Count(execution_context,
                      WebFeature::kLanguageModel_Create_ThinkingEffort);
  }
  HeapMojoRemote<mojom::blink::AIManager>& ai_manager_remote =
      AIInterfaceProxy::GetAIManagerRemote(execution_context);
  if (!ai_manager_remote.is_connected()) {
    AISessionCreateRecorder::RecordImmediateFailure(
        AIMetrics::AISessionType::kLanguageModel,
        AISessionCreateResult::kUnavailableServiceCrashedOrNotRunning);
    RejectPromiseWithInternalError(resolver);
    return promise;
  }

  CHECK(options);

  AbortSignal* signal = options->getSignalOr(nullptr);
  if (signal && signal->aborted()) {
    AISessionCreateRecorder::RecordImmediateFailure(
        AIMetrics::AISessionType::kLanguageModel,
        AISessionCreateResult::kAbortedOrContextDestroyed);
    resolver->Reject(signal->reason(script_state));
    return promise;
  }

  std::optional<mojom::blink::AILanguageModelSamplingMode> sampling_mode;
  if (options->hasSamplingMode()) {
    sampling_mode = ConvertSamplingModeToMojo(options->samplingMode());
  }

  auto sampling_params_or_exception =
      ResolveSamplingParamsOption(options, execution_context);
  if (!sampling_params_or_exception.has_value()) {
    AISessionCreateRecorder::RecordImmediateFailure(
        AIMetrics::AISessionType::kLanguageModel,
        AISessionCreateResult::kInvalidOptions);
    switch (sampling_params_or_exception.error()) {
      case SamplingParamsOptionError::kOnlyOneOfTopKAndTemperatureIsProvided:
        resolver->Reject(DOMException::Create(
            kExceptionMessageInvalidTemperatureAndTopKFormat,
            DOMException::GetErrorName(DOMExceptionCode::kNotSupportedError)));
        break;
      case SamplingParamsOptionError::kInvalidTopK:
        resolver->RejectWithRangeError(kExceptionMessageInvalidTopK);
        break;
      case SamplingParamsOptionError::kInvalidTemperature:
        resolver->RejectWithRangeError(kExceptionMessageInvalidTemperature);
        break;
    }
    return promise;
  }

  auto sampling_params = std::move(sampling_params_or_exception.value());
  // Also default to `"balanced"` when Thinking Mode is enabled alone so
  // sessions created with default sampling use the calibrated preset and do
  // not trigger `MaybeWarnNonBalancedSamplingForThinking()`.
  if (!sampling_mode.has_value() && !sampling_params &&
      (RuntimeEnabledFeatures::AIPromptAPIParamsEnabled(execution_context) ||
       RuntimeEnabledFeatures::AIPromptAPIThinkingModeEnabled(
           execution_context))) {
    sampling_mode = mojom::blink::AILanguageModelSamplingMode::kBalanced;
  }

  MakeGarbageCollected<LanguageModelCreateClient>(
      resolver, options, std::move(sampling_params), sampling_mode);
  return promise;
}

// static
ScriptPromise<V8Availability> LanguageModel::availability(
    ScriptState* script_state,
    LanguageModelCreateCoreOptions* options,
    ExceptionState& exception_state) {
  if (!script_state->ContextIsValid()) {
    ThrowInvalidContextException(exception_state);
    return EmptyPromise();
  }

  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  if (!ValidateExpectedThoughts(execution_context, options, exception_state) ||
      !ValidateAndCanonicalizeExpectedInputLanguages(script_state->GetIsolate(),
                                                     options)) {
    return EmptyPromise();
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<V8Availability>>(script_state);
  auto promise = resolver->Promise();

  // Return unavailable if the Permission Policy is not enabled.
  if (!execution_context->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kLanguageModel)) {
    resolver->Resolve(AvailabilityToV8(Availability::kUnavailable));
    return promise;
  }

  LogCreateOptionMetrics(*options, "availability");

  auto sampling_params_or_exception =
      ResolveSamplingParamsOption(options, execution_context);
  if (!sampling_params_or_exception.has_value()) {
    resolver->Resolve(AvailabilityToV8(Availability::kUnavailable));
    return promise;
  }

  ExecuteAvailability(
      AIInterfaceProxy::GetAIManagerRemote(
          ExecutionContext::From(script_state)),
      std::move(options), std::move(sampling_params_or_exception.value()),
      BindOnce(
          [](ScriptPromiseResolver<V8Availability>* resolver,
             mojom::blink::ModelAvailabilityCheckResult result) {
            Availability availability = HandleModelAvailabilityCheckResult(
                resolver->GetExecutionContext(),
                AIMetrics::AISessionType::kLanguageModel, result);
            resolver->Resolve(AvailabilityToV8(availability));
          },
          WrapPersistent(resolver)));
  return promise;
}

// static
void LanguageModel::ExecuteAvailability(
    HeapMojoRemote<mojom::blink::AIManager>& ai_manager_remote,
    const LanguageModelCreateCoreOptions* options,
    mojom::blink::AILanguageModelSamplingParamsPtr resolved_sampling_params,
    base::OnceCallback<void(mojom::blink::ModelAvailabilityCheckResult)>
        callback) {
  Vector<mojom::blink::AILanguageModelExpectedPtr> expected_in, expected_out;
  if (options && options->hasExpectedInputs()) {
    expected_in = ToMojoExpectations(options->expectedInputs());
  }
  if (options && options->hasExpectedOutputs()) {
    expected_out = ToMojoExpectations(options->expectedOutputs());
  }

  Vector<mojom::blink::AILanguageModelPromptPtr> initial_prompts;
  Vector<mojom::blink::AILanguageModelToolDeclarationPtr> tools;
  std::optional<mojom::blink::AILanguageModelSamplingMode> sampling_mode;
  if (options && options->hasSamplingMode()) {
    sampling_mode = ConvertSamplingModeToMojo(options->samplingMode());
  }
  std::optional<mojom::blink::AILanguageModelThinkingEffort> thinking_effort;
  if (options && options->hasThinkingEffort()) {
    thinking_effort = ConvertThinkingEffortToMojo(options->thinkingEffort());
  }

  ai_manager_remote->CanCreateLanguageModel(
      mojom::blink::AILanguageModelCreateOptions::New(
          std::move(resolved_sampling_params), std::move(initial_prompts),
          std::move(expected_in), std::move(expected_out), std::move(tools),
          sampling_mode, thinking_effort),
      std::move(callback));
}

// static
ScriptPromise<IDLNullable<LanguageModelParams>> LanguageModel::params(
    ScriptState* script_state,
    ExceptionState& exception_state) {
  if (!script_state->ContextIsValid()) {
    ThrowInvalidContextException(exception_state);
    return EmptyPromise();
  }

  auto* resolver = MakeGarbageCollected<
      ScriptPromiseResolver<IDLNullable<LanguageModelParams>>>(script_state);
  auto promise = resolver->Promise();

  HeapMojoRemote<mojom::blink::AIManager>& ai_manager_remote =
      AIInterfaceProxy::GetAIManagerRemote(
          ExecutionContext::From(script_state));
  ai_manager_remote->GetLanguageModelParams(BindOnce(
      [](ScriptPromiseResolver<IDLNullable<LanguageModelParams>>* resolver,
         mojom::blink::AILanguageModelParamsPtr language_model_params) {
        if (!language_model_params) {
          resolver->Resolve(nullptr);
          return;
        }
        auto* params = MakeGarbageCollected<LanguageModelParams>(
            language_model_params->default_sampling_params->top_k,
            language_model_params->max_sampling_params->top_k,
            language_model_params->default_sampling_params->temperature,
            language_model_params->max_sampling_params->temperature);
        resolver->Resolve(params);
      },
      WrapPersistent(resolver)));
  return promise;
}

ScriptPromise<V8LanguageModelPromptResult> LanguageModel::prompt(
    ScriptState* script_state,
    const V8LanguageModelPrompt* input,
    const LanguageModelPromptOptions* options,
    ExceptionState& exception_state) {
  std::optional<ValidatedPromptInput> validated_input =
      ValidateAndProcessPromptInput(script_state, input, options,
                                    exception_state);
  if (!validated_input.has_value()) {
    return EmptyPromise();
  }
  auto [processed_constraint, first_chunk_recorder, error] =
      std::move(*validated_input);
  if (!error.IsEmpty()) {
    return ScriptPromise<V8LanguageModelPromptResult>::Reject(script_state,
                                                              error);
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<V8LanguageModelPromptResult>>(
          script_state);
  auto promise = resolver->Promise();

  std::optional<mojom::blink::AILanguageModelThinkingEffort> thinking_effort;
  if (options->hasThinkingEffort()) {
    thinking_effort = ConvertThinkingEffortToMojo(options->thinkingEffort());
  }

  LanguageModelPromptToolCalls* prompt_tool_calls = nullptr;
  base::RepeatingCallback<void(Vector<mojom::blink::ToolCallPtr>)>
      tool_call_callback;
  if (info_ && info_->output_types &&
      info_->output_types->Contains(
          mojom::blink::AILanguageModelPromptType::kToolCall)) {
    prompt_tool_calls = MakeGarbageCollected<LanguageModelPromptToolCalls>();
    tool_call_callback =
        BindRepeating(&LanguageModelPromptToolCalls::OnToolCalls,
                      WrapPersistent(prompt_tool_calls));
  }

  // Use WrapPersistent() to make sure LanguageModel and per-request state are
  // not garbage collected during the response.
  base::WeakPtr<AIFirstChunkRecorder> first_chunk_recorder_weak =
      first_chunk_recorder ? first_chunk_recorder->GetWeakPtr() : nullptr;
  auto pending_remote = CreateModelExecutionResponder(
      script_state, options->getSignalOr(nullptr), task_runner_,
      AIMetrics::AISessionType::kLanguageModel,
      BindOnce(&LanguageModel::ResolvePromiseOnComplete, WrapPersistent(this),
               WrapPersistent(resolver), WrapPersistent(prompt_tool_calls)),
      std::move(tool_call_callback),
      BindRepeating(&LanguageModel::OnContextOverflow, WrapPersistent(this)),
      BindOnce(&RejectPromiseOnError<V8LanguageModelPromptResult>,
               WrapPersistent(resolver)),
      BindOnce(&RejectPromiseOnAbort<V8LanguageModelPromptResult>,
               WrapPersistent(resolver),
               WrapPersistent(options->getSignalOr(nullptr)),
               WrapPersistent(script_state)),
      IsAdScriptInStack(GetExecutionContext()),
      std::move(first_chunk_recorder));

  String json_schema = GetSchemaForInput(processed_constraint, options);
  ConvertPromptInputsToMojo(
      script_state, options->getSignalOr(nullptr), input, info_, json_schema,
      blink::BindOnce(&LanguageModel::ExecutePrompt, WrapPersistent(this),
                      WrapPersistent(script_state), WrapPersistent(resolver),
                      std::move(processed_constraint),
                      std::move(pending_remote), thinking_effort,
                      first_chunk_recorder_weak),
      blink::BindOnce(
          [](ScriptPromiseResolverBase* resolver, AbortSignal* signal,
             base::WeakPtr<AIFirstChunkRecorder> recorder,
             const ScriptValue& value) {
            RecordInputConversionFailure(std::move(recorder), signal);
            RejectResolver(resolver, value);
          },
          WrapPersistent(resolver),
          WrapPersistent(options->getSignalOr(nullptr)),
          first_chunk_recorder_weak));
  return promise;
}

ReadableStream* LanguageModel::promptStreaming(
    ScriptState* script_state,
    const V8LanguageModelPrompt* input,
    const LanguageModelPromptOptions* options,
    ExceptionState& exception_state) {
  std::optional<ValidatedPromptInput> validated_input =
      ValidateAndProcessPromptInput(script_state, input, options,
                                    exception_state);
  if (!validated_input.has_value()) {
    return nullptr;
  }
  auto [processed_constraint, first_chunk_recorder, error] =
      std::move(*validated_input);
  if (!error.IsEmpty()) {
    return CreateErrorReadableStream(script_state, error);
  }

  std::optional<mojom::blink::AILanguageModelThinkingEffort> thinking_effort;
  if (options->hasThinkingEffort()) {
    thinking_effort = ConvertThinkingEffortToMojo(options->thinkingEffort());
  }

  // Use WrapPersistent() to make sure LanguageModel is not garbage collected
  // during the response.
  base::WeakPtr<AIFirstChunkRecorder> first_chunk_recorder_weak =
      first_chunk_recorder ? first_chunk_recorder->GetWeakPtr() : nullptr;
  auto [stream, remote] = CreateModelExecutionStreamingResponder(
      script_state, options->getSignalOr(nullptr), task_runner_,
      AIMetrics::AISessionType::kLanguageModel,
      BindOnce(&LanguageModel::OnResponseComplete, WrapPersistent(this)),
      BindRepeating(&LanguageModel::OnContextOverflow, WrapPersistent(this)),
      IsAdScriptInStack(GetExecutionContext()),
      std::move(first_chunk_recorder));

  String json_schema = GetSchemaForInput(processed_constraint, options);
  ConvertPromptInputsToMojo(
      script_state, options->getSignalOr(nullptr), input, info_, json_schema,
      blink::BindOnce(&LanguageModel::ExecutePrompt, WrapPersistent(this),
                      WrapPersistent(script_state), WrapPersistent(stream),
                      std::move(processed_constraint), std::move(remote),
                      thinking_effort, first_chunk_recorder_weak),
      blink::BindOnce(
          [](ReadableStream* readable_stream, ScriptState* script_state,
             AbortSignal* signal, base::WeakPtr<AIFirstChunkRecorder> recorder,
             const ScriptValue& error) {
            RecordInputConversionFailure(std::move(recorder), signal);
            ReadableStreamController* controller =
                readable_stream->GetController();
            // TODO(crbug.com/414906618): Make this more elegant (i.e.
            // crrev.com/c/6528669).
            CHECK(controller->IsDefaultController());
            MakeGarbageCollected<
                ReadableStreamDefaultControllerWithScriptScope>(
                script_state, To<ReadableStreamDefaultController>(controller))
                ->Error(error.V8ValueFor(script_state));
          },
          WrapPersistent(stream), WrapPersistent(script_state),
          WrapPersistent(options->getSignalOr(nullptr)),
          first_chunk_recorder_weak));

  return stream;
}

void LanguageModel::ExecutePrompt(
    ScriptState* script_state,
    ResolverOrStream resolver_or_stream,
    on_device_model::mojom::blink::ResponseConstraintPtr constraint,
    mojo::PendingRemote<mojom::blink::ModelStreamingResponder>
        pending_responder,
    std::optional<mojom::blink::AILanguageModelThinkingEffort> thinking_effort,
    base::WeakPtr<AIFirstChunkRecorder> first_chunk_recorder,
    Vector<mojom::blink::AILanguageModelPromptPtr> prompts) {
  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  LogPromptMessageMetrics(execution_context, prompts);
  if (constraint) {
    UseCounter::Count(execution_context,
                      WebFeature::kLanguageModel_Prompt_ResponseConstraint);
  }
  if (thinking_effort.has_value()) {
    UseCounter::Count(execution_context,
                      WebFeature::kLanguageModel_Prompt_ThinkingEffort);
  }
  if (!language_model_remote_) {
    if (first_chunk_recorder) {
      first_chunk_recorder->RecordFailure(
          AISessionFirstChunkResult::kSessionDestroyedOrServiceCrashed);
    }
    if (std::holds_alternative<ScriptPromiseResolverBase*>(
            resolver_or_stream)) {
      ScriptPromiseResolverBase* resolver =
          std::get<ScriptPromiseResolverBase*>(resolver_or_stream);
      resolver->Reject(CreateSessionDestroyedException());
      return;
    }
    CHECK(std::holds_alternative<ReadableStream*>(resolver_or_stream));
    ReadableStream* stream = std::get<ReadableStream*>(resolver_or_stream);
    ReadableStreamController* controller = stream->GetController();
    // TODO(crbug.com/414906618): Make this more elegant (i.e.
    // crrev.com/c/6536457).
    CHECK(controller->IsDefaultController());
    MakeGarbageCollected<ReadableStreamDefaultControllerWithScriptScope>(
        script_state, To<ReadableStreamDefaultController>(controller))
        ->Error(CreateSessionDestroyedException()->Wrap(script_state));
    return;
  }
  language_model_remote_->Prompt(std::move(prompts), std::move(constraint),
                                 thinking_effort, std::move(pending_responder));
}

void LanguageModel::ExecuteMeasureInputUsage(
    ResolverWithAbortSignal<IDLDouble>* resolver,
    Vector<mojom::blink::AILanguageModelPromptPtr> prompts) {
  if (!language_model_remote_) {
    resolver->Reject(CreateSessionDestroyedException());
    return;
  }
  language_model_remote_->MeasureInputUsage(
      std::move(prompts),
      BindOnce(
          [](ResolverWithAbortSignal<IDLDouble>* resolver,
             std::optional<uint32_t> usage) {
            if (!usage.has_value()) {
              resolver->Reject(
                  DOMException::Create(kExceptionMessageUnableToCalculateUsage,
                                       DOMException::GetErrorName(
                                           DOMExceptionCode::kOperationError)));
              return;
            }
            resolver->Resolve(static_cast<double>(usage.value()));
          },
          WrapPersistent(resolver))
          .Then(RejectOnDestruction(resolver)));
}

bool LanguageModel::ValidateSessionState(
    ScriptState* script_state,
    AbortSignal* signal,
    ExceptionState& exception_state,
    AIFirstChunkRecorder* first_chunk_recorder) const {
  if (!script_state->ContextIsValid()) {
    if (first_chunk_recorder) {
      first_chunk_recorder->RecordFailure(
          AISessionFirstChunkResult::kAbortedOrContextDestroyed);
    }
    ThrowInvalidContextException(exception_state);
    return false;
  }

  if (HandleAbortSignal(signal, script_state, exception_state)) {
    if (first_chunk_recorder) {
      first_chunk_recorder->RecordFailure(
          AISessionFirstChunkResult::kAbortedOrContextDestroyed);
    }
    return false;
  }

  if (!language_model_remote_) {
    if (first_chunk_recorder) {
      first_chunk_recorder->RecordFailure(
          AISessionFirstChunkResult::kSessionDestroyedOrServiceCrashed);
    }
    ThrowSessionDestroyedException(exception_state);
    return false;
  }

  return true;
}

bool LanguageModel::ValidateInput(const V8LanguageModelPrompt* input,
                                  ExceptionState& exception_state,
                                  AIFirstChunkRecorder* first_chunk_recorder) {
  CHECK(input);
  if (input->IsLanguageModelMessageSequence()) {
    const auto& messages = input->GetAsLanguageModelMessageSequence();
    for (const auto& message : messages) {
      if (message->role() == V8LanguageModelMessageRole::Enum::kSystem &&
          (message != messages.front() || has_context_)) {
        if (first_chunk_recorder) {
          first_chunk_recorder->RecordFailure(
              AISessionFirstChunkResult::kErrorInvalidRequest);
        }
        exception_state.ThrowTypeError(
            kExceptionMessagePromptWithSystemRoleIsNotTheFirst);
        return false;
      }
    }
  }
  has_context_ = true;

  // TODO(crbug.com/411470034): Aggregate other input type sizes for UMA.
  if (input->IsString()) {
    base::UmaHistogramCounts1M(AIMetrics::GetAISessionRequestSizeMetricName(
                                   AIMetrics::AISessionType::kLanguageModel),
                               static_cast<int>(input->GetAsString().length()));
  }

  return true;
}

std::optional<LanguageModel::ValidatedPromptInput>
LanguageModel::ValidateAndProcessPromptInput(
    ScriptState* script_state,
    const V8LanguageModelPrompt* input,
    const LanguageModelPromptOptions* options,
    ExceptionState& exception_state) {
  if (!script_state->ContextIsValid()) {
    ThrowInvalidContextException(exception_state);
    return std::nullopt;
  }

  std::unique_ptr<AIFirstChunkRecorder> first_chunk_recorder =
      first_chunk_tracker_.ClaimFirstRequestRecorder();
  AbortSignal* signal = options->getSignalOr(nullptr);
  if (!ValidateSessionState(script_state, signal, exception_state,
                            first_chunk_recorder.get())) {
    return std::nullopt;
  }
  if (options->hasThinkingEffort()) {
    const bool is_session_thinking_enabled =
        thinkingEffort().AsEnum() != V8LanguageModelThinkingEffort::Enum::kNone;
    const bool is_prompt_thinking_enabled =
        options->thinkingEffort().AsEnum() !=
        V8LanguageModelThinkingEffort::Enum::kNone;
    if (is_prompt_thinking_enabled != is_session_thinking_enabled) {
      if (first_chunk_recorder) {
        first_chunk_recorder->RecordFailure(
            AISessionFirstChunkResult::kErrorInvalidRequest);
      }
      v8::Local<v8::Value> error = V8ThrowDOMException::CreateOrEmpty(
          script_state->GetIsolate(), DOMExceptionCode::kNotSupportedError,
          is_session_thinking_enabled
              ? "Cannot disable \"thinkingEffort\" on a session created with "
                "thinking enabled."
              : "Cannot enable \"thinkingEffort\" on a session created with "
                "thinking disabled.");
      // The error is empty if script execution is being terminated.
      if (error.IsEmpty()) {
        return std::nullopt;
      }
      return ValidatedPromptInput{.error = error};
    }
  }
  // TODO(crbug.com/598726691): Per spec, report these errors through the
  // promise or stream too.
  if (!ValidateInput(input, exception_state, first_chunk_recorder.get())) {
    return std::nullopt;
  }

  on_device_model::mojom::blink::ResponseConstraintPtr constraint;
  if (!ParseConstraint(script_state, options, exception_state, constraint)) {
    // ParseConstraint will throw an exception when false is returned.
    if (first_chunk_recorder) {
      first_chunk_recorder->RecordFailure(
          !script_state->ContextIsValid()
              ? AISessionFirstChunkResult::kAbortedOrContextDestroyed
              : AISessionFirstChunkResult::kErrorInvalidRequest);
    }
    return std::nullopt;
  }

  // ParseConstraint() can invoke page JS getters via JSON.stringify().
  if (!ValidateSessionState(script_state, signal, exception_state,
                            first_chunk_recorder.get())) {
    return std::nullopt;
  }

  return ValidatedPromptInput{std::move(constraint),
                              std::move(first_chunk_recorder)};
}

ScriptPromise<IDLUndefined> LanguageModel::append(
    ScriptState* script_state,
    const V8LanguageModelPrompt* input,
    const LanguageModelAppendOptions* options,
    ExceptionState& exception_state) {
  AbortSignal* signal = options->getSignalOr(nullptr);
  if (!ValidateSessionState(script_state, signal, exception_state) ||
      !ValidateInput(input, exception_state)) {
    return EmptyPromise();
  }

  ScriptPromiseResolver<IDLUndefined>* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
  auto promise = resolver->Promise();

  const bool is_ad_script_in_stack = IsAdScriptInStack(GetExecutionContext());
  ConvertPromptInputsToMojo(
      script_state, signal, input, info_, /*json_schema=*/"",
      blink::BindOnce(&AppendClient::Create, WrapPersistent(script_state),
                      WrapPersistent(this), WrapPersistent(resolver),
                      WrapPersistent(signal),
                      BindOnce(&LanguageModel::OnResponseComplete,
                               WrapWeakPersistent(this)),
                      BindRepeating(&LanguageModel::OnContextOverflow,
                                    WrapWeakPersistent(this)),
                      is_ad_script_in_stack),
      BindOnce(&RejectResolver, WrapPersistent(resolver)));
  return promise;
}

ScriptPromise<LanguageModel> LanguageModel::clone(
    ScriptState* script_state,
    const LanguageModelCloneOptions* options,
    ExceptionState& exception_state) {
  if (!script_state->ContextIsValid()) {
    ThrowInvalidContextException(exception_state);
    return EmptyPromise();
  }

  if (!language_model_remote_) {
    ThrowSessionDestroyedException(exception_state);
    return EmptyPromise();
  }

  ScriptPromiseResolver<LanguageModel>* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<LanguageModel>>(script_state);
  auto promise = resolver->Promise();

  AbortSignal* signal = options->getSignalOr(nullptr);
  if (signal && signal->aborted()) {
    resolver->Reject(signal->reason(script_state));
    return promise;
  }

  MakeGarbageCollected<CloneLanguageModelClient>(
      script_state, this, resolver, signal, base::PassKey<LanguageModel>());

  return promise;
}

ScriptPromise<IDLDouble> LanguageModel::measureInputUsage(
    ScriptState* script_state,
    const V8LanguageModelPrompt* input,
    const LanguageModelPromptOptions* options,
    ExceptionState& exception_state) {
  return measureContextUsage(script_state, input, options, exception_state);
}

ScriptPromise<IDLDouble> LanguageModel::measureContextUsage(
    ScriptState* script_state,
    const V8LanguageModelPrompt* input,
    const LanguageModelPromptOptions* options,
    ExceptionState& exception_state) {
  AbortSignal* signal = options->getSignalOr(nullptr);
  if (!ValidateSessionState(script_state, signal, exception_state)) {
    return EmptyPromise();
  }

  on_device_model::mojom::blink::ResponseConstraintPtr constraint;
  if (!ParseConstraint(script_state, options, exception_state, constraint)) {
    return EmptyPromise();
  }

  // ParseConstraint() can invoke page JS getters via JSON.stringify().
  if (!ValidateSessionState(script_state, signal, exception_state)) {
    return EmptyPromise();
  }

  auto* resolver = MakeGarbageCollected<ResolverWithAbortSignal<IDLDouble>>(
      script_state, signal);
  auto promise = resolver->Promise();

  String json_schema = GetSchemaForInput(constraint, options);
  ConvertPromptInputsToMojo(
      script_state, signal, input, info_, json_schema,
      BindOnce(&LanguageModel::ExecuteMeasureInputUsage, WrapPersistent(this),
               WrapPersistent(resolver)),
      BindOnce(&ResolverWithAbortSignal<IDLDouble>::Reject<const ScriptValue&>,
               WrapPersistent(resolver)));

  return promise;
}

// TODO(crbug.com/355967885): reset the remote to destroy the session.
void LanguageModel::destroy(ScriptState* script_state,
                            ExceptionState& exception_state) {
  if (!script_state->ContextIsValid()) {
    ThrowInvalidContextException(exception_state);
    return;
  }

  if (language_model_remote_) {
    language_model_remote_->Destroy();
    language_model_remote_.reset();
  }
}

void LanguageModel::ResolvePromiseOnComplete(
    ScriptPromiseResolver<V8LanguageModelPromptResult>* resolver,
    LanguageModelPromptToolCalls* prompt_tool_calls,
    const String& response,
    mojom::blink::ModelExecutionContextInfoPtr context_info) {
  bool has_non_text_output =
      info_ && info_->output_types &&
      std::ranges::any_of(*info_->output_types, [](const auto& type) {
        return type != mojom::blink::AILanguageModelPromptType::kText;
      });
  // Return sequence format when the session is configured with non-text
  // expected outputs (e.g., tool calls).
  if (has_non_text_output) {
    // Return structured message format: text first, then tool call.
    ScriptState* script_state = resolver->GetScriptState();
    HeapVector<Member<LanguageModelMessageContent>> messages;

    if (!response.empty()) {
      auto* text_content = LanguageModelMessageContent::Create();
      text_content->setType(
          V8LanguageModelMessageType(V8LanguageModelMessageType::Enum::kText));
      text_content->setValue(
          MakeGarbageCollected<V8LanguageModelMessageValue>(response));
      messages.push_back(text_content);
    }
    if (prompt_tool_calls && !prompt_tool_calls->tool_calls().empty()) {
      ExceptionState exception_state(script_state->GetIsolate());
      messages.append_range(ConvertMojoToolCallsToMessages(
          script_state, prompt_tool_calls->tool_calls(), exception_state));
      if (exception_state.HadException()) {
        resolver->Reject();
        return;
      }
    }
    resolver->Resolve(messages);
  } else {
    // Text-only output: return DOMString format.
    resolver->Resolve(response);
  }
  OnResponseComplete(std::move(context_info));
}

void LanguageModel::OnResponseComplete(
    mojom::blink::ModelExecutionContextInfoPtr context_info) {
  if (context_info) {
    info_->input_usage = context_info->current_tokens;
  }
}

HeapMojoRemote<mojom::blink::AILanguageModel>&
LanguageModel::GetAILanguageModelRemote() {
  return language_model_remote_;
}

scoped_refptr<base::SequencedTaskRunner> LanguageModel::GetTaskRunner() {
  return task_runner_;
}

void LanguageModel::OnContextOverflow() {
  ExecutionContext* execution_context = GetExecutionContext();

  if (execution_context &&
      RuntimeEnabledFeatures::AIPromptAPILegacyIdentifiersEnabled(
          execution_context)) {
    DispatchEvent(*Event::Create(event_type_names::kQuotaoverflow));
  }
  DispatchEvent(*Event::Create(event_type_names::kContextoverflow));
}

}  // namespace blink
