// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/on_device_translation/create_translator_client.h"

#include <optional>
#include <string_view>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/notreached.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-shared.h"
#include "third_party/blink/public/mojom/on_device_translation/translation_manager.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/capture_source_location.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/inspector/inspector_audits_issue.h"
#include "third_party/blink/renderer/modules/ai/ai_interface_proxy.h"
#include "third_party/blink/renderer/modules/ai/ai_session_metrics.h"
#include "third_party/blink/renderer/modules/ai/ai_utils.h"
#include "third_party/blink/renderer/modules/ai/availability.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/source_location.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

namespace {
using mojom::blink::CanCreateTranslatorResult;
using mojom::blink::CreateTranslatorError;

constexpr char kExceptionMessageUnableToCreateTranslator[] =
    "Unable to create translator for the given source and target language.";

struct DOMExceptionMapping {
  DOMExceptionCode code;
  std::string_view message;
};

// Maps browser creation errors to spec-defined DOMExceptions.
//
// https://webmachinelearning.github.io/translation-api/#dom-translator-create
DOMExceptionMapping ConvertCreateTranslatorErrorToDOMException(
    CreateTranslatorError error) {
  static constexpr char kExceptionMessageFailedToDownloadModel[] =
      "Failed to download the translation model.";
  static constexpr char kExceptionMessageFailedToInitializeService[] =
      "Failed to initialize the translation service.";
  switch (error) {
    case CreateTranslatorError::kDataSaverEnabled:
    case CreateTranslatorError::kDisallowedByPolicy:
    case CreateTranslatorError::kInvalidStoragePartition:
    case CreateTranslatorError::kMeteredConnectionBlocked:
    case CreateTranslatorError::kNotEnoughDiskSpace:
    case CreateTranslatorError::kNotSupportedLanguage:
    case CreateTranslatorError::kUnsupportedDevice:
      return {DOMExceptionCode::kNotSupportedError,
              kExceptionMessageUnableToCreateTranslator};
    case CreateTranslatorError::kLanguagePackDownloadFailed:
    case CreateTranslatorError::kLibraryInstallFailed:
    case CreateTranslatorError::kOffline:
      return {DOMExceptionCode::kNetworkError,
              kExceptionMessageFailedToDownloadModel};
    case CreateTranslatorError::kExceedsLanguagePackCountLimitation:
    case CreateTranslatorError::kExceedsPendingTaskCountLimitation:
    case CreateTranslatorError::kExceedsServiceCountLimitation:
    case CreateTranslatorError::kFailedToCreateTranslator:
    case CreateTranslatorError::kFailedToInitialize:
    case CreateTranslatorError::kInvalidBinary:
    case CreateTranslatorError::kInvalidFunctionPointer:
    case CreateTranslatorError::kInvalidVersion:
    case CreateTranslatorError::kServiceCrashed:
      return {DOMExceptionCode::kOperationError,
              kExceptionMessageFailedToInitializeService};
  }
}

String ConvertCreateTranslatorErrorToDebugString(CreateTranslatorError error) {
  switch (error) {
    case CreateTranslatorError::kInvalidBinary:
      return "Failed to load the translation library.";
    case CreateTranslatorError::kInvalidFunctionPointer:
      return "The translation library is not compatible.";
    case CreateTranslatorError::kFailedToInitialize:
      return "Failed to initialize the translation library.";
    case CreateTranslatorError::kFailedToCreateTranslator:
      return "The translation library failed to create a translator.";
    case CreateTranslatorError::kServiceCrashed:
      return "The translation service crashed.";
    case CreateTranslatorError::kDisallowedByPolicy:
      return "The translation is disallowed by policy.";
    case CreateTranslatorError::kExceedsServiceCountLimitation:
      return "The translation service count exceeded the limitation.";
    case CreateTranslatorError::kExceedsPendingTaskCountLimitation:
      return "Too many Translator API requests are queued.";
    case CreateTranslatorError::kInvalidVersion:
      return "The translation library version is invalid.";
    case CreateTranslatorError::kInvalidStoragePartition:
      return "The Translator API is only accessible from a valid storage "
             "partition.";
    case CreateTranslatorError::kNotSupportedLanguage:
      return "Unable to create translator for the given source and target "
             "language, because one or both languages are not supported.";
    case CreateTranslatorError::kLibraryInstallFailed:
      return "Failed to download or install the translation library.";
    case CreateTranslatorError::kLanguagePackDownloadFailed:
      return "Failed to download the language pack.";
    case CreateTranslatorError::kNotEnoughDiskSpace:
      return "There is not enough free disk space to download the translation "
             "model.";
    case CreateTranslatorError::kOffline:
      return "The translation model must be downloaded, but the device is "
             "offline.";
    case CreateTranslatorError::kUnsupportedDevice:
      return "Translation is not supported on this device.";
    case CreateTranslatorError::kDataSaverEnabled:
      return "The translation model must be downloaded, but Data Saver is "
             "enabled.";
    case CreateTranslatorError::kExceedsLanguagePackCountLimitation:
      return "The number of installed translation language packs exceeded the "
             "limitation.";
    case CreateTranslatorError::kMeteredConnectionBlocked:
      return "The translation model must be downloaded, but downloads on "
             "metered connections are disabled.";
  }
}

// Must only be called with unavailable results routed to RejectUnavailable().
CreateTranslatorError ConvertUnavailableResultToCreateTranslatorError(
    CanCreateTranslatorResult result) {
  switch (result) {
    case CanCreateTranslatorResult::kReadily:
    case CanCreateTranslatorResult::kAfterDownloadLibraryNotReady:
    case CanCreateTranslatorResult::kAfterDownloadLanguagePackNotReady:
    case CanCreateTranslatorResult::
        kAfterDownloadLibraryAndLanguagePackNotReady:
    case CanCreateTranslatorResult::kAfterDownloadTranslatorCreationRequired:
      // Callers only pass unavailable kNo* results from RejectUnavailable().
      NOTREACHED();
    case CanCreateTranslatorResult::kNoNotSupportedLanguage:
      return CreateTranslatorError::kNotSupportedLanguage;
    case CanCreateTranslatorResult::kNoServiceCrashed:
      return CreateTranslatorError::kServiceCrashed;
    case CanCreateTranslatorResult::kNoDisallowedByPolicy:
      return CreateTranslatorError::kDisallowedByPolicy;
    case CanCreateTranslatorResult::kNoExceedsServiceCountLimitation:
      return CreateTranslatorError::kExceedsServiceCountLimitation;
    case CanCreateTranslatorResult::kNoInvalidStoragePartition:
      return CreateTranslatorError::kInvalidStoragePartition;
    case CanCreateTranslatorResult::kNoUnsupportedDevice:
      return CreateTranslatorError::kUnsupportedDevice;
    case CanCreateTranslatorResult::kNoNotEnoughDiskSpace:
      return CreateTranslatorError::kNotEnoughDiskSpace;
    case CanCreateTranslatorResult::kNoDataSaverEnabled:
      return CreateTranslatorError::kDataSaverEnabled;
    case CanCreateTranslatorResult::kNoMeteredConnectionBlocked:
      return CreateTranslatorError::kMeteredConnectionBlocked;
  }
}

String ConvertCanCreateTranslatorResultToDebugString(
    CanCreateTranslatorResult error) {
  if (error == CanCreateTranslatorResult::kNoNotSupportedLanguage) {
    return "The language pair is unsupported.";
  }
  return ConvertCreateTranslatorErrorToDebugString(
      ConvertUnavailableResultToCreateTranslatorError(error));
}

BuiltInAIIssueReason ConvertCreateTranslatorErrorToIssueReason(
    CreateTranslatorError error) {
  switch (error) {
    case CreateTranslatorError::kInvalidBinary:
    case CreateTranslatorError::kInvalidFunctionPointer:
    case CreateTranslatorError::kFailedToInitialize:
    case CreateTranslatorError::kFailedToCreateTranslator:
    case CreateTranslatorError::kServiceCrashed:
    case CreateTranslatorError::kInvalidVersion:
      return BuiltInAIIssueReason::kInitializationFailed;
    case CreateTranslatorError::kDisallowedByPolicy:
      return BuiltInAIIssueReason::kDisallowedByPolicy;
    case CreateTranslatorError::kExceedsServiceCountLimitation:
    case CreateTranslatorError::kExceedsPendingTaskCountLimitation:
      return BuiltInAIIssueReason::kServiceLimitExceeded;
    case CreateTranslatorError::kInvalidStoragePartition:
      return BuiltInAIIssueReason::kInvalidStoragePartition;
    case CreateTranslatorError::kNotSupportedLanguage:
      return BuiltInAIIssueReason::kUnsupportedLanguage;
    case CreateTranslatorError::kLibraryInstallFailed:
    case CreateTranslatorError::kLanguagePackDownloadFailed:
      return BuiltInAIIssueReason::kDownloadFailed;
    case CreateTranslatorError::kNotEnoughDiskSpace:
      return BuiltInAIIssueReason::kInsufficientDiskSpace;
    case CreateTranslatorError::kOffline:
      return BuiltInAIIssueReason::kOffline;
    case CreateTranslatorError::kUnsupportedDevice:
      return BuiltInAIIssueReason::kUnsupportedDevice;
    case CreateTranslatorError::kDataSaverEnabled:
      return BuiltInAIIssueReason::kDataSaverEnabled;
    case CreateTranslatorError::kExceedsLanguagePackCountLimitation:
      return BuiltInAIIssueReason::kLanguagePackLimitExceeded;
    case CreateTranslatorError::kMeteredConnectionBlocked:
      return BuiltInAIIssueReason::kMeteredConnectionBlocked;
  }
}

BuiltInAIIssueReason ConvertCanCreateTranslatorResultToIssueReason(
    CanCreateTranslatorResult result) {
  return ConvertCreateTranslatorErrorToIssueReason(
      ConvertUnavailableResultToCreateTranslatorError(result));
}

}  // namespace

CreateTranslatorClient::CreateTranslatorClient(
    ScriptState* script_state,
    TranslatorCreateOptions* options,
    ScriptPromiseResolver<Translator>* resolver)
    : ExecutionContextClient(ExecutionContext::From(script_state)),
      AIContextObserver(script_state,
                        this,
                        resolver,
                        options->getSignalOr(nullptr)),
      source_language_(options->sourceLanguage()),
      target_language_(options->targetLanguage()),
      source_location_(CaptureSourceLocation(GetExecutionContext())),
      receiver_(this, GetExecutionContext()),
      task_runner_(AIInterfaceProxy::GetTaskRunner(GetExecutionContext())) {
  InitCreateMetrics(AIMetrics::AISessionType::kTranslator);
  if (!InitializeMonitor(options, task_runner_)) {
    return;
  }

  AIInterfaceProxy::GetTranslationManagerRemote(GetExecutionContext())
      ->TranslationAvailable(
          mojom::blink::TranslatorLanguageCode::New(options->sourceLanguage()),
          mojom::blink::TranslatorLanguageCode::New(options->targetLanguage()),
          BindOnce(&CreateTranslatorClient::OnGotAvailability,
                   WrapPersistent(this)));
}
CreateTranslatorClient::~CreateTranslatorClient() = default;

void CreateTranslatorClient::Trace(Visitor* visitor) const {
  AIContextObserver::Trace(visitor);
  ExecutionContextClient::Trace(visitor);
  visitor->Trace(source_location_);
  visitor->Trace(receiver_);
}

void CreateTranslatorClient::OnResult(
    mojom::blink::CreateTranslatorResultPtr result,
    mojom::blink::TranslatorLanguageCodePtr source_language,
    mojom::blink::TranslatorLanguageCodePtr target_language,
    std::optional<uint64_t> input_quota) {
  // Call `Cleanup` when this function returns.
  RunOnDestruction run_on_destruction(
      BindOnce(&CreateTranslatorClient::Cleanup, WrapWeakPersistent(this)));

  if (!GetResolver()) {
    // The request was aborted. Note: Currently abort signal is not supported.
    // TODO(crbug.com/331735396): Support abort signal.
    return;
  }

  if (!result->is_translator()) {
    CHECK(result->is_error());
    CHECK(!source_language);
    CHECK(!target_language);
    CHECK(!input_quota);

    const CreateTranslatorError error = result->get_error();
    if (GetCreateRecorder()) {
      GetCreateRecorder()->RecordFailure(
          AISessionCreateRecorder::ToSessionCreateResult(error));
    }
    const DOMExceptionMapping exception =
        ConvertCreateTranslatorErrorToDOMException(error);
    RejectWithError(ConvertCreateTranslatorErrorToIssueReason(error),
                    ConvertCreateTranslatorErrorToDebugString(error),
                    exception.code, String::FromUtf8(exception.message));
    return;
  }

  CHECK(source_language);
  CHECK(target_language);
  source_language_ = source_language->code;
  target_language_ = target_language->code;

  if (!CompleteDownloadProgress()) {
    return;
  }

  if (GetCreateRecorder()) {
    GetCreateRecorder()->RecordSuccess();
  }
  GetResolver()->Resolve(MakeGarbageCollected<Translator>(
      GetScriptState(), std::move(result->get_translator()), task_runner_,
      std::move(source_language_), std::move(target_language_),
      GetAbortSignal(), input_quota));
}

void CreateTranslatorClient::OnGotAvailability(
    CanCreateTranslatorResult result) {
  if (!GetResolver()) {
    return;
  }
  ScriptState* script_state = GetScriptState();
  ExecutionContext* context = GetExecutionContext();
  LocalDOMWindow* const window = LocalDOMWindow::From(script_state);
  // The Translator API is only available within a window or extension service
  // worker context.
  CHECK(window || context->IsServiceWorkerGlobalScope());

  // `InitCreateMetrics()` runs unconditionally in the constructor and is only
  // cleared alongside `resolver_` in `Cleanup()`.
  AISessionCreateRecorder& recorder = CHECK_DEREF(GetCreateRecorder());
  const AISessionCreateResult availability_result =
      recorder.ObserveTranslatorAvailability(result);

  switch (ConvertTranslatorAvailabilityCheckResult(result)) {
    case Availability::kAvailable:
      break;
    case Availability::kDownloadable:
      // User activation is not consumed by workers, as they lack the ability to
      // do so.
      if (window &&
          !LocalFrame::ConsumeTransientUserActivation(window->GetFrame())) {
        recorder.RecordFailure(AISessionCreateResult::kMissingUserActivation);
        GetResolver()->RejectWithDOMException(
            DOMExceptionCode::kNotAllowedError,
            kExceptionMessageUserActivationRequired);
        Cleanup();
        return;
      }
      break;
    case Availability::kDownloading:
      // `ConvertTranslatorAvailabilityCheckResult()` never maps
      // `CanCreateTranslatorResult` to `kDownloading`.
      NOTREACHED();
    case Availability::kUnavailable:
      recorder.RecordFailure(availability_result);
      RejectUnavailable(result);
      Cleanup();
      return;
  }
  mojo::PendingRemote<mojom::blink::TranslationManagerCreateTranslatorClient>
      client;

  receiver_.Bind(client.InitWithNewPipeAndPassReceiver(), task_runner_);

  AIInterfaceProxy::GetTranslationManagerRemote(GetExecutionContext())
      ->CreateTranslator(
          std::move(client),
          mojom::blink::TranslatorCreateOptions::New(
              mojom::blink::TranslatorLanguageCode::New(source_language_),
              mojom::blink::TranslatorLanguageCode::New(target_language_),
              BindMonitorRemote()));
}

void CreateTranslatorClient::ResetReceiver() {
  receiver_.reset();
  source_location_ = nullptr;
}

void CreateTranslatorClient::RejectUnavailable(
    CanCreateTranslatorResult result) {
  // All unavailable `availability()` results reject with `NotSupportedError` to
  // match the spec and avoid a zero-click cross-origin service-cap oracle.
  //
  // https://webmachinelearning.github.io/translation-api/#dom-translator-create
  RejectWithError(ConvertCanCreateTranslatorResultToIssueReason(result),
                  ConvertCanCreateTranslatorResultToDebugString(result),
                  DOMExceptionCode::kNotSupportedError,
                  kExceptionMessageUnableToCreateTranslator);
}

void CreateTranslatorClient::RejectWithError(BuiltInAIIssueReason reason,
                                             const String& debug_message,
                                             DOMExceptionCode exception_code,
                                             const String& exception_message) {
  ExecutionContext* context = GetExecutionContext();
  AuditsIssue::ReportBuiltInAIIssue(context, BuiltInAIApi::kTranslator, reason,
                                    source_language_, target_language_,
                                    source_location_);
  // TODO(crbug.com/589758623): Remove this console warning once the DevTools
  // frontend UI for BuiltInAIIssue lands.
  context->AddConsoleMessage(mojom::blink::ConsoleMessageSource::kJavaScript,
                             mojom::blink::ConsoleMessageLevel::kWarning,
                             debug_message);
  GetResolver()->RejectWithDOMException(exception_code, exception_message);
}
}  // namespace blink
