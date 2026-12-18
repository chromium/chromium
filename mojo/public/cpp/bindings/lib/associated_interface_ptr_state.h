// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_PUBLIC_CPP_BINDINGS_LIB_ASSOCIATED_INTERFACE_PTR_STATE_H_
#define MOJO_PUBLIC_CPP_BINDINGS_LIB_ASSOCIATED_INTERFACE_PTR_STATE_H_

#include <stdint.h>

#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>

#include "base/check.h"
#include "base/component_export.h"
#include "base/functional/callback_forward.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "mojo/public/cpp/bindings/associated_interface_ptr_info.h"
#include "mojo/public/cpp/bindings/connection_error_callback.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/message_metadata_helpers.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "mojo/public/cpp/bindings/thread_safe_proxy.h"

namespace mojo {

class AssociatedGroup;
class InterfaceEndpointClient;

namespace internal {

class COMPONENT_EXPORT(MOJO_CPP_BINDINGS) AssociatedInterfacePtrStateBase {
 public:
  AssociatedInterfacePtrStateBase();
  AssociatedInterfacePtrStateBase(
      AssociatedInterfacePtrStateBase&& other) noexcept;
  ~AssociatedInterfacePtrStateBase();

  uint32_t version() const { return version_; }

  void QueryVersion(base::OnceCallback<void(uint32_t)> callback);
  void RequireVersion(uint32_t version);
  void FlushForTesting();

  bool is_bound() const { return !!endpoint_client_; }

  bool encountered_error() const;

  void set_connection_error_handler(base::OnceClosure error_handler);

  void set_connection_error_with_reason_handler(
      ConnectionErrorWithReasonCallback error_handler);

  // Returns true if bound and awaiting a response to a message.
  bool has_pending_callbacks() const;

  AssociatedGroup* associated_group();

  void ForwardMessage(Message message);

  scoped_refptr<ThreadSafeProxy> CreateThreadSafeProxy(
      scoped_refptr<ThreadSafeProxy::Target> target,
      const base::Location& location);

 protected:
  void Reset();
  void ResetWithReason(uint32_t custom_reason, std::string_view description);
  void Swap(AssociatedInterfacePtrStateBase* other);
  // Returns a null responder if `handle` is invalid.
  MessageReceiverWithResponder* Bind(
      ScopedInterfaceEndpointHandle handle,
      uint32_t version,
      MessageValidatorFunc validator,
      scoped_refptr<base::SequencedTaskRunner> runner,
      const char* interface_name,
      MessageToMethodInfoCallback method_info_callback,
      MessageToMethodNameCallback method_name_callback);
  MessageReceiverWithResponder* BindNewEndpoint(
      ScopedInterfaceEndpointHandle* out_receiver_handle,
      MessageValidatorFunc validator,
      scoped_refptr<base::SequencedTaskRunner> runner,
      const char* interface_name,
      MessageToMethodInfoCallback method_info_callback,
      MessageToMethodNameCallback method_name_callback);
  ScopedInterfaceEndpointHandle PassHandle();

  InterfaceEndpointClient* endpoint_client() { return endpoint_client_.get(); }

 private:
  void OnQueryVersion(base::OnceCallback<void(uint32_t)> callback,
                      uint32_t version);

  std::unique_ptr<InterfaceEndpointClient> endpoint_client_;
  uint32_t version_ = 0;
};

template <typename Interface>
class AssociatedInterfacePtrState : public AssociatedInterfacePtrStateBase {
 public:
  using Proxy = typename Interface::Proxy_;

  AssociatedInterfacePtrState() = default;
  AssociatedInterfacePtrState(AssociatedInterfacePtrState&&) noexcept = default;
  AssociatedInterfacePtrState(const AssociatedInterfacePtrState&) = delete;
  AssociatedInterfacePtrState& operator=(const AssociatedInterfacePtrState&) =
      delete;
  ~AssociatedInterfacePtrState() = default;

  Proxy* instance() {
    // This will be null if the object is not bound.
    return proxy_.get();
  }

  void Swap(AssociatedInterfacePtrState* other) {
    AssociatedInterfacePtrStateBase::Swap(other);
    std::swap(other->proxy_, proxy_);
  }

  void Reset() {
    proxy_.reset();
    AssociatedInterfacePtrStateBase::Reset();
  }

  void ResetWithReason(uint32_t custom_reason, std::string_view description) {
    proxy_.reset();
    AssociatedInterfacePtrStateBase::ResetWithReason(custom_reason,
                                                     description);
  }

  void Bind(AssociatedInterfacePtrInfo<Interface> info,
            scoped_refptr<base::SequencedTaskRunner> runner) {
    DCHECK(!proxy_);
    // `Bind()` returns null if `info.handle_` is invalid (e.g. when
    // `AssociatedRemote::Bind()` is called with a null
    // `PendingAssociatedRemote`).
    auto* endpoint = AssociatedInterfacePtrStateBase::Bind(
        std::move(info.handle_), info.version(), GetPayloadValidator(),
        std::move(runner), Interface::Name_, Interface::MessageToMethodInfo_,
        Interface::MessageToMethodName_);
    if (endpoint) {
      proxy_ = std::make_unique<Proxy>(endpoint);
    }
  }

  ScopedInterfaceEndpointHandle BindNewEndpoint(
      scoped_refptr<base::SequencedTaskRunner> runner) {
    DCHECK(!proxy_);
    ScopedInterfaceEndpointHandle receiver_handle;
    MessageReceiverWithResponder* endpoint =
        AssociatedInterfacePtrStateBase::BindNewEndpoint(
            &receiver_handle, GetPayloadValidator(), std::move(runner),
            Interface::Name_, Interface::MessageToMethodInfo_,
            Interface::MessageToMethodName_);
    proxy_ = std::make_unique<Proxy>(endpoint);
    return receiver_handle;
  }

  // Unbinds and returns the underlying endpoint info, leaving this object in
  // an unbound state that may be rebound.
  AssociatedInterfacePtrInfo<Interface> PassInterface() {
    proxy_.reset();
    uint32_t ver = version();
    return AssociatedInterfacePtrInfo<Interface>(PassHandle(), ver);
  }

  InterfaceEndpointClient* endpoint_client_for_test() {
    return endpoint_client();
  }

 private:
  static constexpr MessageValidatorFunc GetPayloadValidator() {
    if constexpr (std::is_same_v<typename Interface::ResponseValidator_,
                                 PassThroughFilter>) {
      return nullptr;
    } else {
      return &Interface::ResponseValidator_::Accept;
    }
  }

  std::unique_ptr<Proxy> proxy_;
};

}  // namespace internal
}  // namespace mojo

#endif  // MOJO_PUBLIC_CPP_BINDINGS_LIB_ASSOCIATED_INTERFACE_PTR_STATE_H_
