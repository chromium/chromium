// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/cpp/bindings/lib/associated_interface_ptr_state.h"

#include <stdint.h>

#include <string_view>
#include <utility>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "mojo/public/cpp/bindings/interface_endpoint_client.h"
#include "mojo/public/cpp/bindings/lib/task_runner_helper.h"

namespace mojo {
namespace internal {

NOINLINE AssociatedInterfacePtrStateBase::AssociatedInterfacePtrStateBase() =
    default;

NOINLINE AssociatedInterfacePtrStateBase::AssociatedInterfacePtrStateBase(
    AssociatedInterfacePtrStateBase&& other) noexcept
    : endpoint_client_(std::move(other.endpoint_client_)),
      version_(std::exchange(other.version_, 0u)) {}

NOINLINE AssociatedInterfacePtrStateBase::~AssociatedInterfacePtrStateBase() =
    default;

void AssociatedInterfacePtrStateBase::QueryVersion(
    base::OnceCallback<void(uint32_t)> callback) {
  // It is safe to capture |this| because the callback won't be run after this
  // object goes away.
  endpoint_client_->QueryVersion(
      base::BindOnce(&AssociatedInterfacePtrStateBase::OnQueryVersion,
                     base::Unretained(this), std::move(callback)));
}

void AssociatedInterfacePtrStateBase::RequireVersion(uint32_t version) {
  if (version <= version_) {
    return;
  }

  version_ = version;
  endpoint_client_->RequireVersion(version);
}

void AssociatedInterfacePtrStateBase::OnQueryVersion(
    base::OnceCallback<void(uint32_t)> callback,
    uint32_t version) {
  version_ = version;
  std::move(callback).Run(version);
}

void AssociatedInterfacePtrStateBase::FlushForTesting() {
  endpoint_client_->FlushForTesting();
}

NOINLINE void AssociatedInterfacePtrStateBase::Reset() {
  version_ = 0u;
  endpoint_client_.reset();
}

void AssociatedInterfacePtrStateBase::ResetWithReason(
    uint32_t custom_reason,
    std::string_view description) {
  version_ = 0u;
  auto endpoint_client = std::exchange(endpoint_client_, nullptr);
  if (endpoint_client) {
    endpoint_client->CloseWithReason(custom_reason, description);
  }
}

bool AssociatedInterfacePtrStateBase::encountered_error() const {
  return endpoint_client_ ? endpoint_client_->encountered_error() : false;
}

void AssociatedInterfacePtrStateBase::set_connection_error_handler(
    base::OnceClosure error_handler) {
  DCHECK(endpoint_client_);
  endpoint_client_->set_connection_error_handler(std::move(error_handler));
}

void AssociatedInterfacePtrStateBase::set_connection_error_with_reason_handler(
    ConnectionErrorWithReasonCallback error_handler) {
  DCHECK(endpoint_client_);
  endpoint_client_->set_connection_error_with_reason_handler(
      std::move(error_handler));
}

bool AssociatedInterfacePtrStateBase::has_pending_callbacks() const {
  return endpoint_client_ && endpoint_client_->has_pending_responders();
}

AssociatedGroup* AssociatedInterfacePtrStateBase::associated_group() {
  return endpoint_client_ ? endpoint_client_->associated_group() : nullptr;
}

void AssociatedInterfacePtrStateBase::ForwardMessage(Message message) {
  endpoint_client_->Accept(&message);
}

scoped_refptr<ThreadSafeProxy>
AssociatedInterfacePtrStateBase::CreateThreadSafeProxy(
    scoped_refptr<ThreadSafeProxy::Target> target,
    const base::Location& location) {
  return endpoint_client_->CreateThreadSafeProxy(std::move(target), location);
}

NOINLINE void AssociatedInterfacePtrStateBase::Swap(
    AssociatedInterfacePtrStateBase* other) {
  using std::swap;
  swap(other->endpoint_client_, endpoint_client_);
  swap(other->version_, version_);
}

NOINLINE MessageReceiverWithResponder* AssociatedInterfacePtrStateBase::Bind(
    ScopedInterfaceEndpointHandle handle,
    uint32_t version,
    MessageValidatorFunc validator,
    scoped_refptr<base::SequencedTaskRunner> runner,
    const char* interface_name,
    MessageToMethodInfoCallback method_info_callback,
    MessageToMethodNameCallback method_name_callback) {
  DCHECK(!endpoint_client_);
  DCHECK_EQ(0u, version_);
  // Handled here rather than in AssociatedRemote<T>::Bind() to avoid
  // duplicating the check across every interface template instantiation.
  // Passing an invalid handle (e.g. via NullAssociatedRemote) is a supported
  // no-op that returns a null responder, leaving the remote unbound.
  if (!handle.is_valid()) {
    return nullptr;
  }

  version_ = version;
  // The version is only queried from the client so the value passed here
  // will not be used.
  endpoint_client_ = std::make_unique<InterfaceEndpointClient>(
      std::move(handle), nullptr, validator,
      /*sync_method_ordinals=*/base::span<const uint32_t>(),
      GetTaskRunnerToUseFromUserProvidedTaskRunner(std::move(runner)), 0u,
      interface_name, method_info_callback, method_name_callback);
  return endpoint_client_.get();
}

NOINLINE MessageReceiverWithResponder*
AssociatedInterfacePtrStateBase::BindNewEndpoint(
    ScopedInterfaceEndpointHandle* out_receiver_handle,
    MessageValidatorFunc validator,
    scoped_refptr<base::SequencedTaskRunner> runner,
    const char* interface_name,
    MessageToMethodInfoCallback method_info_callback,
    MessageToMethodNameCallback method_name_callback) {
  ScopedInterfaceEndpointHandle remote_handle;
  ScopedInterfaceEndpointHandle::CreatePairPendingAssociation(
      &remote_handle, out_receiver_handle);
  return Bind(std::move(remote_handle), 0u, validator, std::move(runner),
              interface_name, method_info_callback, method_name_callback);
}

ScopedInterfaceEndpointHandle AssociatedInterfacePtrStateBase::PassHandle() {
  CHECK(!has_pending_callbacks());
  version_ = 0u;
  return std::exchange(endpoint_client_, nullptr)->PassHandle();
}

}  // namespace internal
}  // namespace mojo
