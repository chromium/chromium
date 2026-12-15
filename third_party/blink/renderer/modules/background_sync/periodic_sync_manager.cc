// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/background_sync/periodic_sync_manager.h"

#include "base/task/sequenced_task_runner.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_background_sync_options.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/modules/service_worker/service_worker_registration.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"

namespace blink {

PeriodicSyncManager::PeriodicSyncManager(
    ServiceWorkerRegistration* registration)
    : registration_(registration),
      background_sync_service_(registration_->GetExecutionContext()) {
  DCHECK(registration_);
}

ScriptPromise<IDLUndefined> PeriodicSyncManager::registerPeriodicSync(
    ScriptState* script_state,
    const String& tag,
    const BackgroundSyncOptions* options,
    ExceptionState& exception_state) {
  if (!registration_->active()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "Registration failed - no active Service Worker");
    return EmptyPromise();
  }

  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  if (execution_context->IsInFencedFrame()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kNotAllowedError,
        "Periodic Background Sync is not allowed in fenced frames.");
    return EmptyPromise();
  }

  auto* background_sync_service = GetBackgroundSyncServiceRemote();
  if (!background_sync_service) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "The service worker registration is not associated with an execution "
        "context.");
    return EmptyPromise();
  }

  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
      script_state, exception_state.GetContext());
  auto promise = resolver->Promise();

  mojom::blink::SyncRegistrationOptionsPtr sync_registration =
      mojom::blink::SyncRegistrationOptions::New(tag, options->minInterval());

  pending_requests_.insert(resolver);
  background_sync_service->Register(
      std::move(sync_registration), registration_->RegistrationId(),
      resolver->WrapCallbackInScriptScope(BindOnce(
          &PeriodicSyncManager::RegisterCallback, WrapPersistent(this))));

  return promise;
}

ScriptPromise<IDLSequence<IDLString>> PeriodicSyncManager::getTags(
    ScriptState* script_state) {
  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  if (execution_context->IsInFencedFrame()) {
    return ScriptPromise<IDLSequence<IDLString>>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(
            DOMExceptionCode::kNotAllowedError,
            "Periodic Background Sync is not allowed in fenced frames."));
  }

  // Creating a Periodic Background Sync registration requires an activated
  // service worker, so if |registration_| has not been activated yet, we can
  // skip the Mojo roundtrip.
  if (!registration_->active()) {
    return ToResolvedPromise<IDLSequence<IDLString>>(script_state,
                                                     Vector<String>());
  }

  auto* background_sync_service = GetBackgroundSyncServiceRemote();
  if (!background_sync_service) {
    return ScriptPromise<IDLSequence<IDLString>>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(
            DOMExceptionCode::kInvalidStateError,
            "The service worker registration is not associated with an "
            "execution context."));
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLSequence<IDLString>>>(
          script_state);
  auto promise = resolver->Promise();

  // TODO(crbug.com/932591): Optimize this to only get the tags from the
  // browser process instead of the registrations themselves.
  pending_requests_.insert(resolver);
  background_sync_service->GetRegistrations(
      registration_->RegistrationId(),
      resolver->WrapCallbackInScriptScope(
          BindOnce(&PeriodicSyncManager::GetRegistrationsCallback,
                   WrapPersistent(this))));
  return promise;
}

ScriptPromise<IDLUndefined> PeriodicSyncManager::unregister(
    ScriptState* script_state,
    const String& tag) {
  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  if (execution_context->IsInFencedFrame()) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(
            DOMExceptionCode::kNotAllowedError,
            "Periodic Background Sync is not allowed in fenced frames."));
  }

  // Silently succeed if there's no active service worker registration.
  if (!registration_->active()) {
    return ToResolvedUndefinedPromise(script_state);
  }

  auto* background_sync_service = GetBackgroundSyncServiceRemote();
  if (!background_sync_service) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(
            DOMExceptionCode::kInvalidStateError,
            "The service worker registration is not associated with an "
            "execution context."));
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
  auto promise = resolver->Promise();

  pending_requests_.insert(resolver);
  background_sync_service->Unregister(
      registration_->RegistrationId(), tag,
      resolver->WrapCallbackInScriptScope(BindOnce(
          &PeriodicSyncManager::UnregisterCallback, WrapPersistent(this))));
  return promise;
}

mojom::blink::PeriodicBackgroundSyncService*
PeriodicSyncManager::GetBackgroundSyncServiceRemote() {
  ExecutionContext* execution_context = registration_->GetExecutionContext();
  if (!execution_context) {
    OnServiceConnectionError();
    document_ = nullptr;
    return nullptr;
  }
  Document* current_document = nullptr;
  if (auto* window = DynamicTo<LocalDOMWindow>(execution_context)) {
    current_document = window->document();
  }
  if (!background_sync_service_.is_bound() ||
      !background_sync_service_.is_connected() ||
      document_ != current_document) {
    OnServiceConnectionError();
    document_ = current_document;
    execution_context->GetBrowserInterfaceBroker().GetInterface(
        background_sync_service_.BindNewPipeAndPassReceiver(
            execution_context->GetTaskRunner(TaskType::kMiscPlatformAPI)));
    background_sync_service_.set_disconnect_handler(
        BindOnce(&PeriodicSyncManager::OnServiceConnectionError,
                 WrapWeakPersistent(this)));
  }
  return background_sync_service_.get();
}

void PeriodicSyncManager::OnServiceConnectionError() {
  background_sync_service_.reset();
  HeapHashSet<Member<ScriptPromiseResolverBase>> pending_requests;
  pending_requests.swap(pending_requests_);
  for (const auto& resolver : pending_requests) {
    ScriptState* script_state = resolver->GetScriptState();
    if (!IsInParallelAlgorithmRunnable(resolver->GetExecutionContext(),
                                       script_state)) {
      continue;
    }
    ScriptState::Scope scope(script_state);
    resolver->RejectWithDOMException(DOMExceptionCode::kUnknownError,
                                     "Unknown error.");
  }
}

void PeriodicSyncManager::RegisterCallback(
    ScriptPromiseResolver<IDLUndefined>* resolver,
    mojom::blink::BackgroundSyncError error,
    mojom::blink::SyncRegistrationOptionsPtr options) {
  pending_requests_.erase(resolver);
  switch (error) {
    case mojom::blink::BackgroundSyncError::NONE:
      resolver->Resolve();
      break;
    case mojom::blink::BackgroundSyncError::NOT_FOUND:
      NOTREACHED();
    case mojom::blink::BackgroundSyncError::STORAGE:
      resolver->RejectWithDOMException(DOMExceptionCode::kUnknownError,
                                       "Unknown error.");
      break;
    case mojom::blink::BackgroundSyncError::NOT_ALLOWED:
      resolver->RejectWithDOMException(
          DOMExceptionCode::kInvalidAccessError,
          "Attempted to register a sync event without a "
          "window or registration tag too long.");
      break;
    case mojom::blink::BackgroundSyncError::PERMISSION_DENIED:
      resolver->RejectWithDOMException(DOMExceptionCode::kNotAllowedError,
                                       "Permission denied.");
      break;
    case mojom::blink::BackgroundSyncError::NO_SERVICE_WORKER:
      resolver->RejectWithDOMException(
          DOMExceptionCode::kInvalidStateError,
          "Registration failed - no active Service Worker");
      break;
  }
}

void PeriodicSyncManager::GetRegistrationsCallback(
    ScriptPromiseResolver<IDLSequence<IDLString>>* resolver,
    mojom::blink::BackgroundSyncError error,
    Vector<mojom::blink::SyncRegistrationOptionsPtr> registrations) {
  pending_requests_.erase(resolver);
  switch (error) {
    case mojom::blink::BackgroundSyncError::NONE: {
      Vector<String> tags;
      for (const auto& registration : registrations) {
        tags.push_back(registration->tag);
      }
      resolver->Resolve(std::move(tags));
      break;
    }
    case mojom::blink::BackgroundSyncError::NOT_FOUND:
    case mojom::blink::BackgroundSyncError::NOT_ALLOWED:
    case mojom::blink::BackgroundSyncError::PERMISSION_DENIED:
      // These errors should never be returned from
      // BackgroundSyncManager::GetPeriodicSyncRegistrations
      NOTREACHED();
    case mojom::blink::BackgroundSyncError::STORAGE:
      resolver->RejectWithDOMException(DOMExceptionCode::kUnknownError,
                                       "Unknown error.");
      break;
    case mojom::blink::BackgroundSyncError::NO_SERVICE_WORKER:
      resolver->RejectWithDOMException(DOMExceptionCode::kUnknownError,
                                       "No service worker is active.");
      break;
  }
}

void PeriodicSyncManager::UnregisterCallback(
    ScriptPromiseResolver<IDLUndefined>* resolver,
    mojom::blink::BackgroundSyncError error) {
  pending_requests_.erase(resolver);
  switch (error) {
    case mojom::blink::BackgroundSyncError::NONE:
      resolver->Resolve();
      break;
    case mojom::blink::BackgroundSyncError::NO_SERVICE_WORKER:
      resolver->RejectWithDOMException(DOMExceptionCode::kUnknownError,
                                       "No service worker is active.");
      break;
    case mojom::blink::BackgroundSyncError::STORAGE:
      resolver->RejectWithDOMException(DOMExceptionCode::kUnknownError,
                                       "Unknown error.");
      break;
    case mojom::blink::BackgroundSyncError::NOT_FOUND:
    case mojom::blink::BackgroundSyncError::NOT_ALLOWED:
    case mojom::BackgroundSyncError::PERMISSION_DENIED:
      NOTREACHED();
  }
}

void PeriodicSyncManager::Trace(Visitor* visitor) const {
  visitor->Trace(registration_);
  visitor->Trace(document_);
  visitor->Trace(background_sync_service_);
  visitor->Trace(pending_requests_);
  ScriptWrappable::Trace(visitor);
}

}  // namespace blink
