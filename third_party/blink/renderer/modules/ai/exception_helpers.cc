// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/exception_helpers.h"

#include <optional>

#include "base/check.h"
#include "base/debug/dump_without_crashing.h"
#include "base/notreached.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-blink-forward.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-shared.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom-shared.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_quota_exceeded_error_options.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/quota_exceeded_error.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/inspector/inspector_audits_issue.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"

namespace blink {

namespace {

constexpr char kExceptionMessageExecutionContextInvalid[] =
    "The execution context is not valid.";
constexpr char kExceptionMessageServiceUnavailable[] =
    "Model execution service is not available.";
constexpr char kExceptionMessageDocumentNotActive[] =
    "The document is not active.";
constexpr char kExceptionMessageUnknownError[] = "An unknown error occurred.";
constexpr char kExceptionMessagePermissionDenied[] =
    "A user permission error occurred, such as not signed-in or not "
    "allowed to execute model.";
constexpr char kExceptionMessageGenericError[] =
    "Other generic failures occurred.";
constexpr char kExceptionMessageRequestThrottled[] =
    "The request was throttled.";
constexpr char kExceptionMessageRetryableError[] =
    "A temporary error occurred; retry the request.";
constexpr char kExceptionMessageNonRetryableError[] =
    "A non-retryable error occurred.";
constexpr char kExceptionMessageFiltered[] =
    "The execution yielded an unsafe response.";
constexpr char kExceptionMessageOutputLanguageFiltered[] =
    "The model attempted to output text in an untested language, and was "
    "prevented from doing so.";
constexpr char kExceptionMessageResponseLowQuality[] =
    "The model attempted to output text with low quality, and was prevented "
    "from doing so.";
constexpr char kExceptionMessageDisabled[] = "The response was disabled.";
constexpr char kExceptionMessageCancelled[] = "The request was cancelled.";
constexpr char kExceptionMessageResponseExceedsMaxTokens[] =
    "The response exceeded output limits and was truncated.";
constexpr char kExceptionMessageResponseExceedsRemainingContext[] =
    "The response size exceeded the remaining available context.";
constexpr char kExceptionMessageResponseParsingFailed[] =
    "Failed to parse the response.";
constexpr char kExceptionMessageFailedToRunSafety[] =
    "Failed to run the safety checks.";
constexpr char kExceptionMessageFailedToCountTokens[] =
    "Failed to count tokens.";
constexpr char kExceptionMessageAwaitingToolResponses[] =
    "The session is awaiting tool responses for pending tool calls.";
constexpr char kExceptionMessageInvalidToolResponse[] =
    "The tool response does not match a pending tool call.";
constexpr char kExceptionMessageInvalidRequest[] =
    "The request is invalid - the input or options could not be processed.";

}  // namespace

const char kExceptionMessageSessionDestroyed[] =
    "The model execution session has been destroyed.";
const char kExceptionMessageRequestAborted[] = "The request has been aborted.";
const char kExceptionMessageInputTooLarge[] = "The input is too large.";
const char kExceptionMessageInvalidTemperatureAndTopKFormat[] =
    "Initializing a new session must either specify both topK and temperature, "
    "or neither of them.";
const char kExceptionMessageInvalidTopK[] =
    "The topK value provided is invalid.";
const char kExceptionMessageInvalidTemperature[] =
    "The temperature value provided is invalid.";
const char kExceptionMessageUnableToCreateSession[] =
    "The device is unable to create a session to run the model. "
    "Please check the result of availability() first.";
const char kExceptionMessageUnableToCloneSession[] =
    "The session cannot be cloned.";
const char kExceptionMessageUnableToCalculateUsage[] =
    "The usage cannot be calculated.";
const char kExceptionMessagePromptWithSystemRoleIsNotTheFirst[] =
    "The 'system' role message must be the first message of a session.";
const char kExceptionMessageUnsupportedLanguages[] =
    "The specified languages are not supported.";
const char kExceptionMessageIncompatiblePreferenceOptions[] =
    "The specified options are not supported with the 'speed' performance "
    "preference.";
const char kExceptionMessageInvalidResponseJsonSchema[] =
    "Response constraint is not a supported json schema.";
const char kExceptionMessagePermissionPolicy[] =
    "Access denied because the Permission Policy is not enabled.";
const char kExceptionMessageUserActivationRequired[] =
    "Requires a user gesture when availability is \"downloading\" or "
    "\"downloadable\".";
const char kExceptionMessageModelNotAvailable[] = "The model is not available.";

void ThrowInvalidContextException(ExceptionState& exception_state) {
  exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                    kExceptionMessageExecutionContextInvalid);
}

void ThrowDocumentNotActiveException(ExceptionState& exception_state) {
  exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                    kExceptionMessageDocumentNotActive);
}

void ThrowSessionDestroyedException(ExceptionState& exception_state) {
  exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                    kExceptionMessageSessionDestroyed);
}

void ThrowAbortedException(ExceptionState& exception_state) {
  exception_state.ThrowDOMException(DOMExceptionCode::kAbortError,
                                    kExceptionMessageRequestAborted);
}

void RejectPromiseWithInternalError(ScriptPromiseResolverBase* resolver) {
  if (resolver) {
    resolver->Reject(CreateInternalErrorException());
  }
}

namespace {

std::optional<BuiltInAIApi> SessionTypeToBuiltInAIApi(
    AIMetrics::AISessionType session_type) {
  switch (session_type) {
    case AIMetrics::AISessionType::kLanguageModel:
      return BuiltInAIApi::kLanguageModel;
    case AIMetrics::AISessionType::kWriter:
      return BuiltInAIApi::kWriter;
    case AIMetrics::AISessionType::kRewriter:
      return BuiltInAIApi::kRewriter;
    case AIMetrics::AISessionType::kSummarizer:
      return BuiltInAIApi::kSummarizer;
    case AIMetrics::AISessionType::kLanguageDetector:
      return BuiltInAIApi::kLanguageDetector;
    case AIMetrics::AISessionType::kProofreader:
      return BuiltInAIApi::kProofreader;
    // Translator reports its own issues with language details from
    // CreateTranslatorClient; its availability result here is lossy.
    case AIMetrics::AISessionType::kTranslator:
    // No BuiltInAIApi value exists for these yet.
    case AIMetrics::AISessionType::kSemanticEmbedder:
    case AIMetrics::AISessionType::kDecisionModel:
      return std::nullopt;
  }
}

std::optional<BuiltInAIIssueReason> ModelAvailabilityCheckResultToIssueReason(
    mojom::blink::ModelAvailabilityCheckResult result) {
  using mojom::blink::ModelAvailabilityCheckResult;
  switch (result) {
    case ModelAvailabilityCheckResult::kUnavailableEnterprisePolicyDisabled:
      return BuiltInAIIssueReason::kDisallowedByPolicy;
    case ModelAvailabilityCheckResult::kUnavailableUserSettingDisabled:
      return BuiltInAIIssueReason::kDisabledByUserSetting;
    case ModelAvailabilityCheckResult::kUnavailableGpuBlocked:
    case ModelAvailabilityCheckResult::kUnavailableModelNotEligible:
      return BuiltInAIIssueReason::kUnsupportedDevice;
    case ModelAvailabilityCheckResult::kUnavailableInsufficientDiskSpace:
    case ModelAvailabilityCheckResult::
        kUnavailableInsufficientDiskSpaceForCaches:
      return BuiltInAIIssueReason::kInsufficientDiskSpace;
    case ModelAvailabilityCheckResult::kUnavailableMeteredNetwork:
      return BuiltInAIIssueReason::kMeteredConnectionBlocked;
    case ModelAvailabilityCheckResult::kUnavailableUnsupportedLanguage:
      return BuiltInAIIssueReason::kUnsupportedLanguage;
    case ModelAvailabilityCheckResult::kUnavailableServiceNotRunning:
    case ModelAvailabilityCheckResult::kUnavailableTooManyRecentCrashes:
    case ModelAvailabilityCheckResult::kUnavailableValidationFailed:
      return BuiltInAIIssueReason::kInitializationFailed;
    case ModelAvailabilityCheckResult::kUnavailableConfigNotAvailableForFeature:
    case ModelAvailabilityCheckResult::kUnavailableSafetyModelNotAvailable:
    case ModelAvailabilityCheckResult::
        kUnavailableSafetyConfigNotAvailableForFeature:
    case ModelAvailabilityCheckResult::
        kUnavailableLanguageDetectionModelNotAvailable:
    case ModelAvailabilityCheckResult::kUnavailableModelAdaptationNotAvailable:
      return BuiltInAIIssueReason::kModelNotAvailable;
    // Not actionable for page developers, transient, or option validation
    // errors that are already reported through the exception.
    case ModelAvailabilityCheckResult::kAvailable:
    case ModelAvailabilityCheckResult::kDownloadable:
    case ModelAvailabilityCheckResult::kDownloading:
    case ModelAvailabilityCheckResult::kUnavailableUnknown:
    case ModelAvailabilityCheckResult::kUnavailableFeatureNotEnabled:
    case ModelAvailabilityCheckResult::kUnavailableFeatureExecutionNotEnabled:
    case ModelAvailabilityCheckResult::kUnavailableValidationPending:
    case ModelAvailabilityCheckResult::kUnavailableTranslationNotEligible:
    case ModelAvailabilityCheckResult::
        kUnavailableIncompatiblePreferenceOptions:
    case ModelAvailabilityCheckResult::kUnavailableUnsupportedEmbeddingSpace:
      return std::nullopt;
  }
}

}  // namespace

void RejectPromiseWithModelNotAvailable(
    ScriptPromiseResolverBase* resolver,
    AIMetrics::AISessionType session_type,
    mojom::blink::ModelAvailabilityCheckResult result) {
  CHECK(resolver);
  if (ExecutionContext* execution_context = resolver->GetExecutionContext()) {
    ReportModelUnavailableIssue(execution_context, session_type, result);
    // TODO(crbug.com/589758623): Remove this console warning once the DevTools
    // frontend UI for BuiltInAIIssue lands.
    execution_context->AddConsoleMessage(
        mojom::blink::ConsoleMessageSource::kJavaScript,
        mojom::blink::ConsoleMessageLevel::kWarning,
        ConvertModelAvailabilityCheckResultToDebugString(result));
  }
  resolver->RejectWithDOMException(DOMExceptionCode::kNotSupportedError,
                                   kExceptionMessageModelNotAvailable);
}

void ReportModelUnavailableIssue(
    ExecutionContext* execution_context,
    AIMetrics::AISessionType session_type,
    mojom::blink::ModelAvailabilityCheckResult result) {
  std::optional<BuiltInAIApi> api = SessionTypeToBuiltInAIApi(session_type);
  std::optional<BuiltInAIIssueReason> reason =
      ModelAvailabilityCheckResultToIssueReason(result);
  if (!api || !reason) {
    return;
  }
  AuditsIssue::ReportBuiltInAIIssue(execution_context, *api, *reason,
                                    g_empty_string, g_empty_string,
                                    /*source_location=*/nullptr);
}

DOMException* CreateInternalErrorException() {
  return DOMException::Create(
      kExceptionMessageServiceUnavailable,
      DOMException::GetErrorName(DOMExceptionCode::kOperationError));
}

DOMException* CreateSessionDestroyedException() {
  return DOMException::Create(
      kExceptionMessageSessionDestroyed,
      DOMException::GetErrorName(DOMExceptionCode::kInvalidStateError));
}

bool HandleAbortSignal(AbortSignal* signal,
                       ScriptState* script_state,
                       ExceptionState& exception_state) {
  if (signal && signal->aborted()) {
    auto reason = signal->reason(script_state);
    if (reason.IsEmpty()) {
      ThrowAbortedException(exception_state);
    } else {
      V8ThrowException::ThrowException(script_state->GetIsolate(),
                                       reason.V8Value());
    }
    return true;
  }

  return false;
}

bool ValidateScriptState(ScriptState* script_state,
                         ExceptionState& exception_state,
                         bool permit_workers) {
  if (!script_state->ContextIsValid()) {
    ThrowInvalidContextException(exception_state);
    return false;
  }

  ExecutionContext* context = ExecutionContext::From(script_state);

  if (context->IsServiceWorkerGlobalScope()) {
    return permit_workers;
  }

  LocalDOMWindow* window = DynamicTo<LocalDOMWindow>(context);

  // Realm’s global object must be a Window object.
  CHECK(window);

  // If document is not fully active, then return a promise rejected with an
  // "InvalidStateError" DOMException.
  Document* document = window->document();
  CHECK(document);
  if (!document->IsActive()) {
    ThrowDocumentNotActiveException(exception_state);
    return false;
  }

  return true;
}

String ValidateAndStringifyObject(const ScriptValue& input,
                                  ScriptState* script_state,
                                  ExceptionState& exception_state) {
  v8::Local<v8::String> value;
  if (!input.V8Value()->IsObject() ||
      !v8::JSON::Stringify(script_state->GetContext(),
                           input.V8Value().As<v8::Object>())
           .ToLocal(&value)) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kNotSupportedError,
        kExceptionMessageInvalidResponseJsonSchema);
    return String();
  }
  return ToBlinkString<String>(script_state->GetIsolate(), value,
                               kDoNotExternalize);
}

DOMException* ConvertModelStreamingResponseErrorToDOMException(
    ModelStreamingResponseStatus error,
    mojom::blink::QuotaErrorInfoPtr quota_error_info) {
  switch (error) {
    case ModelStreamingResponseStatus::kErrorUnknown:
      base::debug::DumpWithoutCrashing();
      return DOMException::Create(
          kExceptionMessageUnknownError,
          DOMException::GetErrorName(DOMExceptionCode::kUnknownError));
    case ModelStreamingResponseStatus::kErrorInvalidRequest:
      base::debug::DumpWithoutCrashing();
      return DOMException::Create(
          kExceptionMessageInvalidRequest,
          DOMException::GetErrorName(DOMExceptionCode::kNotSupportedError));
    case ModelStreamingResponseStatus::kErrorRequestThrottled:
      base::debug::DumpWithoutCrashing();
      return DOMException::Create(
          kExceptionMessageRequestThrottled,
          DOMException::GetErrorName(DOMExceptionCode::kUnknownError));
    case ModelStreamingResponseStatus::kErrorPermissionDenied:
      return DOMException::Create(
          kExceptionMessagePermissionDenied,
          DOMException::GetErrorName(DOMExceptionCode::kNotAllowedError));
    case ModelStreamingResponseStatus::kErrorGenericFailure:
      return DOMException::Create(
          kExceptionMessageGenericError,
          DOMException::GetErrorName(DOMExceptionCode::kUnknownError));
    case ModelStreamingResponseStatus::kErrorRetryableError:
      base::debug::DumpWithoutCrashing();
      return DOMException::Create(
          kExceptionMessageRetryableError,
          DOMException::GetErrorName(DOMExceptionCode::kUnknownError));
    case ModelStreamingResponseStatus::kErrorNonRetryableError:
      base::debug::DumpWithoutCrashing();
      return DOMException::Create(
          kExceptionMessageNonRetryableError,
          DOMException::GetErrorName(DOMExceptionCode::kUnknownError));
    case ModelStreamingResponseStatus::kErrorUnsupportedLanguage:
      return DOMException::Create(
          kExceptionMessageOutputLanguageFiltered,
          DOMException::GetErrorName(DOMExceptionCode::kNotSupportedError));
    case ModelStreamingResponseStatus::kErrorFiltered:
      return DOMException::Create(
          kExceptionMessageFiltered,
          DOMException::GetErrorName(DOMExceptionCode::kNotReadableError));
    case ModelStreamingResponseStatus::kErrorDisabled:
      return DOMException::Create(
          kExceptionMessageDisabled,
          DOMException::GetErrorName(DOMExceptionCode::kAbortError));
    case ModelStreamingResponseStatus::kErrorCancelled:
      return DOMException::Create(
          kExceptionMessageCancelled,
          DOMException::GetErrorName(DOMExceptionCode::kAbortError));
    case ModelStreamingResponseStatus::kErrorSessionDestroyed:
      return DOMException::Create(
          kExceptionMessageSessionDestroyed,
          DOMException::GetErrorName(DOMExceptionCode::kInvalidStateError));
    case ModelStreamingResponseStatus::kErrorInputTooLarge: {
      CHECK(quota_error_info);
      String message =
          StrCat({"The input (", String::Number(quota_error_info->requested),
                  " tokens) exceeds the model's context window quota (",
                  String::Number(quota_error_info->quota), " tokens)."});
      if (RuntimeEnabledFeatures::QuotaExceededErrorUpdateEnabled()) {
        auto* options = MakeGarbageCollected<QuotaExceededErrorOptions>();
        options->setQuota(static_cast<double>(quota_error_info->quota));
        options->setRequested(static_cast<double>(quota_error_info->requested));
        return QuotaExceededError::Create(message, options);
      }
      return DOMException::Create(
          message,
          DOMException::GetErrorName(DOMExceptionCode::kQuotaExceededError));
    }
    case ModelStreamingResponseStatus::kErrorResponseLowQuality:
      return DOMException::Create(
          kExceptionMessageResponseLowQuality,
          DOMException::GetErrorName(DOMExceptionCode::kNotSupportedError));
    case ModelStreamingResponseStatus::kErrorResponseExceedsMaxTokens:
      return DOMException::Create(
          kExceptionMessageResponseExceedsMaxTokens,
          DOMException::GetErrorName(DOMExceptionCode::kQuotaExceededError));
    case ModelStreamingResponseStatus::kErrorResponseExceedsRemainingContext:
      return DOMException::Create(
          kExceptionMessageResponseExceedsRemainingContext,
          DOMException::GetErrorName(DOMExceptionCode::kQuotaExceededError));
    case ModelStreamingResponseStatus::kErrorResponseParsingFailed:
      return DOMException::Create(
          kExceptionMessageResponseParsingFailed,
          DOMException::GetErrorName(DOMExceptionCode::kUnknownError));
    case ModelStreamingResponseStatus::kErrorFailedToRunSafety:
      return DOMException::Create(
          kExceptionMessageFailedToRunSafety,
          DOMException::GetErrorName(DOMExceptionCode::kUnknownError));
    case ModelStreamingResponseStatus::kErrorFailedToCountTokens:
      return DOMException::Create(
          kExceptionMessageFailedToCountTokens,
          DOMException::GetErrorName(DOMExceptionCode::kUnknownError));
    case ModelStreamingResponseStatus::kErrorAwaitingToolResponses:
      return DOMException::Create(
          kExceptionMessageAwaitingToolResponses,
          DOMException::GetErrorName(DOMExceptionCode::kInvalidStateError));
    case ModelStreamingResponseStatus::kErrorInvalidToolResponse:
      return DOMException::Create(
          kExceptionMessageInvalidToolResponse,
          DOMException::GetErrorName(DOMExceptionCode::kInvalidStateError));
    case ModelStreamingResponseStatus::kOngoing:
    case ModelStreamingResponseStatus::kComplete:
      NOTREACHED();
  }
  NOTREACHED();
}

// LINT.IfChange(ConvertModelAvailabilityCheckResultToDebugString)
String ConvertModelAvailabilityCheckResultToDebugString(
    mojom::blink::ModelAvailabilityCheckResult result) {
  switch (result) {
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableServiceNotRunning:
      return "Unable to create a text session because the service is not "
             "running.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableUnsupportedLanguage:
      return "The requested language options are not supported.";
    case mojom::blink::ModelAvailabilityCheckResult::kUnavailableUnknown:
      return "The service is unable to create new session.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableFeatureNotEnabled:
      return "The feature flag gating model execution was disabled.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableConfigNotAvailableForFeature:
      return "The model was available but there was not an execution config "
             "available for the feature.";
    case mojom::blink::ModelAvailabilityCheckResult::kUnavailableGpuBlocked:
      return "The GPU is blocked.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableTooManyRecentCrashes:
      return "The model process crashed too many times for this version. Check "
             "chrome://crashes for additional information.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableSafetyModelNotAvailable:
      return "The safety model was required but not available.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableSafetyConfigNotAvailableForFeature:
      return "The safety model was available but there was not a safety config "
             "available for the feature.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableLanguageDetectionModelNotAvailable:
      return "The language detection model was required but not available.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableFeatureExecutionNotEnabled:
      return "Model execution for this feature was not enabled.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableModelAdaptationNotAvailable:
      return "Model capability is not available.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableValidationPending:
      return "Model validation is still pending.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableValidationFailed:
      return "Model validation failed.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableModelNotEligible:
      return "The device is not eligible for running on-device model.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableInsufficientDiskSpace:
      return "The device does not have enough space for downloading the "
             "on-device model.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableInsufficientDiskSpaceForCaches:
      return "The device does not have enough disk space to initialize "
             "the on-device model.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableTranslationNotEligible:
      return "The on-device translation is not available.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableEnterprisePolicyDisabled:
      return "The on-device model is not available because the enterprise "
             "policy disables the feature.";

    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableIncompatiblePreferenceOptions:
      return kExceptionMessageIncompatiblePreferenceOptions;
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableUnsupportedEmbeddingSpace:
      return "The requested embedding space is not supported.";
    case mojom::blink::ModelAvailabilityCheckResult::kUnavailableMeteredNetwork:
      return "The on-device model is not available because the device is on a "
             "metered network connection.";
    case mojom::blink::ModelAvailabilityCheckResult::
        kUnavailableUserSettingDisabled:
      return "The on-device model is not available because \"On-device AI\" "
             "is turned off in chrome://settings/ai.";
    case mojom::blink::ModelAvailabilityCheckResult::kAvailable:
    case mojom::blink::ModelAvailabilityCheckResult::kDownloadable:
    case mojom::blink::ModelAvailabilityCheckResult::kDownloading:
      NOTREACHED();
  }
  NOTREACHED();
}
// LINT.ThenChange(//third_party/blink/public/mojom/ai/ai_manager.mojom:ModelAvailabilityCheckResult)

}  // namespace blink
