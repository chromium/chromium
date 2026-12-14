// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/compute_pressure/pressure_observer_manager.h"

#include <cstdint>

#include "base/notreached.h"
#include "base/task/single_thread_task_runner.h"
#include "mojo/public/cpp/bindings/pending_flush.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "services/device/public/mojom/pressure_update.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_pressure_source.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

using device::mojom::blink::PressureManagerAddClientResult;
using device::mojom::blink::PressureSource;

namespace blink {

namespace {

PressureSource V8PressureSourceToPressureSource(V8PressureSource::Enum source) {
  switch (source) {
    case V8PressureSource::Enum::kCpu:
      return PressureSource::kCpu;
  }
  NOTREACHED();
}

}  // namespace

// static
const char PressureObserverManager::kSupplementName[] =
    "PressureObserverManager";

// static
PressureObserverManager* PressureObserverManager::From(
    ExecutionContext* context) {
  PressureObserverManager* manager =
      Supplement<ExecutionContext>::From<PressureObserverManager>(context);
  if (!manager) {
    manager = MakeGarbageCollected<PressureObserverManager>(context);
    Supplement<ExecutionContext>::ProvideTo(*context, manager);
  }
  return manager;
}

PressureObserverManager::PressureObserverManager(ExecutionContext* context)
    : ExecutionContextLifecycleStateObserver(context),
      Supplement<ExecutionContext>(*context),
      pressure_manager_(context) {
  UpdateStateIfNeeded();
  for (const auto& source : PressureObserver::knownSources()) {
    source_to_client_.insert(
        source.AsEnum(),
        MakeGarbageCollected<PressureClientImpl>(context, this));
  }
}

PressureObserverManager::~PressureObserverManager() = default;

void PressureObserverManager::AddObserver(V8PressureSource::Enum source,
                                          PressureObserver* observer) {
  PressureClientImpl* client = source_to_client_.at(source);
  client->AddObserver(observer);
  const PressureClientImpl::State state = client->state();
  if (state == PressureClientImpl::State::kUninitialized) {
    client->set_state(PressureClientImpl::State::kInitializing);

    // Not connected to the browser side for `source` yet. Make the binding.
    auto task_runner =
        GetExecutionContext()->GetTaskRunner(TaskType::kUserInteraction);
    EnsureConnection(task_runner);

    const uint64_t expected_reset_count = client->GetResetCount();
    pressure_manager_->AddClient(
        V8PressureSourceToPressureSource(source),
        client->BindNewEndpointAndPassRemote(
            task_runner,
            BindOnce(&PressureObserverManager::ResetClientAndRejectResolvers,
                     WrapWeakPersistent(this), source,
                     String("Connection error."))),
        BindOnce(&PressureObserverManager::DidAddClient,
                 WrapWeakPersistent(this), source, expected_reset_count));
  } else if (state == PressureClientImpl::State::kInitialized) {
    observer->OnBindingSucceeded(source);
  }
}

void PressureObserverManager::RemoveObserver(V8PressureSource::Enum source,
                                             PressureObserver* observer) {
  PressureClientImpl* client = source_to_client_.at(source);
  client->RemoveObserver(observer);
}

void PressureObserverManager::RemoveObserverFromAllSources(
    PressureObserver* observer) {
  for (auto source : source_to_client_.Keys()) {
    RemoveObserver(source, observer);
  }
}

void PressureObserverManager::ContextDestroyed() {
  Reset();
}

void PressureObserverManager::ContextLifecycleStateChanged(
    mojom::blink::FrameLifecycleState state) {
  // TODO(https://crbug.com/1186433): Disconnect and re-establish a connection
  // when frozen or send a disconnect event.
}

void PressureObserverManager::Trace(Visitor* visitor) const {
  visitor->Trace(pressure_manager_);
  visitor->Trace(source_to_client_);
  ExecutionContextLifecycleStateObserver::Trace(visitor);
  Supplement<ExecutionContext>::Trace(visitor);
}

void PressureObserverManager::EnsureConnection(
    scoped_refptr<base::SingleThreadTaskRunner> task_runner) {
  CHECK(GetExecutionContext());

  if (!pressure_manager_.is_bound()) {
    GetExecutionContext()->GetBrowserInterfaceBroker().GetInterface(
        pressure_manager_.BindNewPipeAndPassReceiver(task_runner));
    pressure_manager_.set_disconnect_handler(BindOnce(
        &PressureObserverManager::OnConnectionError, WrapWeakPersistent(this)));
  }
}

void PressureObserverManager::OnConnectionError() {
  HeapVector<Member<ScriptPromiseResolver<IDLUndefined>>> pending_resolvers;
  for (const auto& [source, client] : source_to_client_) {
    for (PressureObserver* observer : client->observers()) {
      observer->TakePendingResolvers(source, pending_resolvers);
    }
  }
  Reset();
  PressureObserver::RejectResolvers(pending_resolvers,
                                    DOMExceptionCode::kNotSupportedError,
                                    "Connection error.");
}

void PressureObserverManager::ResetClientAndRejectResolvers(
    V8PressureSource::Enum source,
    const StringView& message) {
  PressureClientImpl* client = source_to_client_.at(source);
  HeapVector<Member<ScriptPromiseResolver<IDLUndefined>>> pending_resolvers;
  for (PressureObserver* observer : client->observers()) {
    observer->TakePendingResolvers(source, pending_resolvers);
  }
  client->Reset();
  PressureObserver::RejectResolvers(
      pending_resolvers, DOMExceptionCode::kNotSupportedError, message);
}

void PressureObserverManager::Reset() {
  for (PressureClientImpl* client : source_to_client_.Values()) {
    client->Reset();
  }
  pressure_manager_.reset();
}

void PressureObserverManager::DidAddClient(
    V8PressureSource::Enum source,
    uint64_t expected_reset_count,
    PressureManagerAddClientResult result) {
  PressureClientImpl* client = source_to_client_.at(source);
  // PressureClientImpl may be reset by PressureObserver's
  // unobserve()/disconnect() or a pipe disconnect before this function is
  // called, or rebound for a newer observe() attempt.
  if (client->GetResetCount() != expected_reset_count ||
      client->state() != PressureClientImpl::State::kInitializing) {
    return;
  }
  CHECK(pressure_manager_.is_bound());

  switch (result) {
    case PressureManagerAddClientResult::kOk: {
      HeapVector<Member<ScriptPromiseResolver<IDLUndefined>>> pending_resolvers;
      for (PressureObserver* observer : client->observers()) {
        observer->TakePendingResolvers(source, pending_resolvers);
      }
      client->set_state(PressureClientImpl::State::kInitialized);
      PressureObserver::ResolveResolvers(pending_resolvers);
      break;
    }
    case PressureManagerAddClientResult::kNotSupported:
      ResetClientAndRejectResolvers(source, "Not available on this platform.");
      break;
  }
}

}  // namespace blink
