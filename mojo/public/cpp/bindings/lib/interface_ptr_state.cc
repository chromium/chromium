// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/cpp/bindings/lib/interface_ptr_state.h"

#include <stdint.h>

#include <utility>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "mojo/public/cpp/bindings/interface_endpoint_client.h"
#include "mojo/public/cpp/bindings/lib/pending_receiver_state.h"
#include "mojo/public/cpp/bindings/lib/task_runner_helper.h"

namespace mojo {
namespace internal {

NOINLINE InterfacePtrStateBase::InterfacePtrStateBase() = default;

NOINLINE InterfacePtrStateBase::~InterfacePtrStateBase() {
  endpoint_client_.reset();
  if (router_) {
    router_->CloseMessagePipe();
  }
}

bool InterfacePtrStateBase::encountered_error() const {
  return endpoint_client_ ? endpoint_client_->encountered_error() : false;
}

bool InterfacePtrStateBase::has_pending_callbacks() const {
  return endpoint_client_ && endpoint_client_->has_pending_responders();
}

scoped_refptr<ThreadSafeProxy> InterfacePtrStateBase::CreateThreadSafeProxy(
    scoped_refptr<ThreadSafeProxy::Target> target,
    const base::Location& location) {
  return endpoint_client_->CreateThreadSafeProxy(std::move(target), location);
}

void InterfacePtrStateBase::QueryVersion(
    base::OnceCallback<void(uint32_t)> callback) {
  // It is safe to capture |this| because the callback won't be run after this
  // object goes away.
  endpoint_client_->QueryVersion(
      base::BindOnce(&InterfacePtrStateBase::OnQueryVersion,
                     base::Unretained(this), std::move(callback)));
}

void InterfacePtrStateBase::RequireVersion(uint32_t version) {
  if (version <= version_) {
    return;
  }

  version_ = version;
  endpoint_client_->RequireVersion(version);
}

void InterfacePtrStateBase::PauseReceiverUntilFlushCompletes(
    PendingFlush flush) {
  router_->PausePeerUntilFlushCompletes(std::move(flush));
}

void InterfacePtrStateBase::FlushAsync(AsyncFlusher flusher) {
  router_->FlushAsync(std::move(flusher));
}

void InterfacePtrStateBase::FlushForTesting() {
  endpoint_client_->FlushForTesting();
}

void InterfacePtrStateBase::FlushAsyncForTesting(base::OnceClosure callback) {
  endpoint_client_->FlushAsyncForTesting(std::move(callback));
}

void InterfacePtrStateBase::CloseWithReason(uint32_t custom_reason,
                                            std::string_view description) {
  endpoint_client_->CloseWithReason(custom_reason, description);
}

void InterfacePtrStateBase::SetFilter(std::unique_ptr<MessageFilter> filter) {
  endpoint_client_->SetFilter(std::move(filter));
}

void InterfacePtrStateBase::set_connection_error_handler(
    base::OnceClosure error_handler) {
  DCHECK(endpoint_client_);
  endpoint_client_->set_connection_error_handler(std::move(error_handler));
}

void InterfacePtrStateBase::set_connection_error_with_reason_handler(
    ConnectionErrorWithReasonCallback error_handler) {
  DCHECK(endpoint_client_);
  endpoint_client_->set_connection_error_with_reason_handler(
      std::move(error_handler));
}

void InterfacePtrStateBase::set_idle_handler(base::TimeDelta timeout,
                                             base::RepeatingClosure handler) {
  DCHECK(endpoint_client_);
  endpoint_client_->SetIdleHandler(timeout, std::move(handler));
}

unsigned int InterfacePtrStateBase::GetNumUnackedMessagesForTesting() const {
  return endpoint_client_->GetNumUnackedMessagesForTesting();
}

AssociatedGroup* InterfacePtrStateBase::associated_group() {
  return endpoint_client_->associated_group();
}

void InterfacePtrStateBase::EnableTestingMode() {
  router_->EnableTestingMode();
}

void InterfacePtrStateBase::RaiseError() {
  endpoint_client_->RaiseError();
}

void InterfacePtrStateBase::Swap(InterfacePtrStateBase* other) {
  using std::swap;
  swap(other->router_, router_);
  swap(other->endpoint_client_, endpoint_client_);
  swap(other->version_, version_);
}

NOINLINE MessageReceiverWithResponder* InterfacePtrStateBase::Bind(
    PendingRemoteState* remote_state,
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    bool passes_associated_kinds,
    bool has_sync_methods,
    bool has_uninterruptable_methods,
    MessageValidatorFunc payload_validator,
    const char* interface_name,
    MessageToMethodInfoCallback method_info_callback,
    MessageToMethodNameCallback method_name_callback) {
  DCHECK(!router_);
  DCHECK(!endpoint_client_);
  DCHECK_EQ(0u, version_);
  // Handled here rather than in Remote<T>::Bind() to avoid duplicating the
  // check across every interface template instantiation. Passing an invalid
  // pipe (e.g. via NullRemote) is a supported no-op that returns a null
  // responder, leaving the remote unbound.
  if (!remote_state->pipe.is_valid()) {
    return nullptr;
  }

  version_ = remote_state->version;
  remote_state->version = 0;
  auto runner =
      GetTaskRunnerToUseFromUserProvidedTaskRunner(std::move(task_runner));

  MultiplexRouter::Config config =
      (passes_associated_kinds || has_uninterruptable_methods)
          ? MultiplexRouter::MULTI_INTERFACE
          : (has_sync_methods
                 ? MultiplexRouter::SINGLE_INTERFACE_WITH_SYNC_METHODS
                 : MultiplexRouter::SINGLE_INTERFACE);
  router_ = MultiplexRouter::Create(std::move(remote_state->pipe), config, true,
                                    runner, interface_name);
  endpoint_client_ = std::make_unique<InterfaceEndpointClient>(
      router_->CreateLocalEndpointHandle(kPrimaryInterfaceId), nullptr,
      payload_validator,
      /* sync_method_ordinals= */ base::span<const uint32_t>(),
      std::move(runner),
      // The version is only queried from the client so the value passed here
      // will not be used.
      0u, interface_name, method_info_callback, method_name_callback);

  // Note that we defer this until after attaching the endpoint. This is in case
  // `runner` does not run tasks in the current sequence but MultiplexRouter is
  // in SINGLE_INTERFACE mode. In that case, MultiplexRouter elides some
  // internal synchronization, so we need to ensure that messages aren't
  // processed by the router before the endpoint above is fully attached.
  router_->StartReceiving();

  return endpoint_client_.get();
}

NOINLINE MessageReceiverWithResponder* InterfacePtrStateBase::BindNewPipe(
    PendingReceiverState* receiver_state,
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    bool passes_associated_kinds,
    bool has_sync_methods,
    bool has_uninterruptable_methods,
    MessageValidatorFunc payload_validator,
    const char* interface_name,
    MessageToMethodInfoCallback method_info_callback,
    MessageToMethodNameCallback method_name_callback) {
  MessagePipe pipe;
  receiver_state->pipe = std::move(pipe.handle1);
  PendingRemoteState remote_state(std::move(pipe.handle0), 0u);
  return Bind(&remote_state, std::move(task_runner), passes_associated_kinds,
              has_sync_methods, has_uninterruptable_methods, payload_validator,
              interface_name, method_info_callback, method_name_callback);
}

PendingRemoteState InterfacePtrStateBase::Unbind() {
  return PendingRemoteState(PassMessagePipe(), version());
}

ScopedMessagePipeHandle InterfacePtrStateBase::PassMessagePipe() {
  endpoint_client_.reset();
  return router_ ? router_->PassMessagePipe() : ScopedMessagePipeHandle();
}

void InterfacePtrStateBase::OnQueryVersion(
    base::OnceCallback<void(uint32_t)> callback,
    uint32_t version) {
  version_ = version;
  std::move(callback).Run(version);
}

}  // namespace internal
}  // namespace mojo
