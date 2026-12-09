// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/on_device_translation/language_detector.h"

#include <array>
#include <compare>
#include <string_view>

#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/containers/fixed_flat_set.h"
#include "base/containers/span.h"
#include "base/metrics/histogram_functions.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom-blink.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/modules/ai/ai_context_observer.h"
#include "third_party/blink/renderer/modules/ai/ai_interface_proxy.h"
#include "third_party/blink/renderer/modules/ai/ai_metrics.h"
#include "third_party/blink/renderer/modules/ai/ai_session_metrics.h"
#include "third_party/blink/renderer/modules/ai/ai_utils.h"
#include "third_party/blink/renderer/modules/ai/availability.h"
#include "third_party/blink/renderer/modules/ai/exception_helpers.h"
#include "third_party/blink/renderer/modules/ai/feedback_helpers.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "v8/include/v8-isolate.h"

namespace blink {

namespace {

// Stores BCP-47 language tags inline so kSupportedLanguages lives in .rodata
// without dynamic ELF relocations (max 7 chars + trailing NUL).
struct FixedLanguage {
  // Needed for brace-init with string literals.
  // NOLINTNEXTLINE(google-explicit-constructor)
  consteval FixedLanguage(const char* s) {
    std::string_view sv(s);
    CHECK_LT(sv.size(), chars.size());
    base::span(chars).copy_prefix_from(sv);
  }

  friend constexpr auto operator<=>(const FixedLanguage& lhs,
                                    const FixedLanguage& rhs) {
    return std::string_view(lhs.chars.data()) <=>
           std::string_view(rhs.chars.data());
  }
  friend constexpr auto operator<=>(const FixedLanguage& lhs,
                                    std::string_view rhs) {
    return std::string_view(lhs.chars.data()) <=> rhs;
  }

  std::array<char, 8> chars{};
};

// TODO(crbug.com/410949688): Figure out how to retrieve these from the model.
static constexpr auto kSupportedLanguages =
    base::MakeFixedFlatSet<FixedLanguage>({
        "af",      "am", "ar",      "ar-Latn", "az",      "be",      "bg",
        "bg-Latn", "bn", "bs",      "ca",      "ceb",     "co",      "cs",
        "cy",      "da", "de",      "el",      "el-Latn", "en",      "eo",
        "es",      "et", "eu",      "fa",      "fi",      "fil",     "fr",
        "fy",      "ga", "gd",      "gl",      "gu",      "ha",      "haw",
        "he",      "hi", "hi-Latn", "hmn",     "hr",      "ht",      "hu",
        "hy",      "id", "ig",      "is",      "it",      "ja",      "ja-Latn",
        "jv",      "ka", "kk",      "km",      "kn",      "ko",      "ku",
        "ky",      "la", "lb",      "lo",      "lt",      "lv",      "mg",
        "mi",      "mk", "ml",      "mn",      "mr",      "ms",      "mt",
        "my",      "ne", "nl",      "no",      "ny",      "pa",      "pl",
        "ps",      "pt", "ro",      "ru",      "ru-Latn", "sd",      "si",
        "sk",      "sl", "sm",      "sn",      "so",      "sq",      "sr",
        "st",      "su", "sv",      "sw",      "ta",      "te",      "tg",
        "th",      "tr", "uk",      "ur",      "uz",      "vi",      "xh",
        "yi",      "yo", "zh",      "zh-Hans", "zh-Hant", "zh-Latn", "zu",
    });

bool RequiresUserActivation(
    language_detection::mojom::blink::LanguageDetectionModelStatus result) {
  switch (result) {
    case language_detection::mojom::blink::LanguageDetectionModelStatus::
        kAfterDownload:
      return true;
    case language_detection::mojom::blink::LanguageDetectionModelStatus::
        kReadily:
    case language_detection::mojom::blink::LanguageDetectionModelStatus::
        kNotAvailable:
      return false;
  }
}

class LanguageDetectorCreateTask
    : public GarbageCollected<LanguageDetectorCreateTask>,
      public ExecutionContextClient,
      public AIContextObserver<LanguageDetector> {
 public:
  LanguageDetectorCreateTask(ScriptState* script_state,
                             ScriptPromiseResolver<LanguageDetector>* resolver,
                             LanguageDetectorCreateOptions* options)
      : ExecutionContextClient(ExecutionContext::From(script_state)),
        AIContextObserver(script_state,
                          this,
                          resolver,
                          options->getSignalOr(nullptr)),
        task_runner_(AIInterfaceProxy::GetTaskRunner(GetExecutionContext())),
        options_(options) {
    InitCreateMetrics(AIMetrics::AISessionType::kLanguageDetector);
    if (!InitializeMonitor(options, task_runner_)) {
      return;
    }

    AIInterfaceProxy::GetLanguageDetectionModelStatus(
        GetExecutionContext(),
        BindOnce(&LanguageDetectorCreateTask::OnGotAvailability,
                 WrapPersistent(this))
            .Then(RejectAndRecordOnDestruction(
                AISessionCreateResult::
                    kUnavailableServiceCrashedOrNotRunning)));
  }

  void Trace(Visitor* visitor) const override {
    ExecutionContextClient::Trace(visitor);
    AIContextObserver::Trace(visitor);
    visitor->Trace(options_);
  }

  void OnGotAvailability(
      language_detection::mojom::blink::LanguageDetectionModelStatus result) {
    if (!GetResolver()) {
      return;
    }

    if (options_->hasExpectedInputLanguages() &&
        !options_->expectedInputLanguages().empty()) {
      expected_input_languages_ = GetBestFitLanguages(
          kSupportedLanguages, options_->expectedInputLanguages());
      if (!expected_input_languages_.has_value()) {
        if (GetCreateRecorder()) {
          GetCreateRecorder()->RecordFailure(
              AISessionCreateResult::kUnavailableUnsupportedLanguage);
        }
        GetResolver()->Reject(MakeGarbageCollected<DOMException>(
            DOMExceptionCode::kNotSupportedError, "Language not available"));
        Cleanup();
        return;
      }
    }

    if (GetCreateRecorder()) {
      GetCreateRecorder()->ObserveLanguageDetectorAvailability(result);
    }

    ScriptState* script_state = GetScriptState();
    ExecutionContext* context = ExecutionContext::From(script_state);
    LocalDOMWindow* const window = LocalDOMWindow::From(script_state);

    // The Language Detector API is only available within a window or extension
    // service worker context. User activation is not consumed by workers, as
    // they lack the ability to do so.
    CHECK(window != nullptr || context->IsServiceWorkerGlobalScope());

    if (!context->IsServiceWorkerGlobalScope() &&
        RequiresUserActivation(result) &&
        !MeetsUserActivationRequirements(window)) {
      if (GetCreateRecorder()) {
        GetCreateRecorder()->RecordFailure(
            AISessionCreateResult::kMissingUserActivation);
      }
      GetResolver()->RejectWithDOMException(
          DOMExceptionCode::kNotAllowedError,
          kExceptionMessageUserActivationRequired);
      Cleanup();
      return;
    }

    AIInterfaceProxy::GetLanguageDetectionModel(
        GetExecutionContext(),
        blink::BindOnce(&LanguageDetectorCreateTask::OnModelLoaded,
                        WrapPersistent(this))
            .Then(RejectAndRecordOnDestruction(
                AISessionCreateResult::kUnableToCreateSession)));
  }

  void OnModelLoaded(base::expected<LanguageDetectionModel*,
                                    DetectLanguageError> maybe_model) {
    // Call `Cleanup` when this function returns.
    RunOnDestruction run_on_destruction(BindOnce(
        &LanguageDetectorCreateTask::Cleanup, WrapWeakPersistent(this)));

    if (!GetResolver()) {
      return;
    }

    if (!maybe_model.has_value()) {
      if (GetCreateRecorder()) {
        GetCreateRecorder()->RecordFailure(
            GetStartState() == AISessionStartState::kUnknownOrUnavailable
                ? AISessionCreateResult::
                      kUnavailableModelAdaptationOrDependencyNotAvailable
                : AISessionCreateResult::kUnableToCreateSession);
      }
      switch (maybe_model.error()) {
        case DetectLanguageError::kUnavailable:
          GetResolver()->Reject(MakeGarbageCollected<DOMException>(
              DOMExceptionCode::kNotSupportedError, "Model not available"));
          break;
      }
      return;
    }
    if (!CompleteDownloadProgress()) {
      return;
    }
    if (GetCreateRecorder()) {
      GetCreateRecorder()->RecordSuccess();
    }
    GetResolver()->Resolve(MakeGarbageCollected<LanguageDetector>(
        GetScriptState(), maybe_model.value(), GetAbortSignal(),
        std::move(expected_input_languages_), task_runner_));
  }

 private:
  base::OnceClosure RejectAndRecordOnDestruction(AISessionCreateResult result) {
    RunOnDestruction on_destruction(BindOnce(
        [](LanguageDetectorCreateTask* self,
           AISessionCreateResult failure_result) {
          if (!self || !self->GetResolver()) {
            return;
          }
          if (self->GetCreateRecorder()) {
            self->GetCreateRecorder()->RecordFailure(failure_result);
          }
          self->GetResolver()->Reject();
          self->Cleanup();
        },
        WrapWeakPersistent(this), result));
    return BindOnce([](RunOnDestruction holder) { holder.Reset(); },
                    std::move(on_destruction));
  }

  void ResetReceiver() override {}

  scoped_refptr<base::SequencedTaskRunner> task_runner_;
  Member<LanguageDetectorCreateOptions> options_;
  std::optional<Vector<String>> expected_input_languages_;
};

void OnGotStatus(
    ExecutionContext* execution_context,
    LanguageDetectorCreateCoreOptions* options,
    ScriptPromiseResolver<V8Availability>* resolver,
    language_detection::mojom::blink::LanguageDetectionModelStatus result) {
  if (!execution_context) {
    return;
  }
  if (options->hasExpectedInputLanguages()) {
    std::optional<Vector<String>> expected_input_languages =
        GetBestFitLanguages(kSupportedLanguages,
                            options->expectedInputLanguages());
    if (!expected_input_languages.has_value()) {
      Availability availability = HandleModelAvailabilityCheckResult(
          execution_context, AIMetrics::AISessionType::kLanguageDetector,
          mojom::blink::ModelAvailabilityCheckResult::
              kUnavailableUnsupportedLanguage);
      resolver->Resolve(AvailabilityToV8(availability));
      return;
    }
  }

  Availability availability =
      HandleLanguageDetectionModelCheckResult(execution_context, result);
  resolver->Resolve(AvailabilityToV8(availability));
}

bool ValidateAndCanonicalizeExpectedInputLanguages(
    v8::Isolate* isolate,
    LanguageDetectorCreateCoreOptions* options) {
  if (!options->hasExpectedInputLanguages()) {
    return true;
  }
  std::optional<Vector<String>> expected_input_languages =
      ValidateAndCanonicalizeBCP47Languages(isolate,
                                            options->expectedInputLanguages());
  if (!expected_input_languages.has_value()) {
    return false;
  }
  options->setExpectedInputLanguages(*expected_input_languages);
  return true;
}

}  // namespace

// static
ScriptPromise<V8Availability> LanguageDetector::availability(
    ScriptState* script_state,
    LanguageDetectorCreateCoreOptions* options,
    ExceptionState& exception_state) {
  ExecutionContext* context = ExecutionContext::From(script_state);

  if (!ValidateScriptState(
          script_state, exception_state,
          RuntimeEnabledFeatures::LanguageDetectionAPIForWorkersEnabled(
              context))) {
    return EmptyPromise();
  }

  if (!ValidateAndCanonicalizeExpectedInputLanguages(script_state->GetIsolate(),
                                                     options)) {
    return EmptyPromise();
  }

  ScriptPromiseResolver<V8Availability>* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<V8Availability>>(script_state);
  ScriptPromise<V8Availability> promise = resolver->Promise();

  // Return unavailable when the permission policy is not enabled.
  if (!context->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kLanguageDetector)) {
    resolver->Resolve(AvailabilityToV8(Availability::kUnavailable));
    return promise;
  }

  AIInterfaceProxy::GetLanguageDetectionModelStatus(
      context, BindOnce(&OnGotStatus, WrapWeakPersistent(context),
                        WrapPersistent(options), WrapPersistent(resolver))
                   .Then(RejectOnDestruction(resolver)));

  return promise;
}

// static
ScriptPromise<LanguageDetector> LanguageDetector::create(
    ScriptState* script_state,
    LanguageDetectorCreateOptions* options,
    ExceptionState& exception_state) {
  ExecutionContext* context = ExecutionContext::From(script_state);
  MaybeRequestFeedback(script_state,
                       AIMetrics::AISessionType::kLanguageDetector);
  if (!ValidateScriptState(
          script_state, exception_state,
          RuntimeEnabledFeatures::LanguageDetectionAPIForWorkersEnabled(
              context))) {
    return EmptyPromise();
  }

  if (!ValidateAndCanonicalizeExpectedInputLanguages(script_state->GetIsolate(),
                                                     options)) {
    AISessionCreateRecorder::RecordImmediateFailure(
        AIMetrics::AISessionType::kLanguageDetector,
        AISessionCreateResult::kInvalidOptions);
    return EmptyPromise();
  }

  CHECK(options);
  AbortSignal* signal = options->getSignalOr(nullptr);
  if (HandleAbortSignal(signal, script_state, exception_state)) {
    AISessionCreateRecorder::RecordImmediateFailure(
        AIMetrics::AISessionType::kLanguageDetector,
        AISessionCreateResult::kAbortedOrContextDestroyed);
    return EmptyPromise();
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<LanguageDetector>>(
          script_state);

  // Block access when the permission policy is not enabled.
  if (!context->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kLanguageDetector)) {
    AISessionCreateRecorder::RecordImmediateFailure(
        AIMetrics::AISessionType::kLanguageDetector,
        AISessionCreateResult::kPermissionsPolicyBlocked);
    resolver->Reject(MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kNotAllowedError, kExceptionMessagePermissionPolicy));
    return resolver->Promise();
  }

  MakeGarbageCollected<LanguageDetectorCreateTask>(script_state, resolver,
                                                   options);

  return resolver->Promise();
}

LanguageDetector::LanguageDetector(
    ScriptState* script_state,
    LanguageDetectionModel* language_detection_model,
    AbortSignal* create_abort_signal,
    std::optional<Vector<String>> expected_input_languages,
    scoped_refptr<base::SequencedTaskRunner>& task_runner)
    : task_runner_(task_runner),
      language_detection_model_(language_detection_model),
      abort_manager_(script_state, create_abort_signal, this),
      expected_input_languages_(std::move(expected_input_languages)) {}

void LanguageDetector::Trace(Visitor* visitor) const {
  visitor->Trace(language_detection_model_);
  visitor->Trace(abort_manager_);
  ScriptWrappable::Trace(visitor);
}

ScriptPromise<IDLSequence<LanguageDetectionResult>> LanguageDetector::detect(
    ScriptState* script_state,
    const String& input,
    LanguageDetectorDetectOptions* options,
    ExceptionState& exception_state) {
  ExecutionContext* context = ExecutionContext::From(script_state);

  if (!ValidateScriptState(
          script_state, exception_state,
          RuntimeEnabledFeatures::LanguageDetectionAPIForWorkersEnabled(
              context))) {
    return EmptyPromise();
  }

  auto* signal = abort_manager_.CreateSignal(
      script_state, CHECK_DEREF(options).getSignalOr(nullptr), exception_state);
  if (!signal) {
    return EmptyPromise();
  }

  base::UmaHistogramCounts1M(AIMetrics::GetAISessionRequestSizeMetricName(
                                 AIMetrics::AISessionType::kLanguageDetector),
                             static_cast<int>(input.length()));

  auto* resolver = MakeGarbageCollected<
      ResolverWithAbortSignal<IDLSequence<LanguageDetectionResult>>>(
      script_state, signal);

  language_detection_model_->DetectLanguage(
      task_runner_, input,
      blink::BindOnce(&LanguageDetector::OnDetectComplete,
                      WrapPersistent(resolver), base::TimeTicks::Now()));
  return resolver->Promise();
}

void LanguageDetector::destroy(ScriptState* script_state) {
  // TODO(crbug.com/468104678): Align destroy() RaisesException behavior.
  if (abort_manager_.OnDestroy(script_state, IGNORE_EXCEPTION)) {
    language_detection_model_ = nullptr;
  }
}

ScriptPromise<IDLDouble> LanguageDetector::measureInputUsage(
    ScriptState* script_state,
    const String& input,
    LanguageDetectorDetectOptions* options,
    ExceptionState& exception_state) {
  ExecutionContext* context = ExecutionContext::From(script_state);

  if (!ValidateScriptState(
          script_state, exception_state,
          RuntimeEnabledFeatures::LanguageDetectionAPIForWorkersEnabled(
              context))) {
    return EmptyPromise();
  }

  auto* signal = abort_manager_.CreateSignal(
      script_state, CHECK_DEREF(options).getSignalOr(nullptr), exception_state);
  if (!signal) {
    return EmptyPromise();
  }

  auto* resolver = MakeGarbageCollected<ResolverWithAbortSignal<IDLDouble>>(
      script_state, signal);

  task_runner_->PostTask(
      FROM_HERE, BindOnce(&ResolverWithAbortSignal<IDLDouble>::Resolve<double>,
                          WrapPersistent(resolver), 0));

  return resolver->Promise();
}

double LanguageDetector::inputQuota() const {
  return std::numeric_limits<double>::infinity();
}

HeapVector<Member<LanguageDetectionResult>> LanguageDetector::ConvertResult(
    Vector<LanguageDetectionModel::LanguagePrediction> predictions) {
  double last_score = 1;
  double cumulative_confidence = 0;

  // TODO(crbug.com/419881396): `LanguageDetectionModel::PredictWithScan` should
  // be updated to provide consistent results. Currently it only ever reports
  // the "und" language tag for the empty string. Otherwise it will report
  // unknown.
  if (predictions.size() == 1) {
    auto und = predictions.at(0);
    CHECK_EQ(und.language, "und");
    HeapVector<Member<LanguageDetectionResult>> results;
    // Append "und" to end. Set it's confidence so that the total confidences
    // add up to 1.
    auto* und_result = MakeGarbageCollected<LanguageDetectionResult>();
    results.push_back(und_result);
    und_result->setDetectedLanguage(String("und"));
    und_result->setConfidence(1);

    return results;
  }

  const auto& unknown_iter = std::find_if(
      predictions.begin(), predictions.end(),
      [](const LanguageDetectionModel::LanguagePrediction& prediction) {
        return prediction.language == "unknown";
      });

  CHECK_NE(unknown_iter, predictions.end());
  double unknown = unknown_iter->score;

  HeapVector<Member<LanguageDetectionResult>> results;
  for (const auto& prediction : predictions) {
    if (prediction.language == "unknown") {
      continue;
    }

    CHECK_GE(prediction.score, 0);
    CHECK_LE(prediction.score, 1 - cumulative_confidence);
    CHECK_LE(prediction.score, last_score);
    last_score = prediction.score;

    if (prediction.score == 0 || prediction.score < unknown) {
      break;
    }

    auto* result = MakeGarbageCollected<LanguageDetectionResult>();
    results.push_back(result);

    // The language detection model returns the outdated language code "iw"
    // instead of the canonical "he", so we correct it here.
    if (prediction.language == "iw") {
      result->setDetectedLanguage("he");
    } else {
      result->setDetectedLanguage(String(prediction.language));
    }

    result->setConfidence(prediction.score);

    cumulative_confidence += prediction.score;

    if (cumulative_confidence >= 0.99) {
      break;
    }
  }

  CHECK_GE(1 - cumulative_confidence, unknown);
  if (!results.empty()) {
    CHECK_GE(results.back()->confidence(), unknown);
  }

  // Append "und" to end. Set it's confidence so that the total confidences add
  // up to 1.
  auto* und_result = MakeGarbageCollected<LanguageDetectionResult>();
  results.push_back(und_result);
  und_result->setDetectedLanguage(String("und"));
  und_result->setConfidence(unknown);

  return results;
}

void LanguageDetector::OnDetectComplete(
    ResolverWithAbortSignal<IDLSequence<LanguageDetectionResult>>* resolver,
    base::TimeTicks start_time,
    base::expected<Vector<LanguageDetectionModel::LanguagePrediction>,
                   DetectLanguageError> result) {
  if (resolver->aborted()) {
    return;
  }

  if (result.has_value()) {
    base::UmaHistogramEnumeration(
        AIMetrics::GetAISessionResponseStatusMetricName(
            AIMetrics::AISessionType::kLanguageDetector),
        mojom::blink::ModelStreamingResponseStatus::kComplete);
    base::UmaHistogramMediumTimes(
        AIMetrics::GetAISessionResponseCompleteTimeMetricName(
            AIMetrics::AISessionType::kLanguageDetector),
        base::TimeTicks::Now() - start_time);
    // Order the result from most to least confident.
    std::sort(result.value().rbegin(), result.value().rend());
    resolver->Resolve(ConvertResult(result.value()));
  } else {
    base::UmaHistogramEnumeration(
        AIMetrics::GetAISessionResponseStatusMetricName(
            AIMetrics::AISessionType::kLanguageDetector),
        mojom::blink::ModelStreamingResponseStatus::kErrorUnknown);
    switch (result.error()) {
      case DetectLanguageError::kUnavailable:
        resolver->Reject(MakeGarbageCollected<DOMException>(
            DOMExceptionCode::kNotSupportedError, "Model not available"));
    }
  }
}

}  // namespace blink
