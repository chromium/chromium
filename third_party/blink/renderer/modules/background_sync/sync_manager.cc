// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/background_sync/sync_manager.h"

#include "base/task/sequenced_task_runner.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/modules/service_worker/service_worker_registration.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

SyncManager::SyncManager(ServiceWorkerRegistration* registration)
    : registration_(registration),
      background_sync_service_(registration->GetExecutionContext()) {
  DCHECK(registration);
}

mojom::blink::OneShotBackgroundSyncService*
SyncManager::GetBackgroundSyncServiceRemote() {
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
    background_sync_service_.set_disconnect_handler(BindOnce(
        &SyncManager::OnServiceConnectionError, WrapWeakPersistent(this)));
  }
  return background_sync_service_.get();
}

void SyncManager::OnServiceConnectionError() {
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
                                     "Background Sync is disabled.");
  }
}

ScriptPromise<IDLUndefined> SyncManager::registerFunction(
    ScriptState* script_state,
    const String& tag,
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
        "Background Sync is not allowed in fenced frames.");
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
      mojom::blink::SyncRegistrationOptions::New();
  sync_registration->tag = tag;

  pending_requests_.insert(resolver);
  background_sync_service->Register(
      std::move(sync_registration), registration_->RegistrationId(),
      resolver->WrapCallbackInScriptScope(
          BindOnce(&SyncManager::RegisterCallback, WrapPersistent(this))));

  return promise;
}

ScriptPromise<IDLSequence<IDLString>> SyncManager::getTags(
    ScriptState* script_state) {
  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  if (execution_context->IsInFencedFrame()) {
    return ScriptPromise<IDLSequence<IDLString>>::RejectWithDOMException(
        script_state, MakeGarbageCollected<DOMException>(
                          DOMExceptionCode::kNotAllowedError,
                          "Background Sync is not allowed in fenced frames."));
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

  pending_requests_.insert(resolver);
  background_sync_service->GetRegistrations(
      registration_->RegistrationId(),
      resolver->WrapCallbackInScriptScope(BindOnce(
          &SyncManager::GetRegistrationsCallback, WrapPersistent(this))));

  return promise;
}

void SyncManager::RegisterCallback(
    ScriptPromiseResolver<IDLUndefined>* resolver,
    mojom::blink::BackgroundSyncError error,
    mojom::blink::SyncRegistrationOptionsPtr options) {
  DCHECK(resolver);
  pending_requests_.erase(resolver);
  // TODO(iclelland): Determine the correct error message to return in each case
  switch (error) {
    case mojom::blink::BackgroundSyncError::NONE:
      resolver->Resolve();
      if (!options) {
        break;
      }
      // Let the service know that the registration promise is resolved so that
      // it can fire the event.
      if (auto* background_sync_service = GetBackgroundSyncServiceRemote()) {
        background_sync_service->DidResolveRegistration(
            mojom::blink::BackgroundSyncRegistrationInfo::New(
                registration_->RegistrationId(), options->tag,
                mojom::blink::BackgroundSyncType::ONE_SHOT));
      }
      break;
    case mojom::blink::BackgroundSyncError::NOT_FOUND:
      NOTREACHED();
    case mojom::blink::BackgroundSyncError::STORAGE:
      resolver->RejectWithDOMException(DOMExceptionCode::kUnknownError,
                                       "Background Sync is disabled.");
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

void SyncManager::GetRegistrationsCallback(
    ScriptPromiseResolver<IDLSequence<IDLString>>* resolver,
    mojom::blink::BackgroundSyncError error,
    Vector<mojom::blink::SyncRegistrationOptionsPtr> registrations) {
  DCHECK(resolver);
  pending_requests_.erase(resolver);
  // TODO(iclelland): Determine the correct error message to return in each case
  switch (error) {
    case mojom::blink::BackgroundSyncError::NONE: {
      Vector<String> tags;
      for (const auto& r : registrations) {
        tags.push_back(r->tag);
      }
      resolver->Resolve(std::move(tags));
      break;
    }
    case mojom::blink::BackgroundSyncError::NOT_FOUND:
    case mojom::blink::BackgroundSyncError::NOT_ALLOWED:
    case mojom::blink::BackgroundSyncError::PERMISSION_DENIED:
      // These errors should never be returned from
      // BackgroundSyncManager::GetRegistrations
      NOTREACHED();
    case mojom::blink::BackgroundSyncError::STORAGE:
      resolver->RejectWithDOMException(DOMExceptionCode::kUnknownError,
                                       "Background Sync is disabled.");
      break;
    case mojom::blink::BackgroundSyncError::NO_SERVICE_WORKER:
      resolver->RejectWithDOMException(DOMExceptionCode::kUnknownError,
                                       "No service worker is active.");
      break;
  }
}

void SyncManager::Trace(Visitor* visitor) const {
  visitor->Trace(registration_);
  visitor->Trace(document_);
  visitor->Trace(background_sync_service_);
  visitor->Trace(pending_requests_);
  ScriptWrappable::Trace(visitor);
}

}  // namespace blink
