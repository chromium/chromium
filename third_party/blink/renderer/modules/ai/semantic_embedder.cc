// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/semantic_embedder.h"

#include "base/check_deref.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_content_embedding.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_semantic_embedder_create_core_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_semantic_embedder_create_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_semantic_embedder_embed_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_semantic_embedder_input.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_semantic_embedder_input_type.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_semantic_embedder_params.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_semantic_embedder_result.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_semantic_embedder_space_info.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_semantic_embedder_task_type.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_semanticembedderinput_semanticembedderinputorstringsequence_string.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_semanticembedderinput_string.h"
#include "third_party/blink/renderer/core/dom/abort_signal.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/quota_exceeded_error.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_observer.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/timing/epoch_time_stamp.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_typed_array.h"
#include "third_party/blink/renderer/modules/ai/ai_context_observer.h"
#include "third_party/blink/renderer/modules/ai/ai_interface_proxy.h"
#include "third_party/blink/renderer/modules/ai/ai_metrics.h"
#include "third_party/blink/renderer/modules/ai/ai_session_metrics.h"
#include "third_party/blink/renderer/modules/ai/ai_utils.h"
#include "third_party/blink/renderer/modules/ai/availability.h"
#include "third_party/blink/renderer/modules/ai/exception_helpers.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_receiver.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

namespace {

mojom::blink::AISemanticEmbedderTaskType ToMojoTaskType(
    V8SemanticEmbedderTaskType task_type) {
  switch (task_type.AsEnum()) {
    case V8SemanticEmbedderTaskType::Enum::kClustering:
      return mojom::blink::AISemanticEmbedderTaskType::kClustering;
    case V8SemanticEmbedderTaskType::Enum::kClassification:
      return mojom::blink::AISemanticEmbedderTaskType::kClassification;
    case V8SemanticEmbedderTaskType::Enum::kSemanticSimilarity:
      return mojom::blink::AISemanticEmbedderTaskType::kSemanticSimilarity;
    case V8SemanticEmbedderTaskType::Enum::kRetrievalQuery:
      return mojom::blink::AISemanticEmbedderTaskType::kRetrievalQuery;
    case V8SemanticEmbedderTaskType::Enum::kRetrievalDocument:
      return mojom::blink::AISemanticEmbedderTaskType::kRetrievalDocument;
  }
  NOTREACHED();
}

mojom::blink::AISemanticEmbedderEmbedOptionsPtr EmbedOptionsToMojo(
    const SemanticEmbedderEmbedOptions* options) {
  auto mojo_options = mojom::blink::AISemanticEmbedderEmbedOptions::New();
  if (options && options->hasTaskType()) {
    mojo_options->task_type = ToMojoTaskType(options->taskType());
  }
  return mojo_options;
}

mojom::blink::AISemanticEmbedderCreateOptionsPtr CreateOptionsToMojo(
    const SemanticEmbedderCreateCoreOptions* options) {
  return mojom::blink::AISemanticEmbedderCreateOptions::New(
      options->embeddingSpace());
}

// Returns the text of a typed input item; "text" is the only type so far. The
// switch has no default, so a new type does not compile until it is handled.
String InputText(const SemanticEmbedderInput& item) {
  switch (item.type().AsEnum()) {
    case V8SemanticEmbedderInputType::Enum::kText:
      return item.value();
  }
  NOTREACHED();
}

class CreateSemanticEmbedderClient
    : public GarbageCollected<CreateSemanticEmbedderClient>,
      public mojom::blink::AIManagerCreateSemanticEmbedderClient,
      public ExecutionContextClient,
      public AIContextObserver<SemanticEmbedder> {
 public:
  CreateSemanticEmbedderClient(
      ScriptState* script_state,
      ScriptPromiseResolver<SemanticEmbedder>* resolver,
      SemanticEmbedderCreateOptions* options)
      : ExecutionContextClient(ExecutionContext::From(script_state)),
        AIContextObserver(script_state,
                          this,
                          resolver,
                          options->getSignalOr(nullptr)),
        options_(options),
        receiver_(this, GetExecutionContext()),
        task_runner_(
            GetExecutionContext()->GetTaskRunner(TaskType::kInternalDefault)) {
    InitCreateMetrics(AIMetrics::AISessionType::kSemanticEmbedder);
    if (!InitializeMonitor(options, task_runner_)) {
      return;
    }

    HeapMojoRemote<mojom::blink::AIManager>& ai_manager_remote =
        AIInterfaceProxy::GetAIManagerRemote(GetExecutionContext());

    ai_manager_remote->CanCreateSemanticEmbedder(
        CreateOptionsToMojo(options_),
        BindOnce(&CreateSemanticEmbedderClient::Create, WrapPersistent(this)));
  }

  void Trace(Visitor* visitor) const override {
    AIContextObserver<SemanticEmbedder>::Trace(visitor);
    ExecutionContextClient::Trace(visitor);
    visitor->Trace(options_);
    visitor->Trace(receiver_);
  }

  // mojom::blink::AIManagerCreateSemanticEmbedderClient:
  void OnResult(
      mojo::PendingRemote<mojom::blink::AISemanticEmbedder> pending_remote,
      mojom::blink::AISemanticEmbedderInfoPtr info) override {
    if (!GetResolver()) {
      return;
    }
    if (pending_remote) {
      if (!CompleteDownloadProgress()) {
        return;
      }
      CHECK_DEREF(GetCreateRecorder()).RecordSuccess();
      GetResolver()->Resolve(MakeGarbageCollected<SemanticEmbedder>(
          GetScriptState(), task_runner_, std::move(pending_remote), options_,
          info->max_input_tokens));
    } else {
      CHECK_DEREF(GetCreateRecorder())
          .RecordFailure(AISessionCreateResult::kUnableToCreateSession);
      GetResolver()->RejectWithDOMException(
          DOMExceptionCode::kInvalidStateError,
          kExceptionMessageUnableToCreateSession);
    }
    Cleanup();
  }

  void OnError(mojom::blink::AIManagerCreateClientError error) override {
    if (!GetResolver()) {
      return;
    }
    CHECK_DEREF(GetCreateRecorder())
        .RecordFailure(AISessionCreateRecorder::ToSessionCreateResult(error));
    GetResolver()->RejectWithDOMException(
        DOMExceptionCode::kInvalidStateError,
        kExceptionMessageUnableToCreateSession);
    Cleanup();
  }

  void OnConnectionError() {
    OnError(mojom::blink::AIManagerCreateClientError::kUnableToCreateSession);
  }

 protected:
  void ResetReceiver() override { receiver_.reset(); }

 private:
  void Create(mojom::blink::ModelAvailabilityCheckResult result) {
    if (!GetResolver()) {
      return;
    }
    auto availability = ConvertModelAvailabilityCheckResult(result);
    const AISessionCreateResult availability_result =
        CHECK_DEREF(GetCreateRecorder()).ObserveModelAvailability(result);
    if (availability == Availability::kUnavailable) {
      CHECK_DEREF(GetCreateRecorder()).RecordFailure(availability_result);
      RejectPromiseWithModelNotAvailable(
          GetResolver(), AIMetrics::AISessionType::kSemanticEmbedder, result);
      Cleanup();
      return;
    }

    LocalDOMWindow* window = LocalDOMWindow::From(GetScriptState());
    if (window && RequiresUserActivation(availability) &&
        !MeetsUserActivationRequirements(window)) {
      CHECK_DEREF(GetCreateRecorder())
          .RecordFailure(AISessionCreateResult::kMissingUserActivation);
      GetResolver()->RejectWithDOMException(
          DOMExceptionCode::kNotAllowedError,
          kExceptionMessageUserActivationRequired);
      Cleanup();
      return;
    }

    HeapMojoRemote<mojom::blink::AIManager>& ai_manager_remote =
        AIInterfaceProxy::GetAIManagerRemote(
            ExecutionContext::From(GetScriptState()));

    mojo::PendingRemote<mojom::blink::AIManagerCreateSemanticEmbedderClient>
        client_remote;
    receiver_.Bind(client_remote.InitWithNewPipeAndPassReceiver(),
                   task_runner_);
    receiver_.set_disconnect_handler(
        BindOnce(&CreateSemanticEmbedderClient::OnConnectionError,
                 WrapWeakPersistent(this)));
    ai_manager_remote->CreateSemanticEmbedder(std::move(client_remote),
                                              CreateOptionsToMojo(options_),
                                              BindMonitorRemote());
  }

  Member<SemanticEmbedderCreateOptions> options_;
  HeapMojoReceiver<mojom::blink::AIManagerCreateSemanticEmbedderClient,
                   CreateSemanticEmbedderClient>
      receiver_;
  scoped_refptr<base::SequencedTaskRunner> task_runner_;
};

// One in-flight embed() call. Resolves the promise with the browser's reply,
// or rejects it with the signal's reason when the page aborts; the browser is
// then asked to drop the request so the model does not run it.
class EmbedRequest final : public GarbageCollected<EmbedRequest> {
 public:
  EmbedRequest(ScriptPromiseResolver<SemanticEmbedderResult>* resolver,
               SemanticEmbedder* embedder,
               uint64_t request_id,
               AbortSignal* signal)
      : resolver_(resolver),
        embedder_(embedder),
        request_id_(request_id),
        signal_(signal) {
    if (signal_) {
      CHECK(!signal_->aborted());
      abort_handle_ = signal_->AddAlgorithm(
          BindOnce(&EmbedRequest::OnAborted, WrapWeakPersistent(this)));
    }
  }

  void Trace(Visitor* visitor) const {
    visitor->Trace(resolver_);
    visitor->Trace(embedder_);
    visitor->Trace(signal_);
    visitor->Trace(abort_handle_);
  }

  void OnResult(mojom::blink::SemanticEmbedderResultPtr result) {
    RemoveAbortAlgorithm();
    // Counts against the cap until the browser answers, even if aborted.
    embedder_->OnEmbedRequestSettled();
    if (aborted_) {
      // The promise was already rejected with the abort reason.
      return;
    }
    if (!result) {
      resolver_->RejectWithDOMException(DOMExceptionCode::kInvalidStateError,
                                        kExceptionMessageSessionDestroyed);
      return;
    }

    auto* embedder_result = SemanticEmbedderResult::Create();

    HeapVector<Member<ContentEmbedding>> embeddings;
    embeddings.ReserveInitialCapacity(result->embeddings.size());
    for (const auto& embedding : result->embeddings) {
      auto* content_embedding = ContentEmbedding::Create();
      content_embedding->setValues(NotShared<DOMFloat32Array>(
          DOMFloat32Array::Create(embedding->values)));
      content_embedding->setEmbeddingSpace(embedder_->embeddingSpace());
      embeddings.push_back(content_embedding);
    }
    embedder_result->setEmbeddings(embeddings);

    resolver_->Resolve(embedder_result);
  }

 private:
  void OnAborted() {
    aborted_ = true;
    RemoveAbortAlgorithm();
    embedder_->CancelEmbed(request_id_);
    resolver_->Reject(signal_->reason(resolver_->GetScriptState()));
  }

  void RemoveAbortAlgorithm() {
    if (abort_handle_) {
      signal_->RemoveAlgorithm(abort_handle_);
      abort_handle_ = nullptr;
    }
  }

  Member<ScriptPromiseResolver<SemanticEmbedderResult>> resolver_;
  Member<SemanticEmbedder> embedder_;
  const uint64_t request_id_;
  Member<AbortSignal> signal_;
  Member<AbortSignal::AlgorithmHandle> abort_handle_;
  bool aborted_ = false;
};

}  // namespace

SemanticEmbedder::SemanticEmbedder(
    ScriptState* script_state,
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    mojo::PendingRemote<mojom::blink::AISemanticEmbedder> pending_remote,
    SemanticEmbedderCreateOptions* options,
    uint32_t max_input_tokens)
    : ExecutionContextClient(ExecutionContext::From(script_state)),
      task_runner_(std::move(task_runner)),
      embedder_remote_(ExecutionContext::From(script_state)),
      embedding_space_(options->embeddingSpace()),
      max_input_tokens_(max_input_tokens) {
  embedder_remote_.Bind(std::move(pending_remote), task_runner_);
}

void SemanticEmbedder::Trace(Visitor* visitor) const {
  ScriptWrappable::Trace(visitor);
  ExecutionContextClient::Trace(visitor);
  visitor->Trace(embedder_remote_);
}

// static
ScriptPromise<V8Availability> SemanticEmbedder::availability(
    ScriptState* script_state,
    SemanticEmbedderCreateCoreOptions* options,
    ExceptionState& exception_state) {
  if (!script_state->ContextIsValid()) {
    ThrowInvalidContextException(exception_state);
    return ScriptPromise<V8Availability>();
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<V8Availability>>(script_state);
  auto promise = resolver->Promise();
  ExecutionContext* execution_context = ExecutionContext::From(script_state);

  if (!execution_context->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kSemanticEmbedder)) {
    resolver->Resolve(AvailabilityToV8(Availability::kUnavailable));
    return promise;
  }

  HeapMojoRemote<mojom::blink::AIManager>& ai_manager_remote =
      AIInterfaceProxy::GetAIManagerRemote(execution_context);

  ai_manager_remote->CanCreateSemanticEmbedder(
      CreateOptionsToMojo(options),
      BindOnce(
          [](ScriptPromiseResolver<V8Availability>* resolver,
             ExecutionContext* execution_context,
             mojom::blink::ModelAvailabilityCheckResult result) {
            Availability availability = HandleModelAvailabilityCheckResult(
                execution_context, AIMetrics::AISessionType::kSemanticEmbedder,
                result);
            resolver->Resolve(AvailabilityToV8(availability));
          },
          WrapPersistent(resolver), WrapPersistent(execution_context))
          .Then(RejectOnDestruction(resolver)));
  return promise;
}

// static
ScriptPromise<SemanticEmbedder> SemanticEmbedder::create(
    ScriptState* script_state,
    SemanticEmbedderCreateOptions* options,
    ExceptionState& exception_state) {
  if (!script_state->ContextIsValid()) {
    ThrowInvalidContextException(exception_state);
    return ScriptPromise<SemanticEmbedder>();
  }

  if (HandleAbortSignal(CHECK_DEREF(options).getSignalOr(nullptr), script_state,
                        exception_state)) {
    AISessionCreateRecorder::RecordImmediateFailure(
        AIMetrics::AISessionType::kSemanticEmbedder,
        AISessionCreateResult::kAbortedOrContextDestroyed);
    return EmptyPromise();
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<SemanticEmbedder>>(
          script_state);
  auto promise = resolver->Promise();

  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  if (!execution_context->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kSemanticEmbedder)) {
    AISessionCreateRecorder::RecordImmediateFailure(
        AIMetrics::AISessionType::kSemanticEmbedder,
        AISessionCreateResult::kPermissionsPolicyBlocked);
    resolver->Reject(MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kNotAllowedError, kExceptionMessagePermissionPolicy));
    return promise;
  }

  MakeGarbageCollected<CreateSemanticEmbedderClient>(script_state, resolver,
                                                     options);
  return promise;
}

// static
ScriptPromise<SemanticEmbedderParams> SemanticEmbedder::params(
    ScriptState* script_state,
    ExceptionState& exception_state) {
  if (!script_state->ContextIsValid()) {
    ThrowInvalidContextException(exception_state);
    return ScriptPromise<SemanticEmbedderParams>();
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<SemanticEmbedderParams>>(
          script_state);
  auto promise = resolver->Promise();

  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  if (!execution_context->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kSemanticEmbedder)) {
    resolver->Reject(MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kNotAllowedError, kExceptionMessagePermissionPolicy));
    return promise;
  }

  HeapMojoRemote<mojom::blink::AIManager>& ai_manager_remote =
      AIInterfaceProxy::GetAIManagerRemote(execution_context);

  ai_manager_remote->GetSupportedEmbeddingSpaces(
      BindOnce(
          [](ScriptPromiseResolver<SemanticEmbedderParams>* resolver,
             Vector<mojom::blink::AISemanticEmbedderSpaceInfoPtr>
                 supported_spaces) {
            HeapVector<Member<SemanticEmbedderSpaceInfo>> spaces;
            spaces.ReserveInitialCapacity(supported_spaces.size());
            for (const auto& space : supported_spaces) {
              auto* info = SemanticEmbedderSpaceInfo::Create();
              info->setEmbeddingSpace(space->embedding_space);
              if (space->shutdown_date) {
                info->setShutdownDate(
                    ConvertTimeToEpochTimeStamp(*space->shutdown_date));
              }
              spaces.push_back(info);
            }
            auto* params = SemanticEmbedderParams::Create();
            params->setSupportedSpaces(std::move(spaces));
            resolver->Resolve(params);
          },
          WrapPersistent(resolver))
          .Then(RejectOnDestruction(resolver)));
  return promise;
}

ScriptPromise<SemanticEmbedderResult> SemanticEmbedder::embed(
    ScriptState* script_state,
    const V8SemanticEmbedderInputs* input,
    const SemanticEmbedderEmbedOptions* options,
    ExceptionState& exception_state) {
  if (!script_state->ContextIsValid()) {
    ThrowInvalidContextException(exception_state);
    return ScriptPromise<SemanticEmbedderResult>();
  }

  AbortSignal* signal = options->getSignalOr(nullptr);
  if (HandleAbortSignal(signal, script_state, exception_state)) {
    return ScriptPromise<SemanticEmbedderResult>();
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<SemanticEmbedderResult>>(
          script_state);
  auto promise = resolver->Promise();
  if (!embedder_remote_.is_bound()) {
    resolver->RejectWithDOMException(DOMExceptionCode::kInvalidStateError,
                                     kExceptionMessageSessionDestroyed);
    return promise;
  }

  // Normalize structured and shorthand inputs to a flattened vector of strings.
  Vector<String> inputs;
  switch (input->GetContentType()) {
    case V8SemanticEmbedderInputs::ContentType::kString:
      inputs.push_back(input->GetAsString());
      break;
    case V8SemanticEmbedderInputs::ContentType::kSemanticEmbedderInput:
      inputs.push_back(InputText(*input->GetAsSemanticEmbedderInput()));
      break;
    case V8SemanticEmbedderInputs::ContentType::
        kSemanticEmbedderInputOrStringSequence:
      inputs.assign(
          input->GetAsSemanticEmbedderInputOrStringSequence(),
          [](const Member<V8SemanticEmbedderInputItem>& item) {
            return item->IsString()
                       ? item->GetAsString()
                       : InputText(*item->GetAsSemanticEmbedderInput());
          });
      break;
  }

  if (inputs.empty()) {
    auto* embedder_result = SemanticEmbedderResult::Create();
    embedder_result->setEmbeddings(HeapVector<Member<ContentEmbedding>>());
    resolver->Resolve(embedder_result);
    return promise;
  }

  // Caps how many embed() calls one embedder can have in flight.
  if (in_flight_embed_requests_ >= kMaxInFlightEmbedRequests) {
    QuotaExceededError::Reject(
        resolver,
        "Too many embed() calls are in flight for this embedder; wait for "
        "earlier ones to settle.");
    return promise;
  }
  in_flight_embed_requests_++;

  const uint64_t request_id = ++next_request_id_;
  auto* request =
      MakeGarbageCollected<EmbedRequest>(resolver, this, request_id, signal);
  // If the pipe closes before the reply arrives, the wrapped callback runs
  // with a null result and the promise is rejected.
  embedder_remote_->Embed(
      request_id, inputs, EmbedOptionsToMojo(options),
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          BindOnce(&EmbedRequest::OnResult, WrapPersistent(request)), nullptr));
  return promise;
}

void SemanticEmbedder::OnEmbedRequestSettled() {
  CHECK_GT(in_flight_embed_requests_, 0);
  in_flight_embed_requests_--;
}

void SemanticEmbedder::CancelEmbed(uint64_t request_id) {
  if (embedder_remote_.is_bound()) {
    embedder_remote_->CancelEmbed(request_id);
  }
}

void SemanticEmbedder::destroy(ScriptState* script_state,
                               ExceptionState& exception_state) {
  embedder_remote_.reset();
}

}  // namespace blink
