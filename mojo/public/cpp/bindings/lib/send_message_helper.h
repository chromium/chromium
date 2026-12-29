// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_PUBLIC_CPP_BINDINGS_LIB_SEND_MESSAGE_HELPER_H_
#define MOJO_PUBLIC_CPP_BINDINGS_LIB_SEND_MESSAGE_HELPER_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/component_export.h"
#include "base/dcheck_is_on.h"
#include "base/memory/stack_allocated.h"
#include "mojo/public/cpp/bindings/message.h"

namespace mojo {
namespace internal {

class ResponderThunk;

// Stack-allocated storage for an outgoing serialized `Message` whose
// destruction is performed inside the out-of-line `SendMojoMessage()` or
// `ProxyToResponder::SendResponse()` helper that consumes it. Because Chromium
// builds with `-fno-exceptions` and generated proxy/responder methods have no
// early returns between constructing `message` and sending it, destroying the
// `Message` once inside the send helper avoids emitting `~Message()` calls and
// extra callee-saved register spills across thousands of generated methods.
class OutgoingMessageStorage {
  STACK_ALLOCATED();

 public:
  // Explicit overloads (rather than a variadic template) ensure `{sizeof(...),
  // version}` converts from `size_t` to `uint32_t` as a constant expression at
  // the call site without triggering `-Wshorten-64-to-32` in Blink targets.
  OutgoingMessageStorage(uint32_t name,
                         uint32_t flags,
                         StructHeader payload_header)
      : message_(name, flags, payload_header) {}

  OutgoingMessageStorage(uint32_t name,
                         uint32_t flags,
                         MojoCreateMessageFlags create_message_flags,
                         size_t estimated_payload_size,
                         StructHeader payload_header)
      : message_(name,
                 flags,
                 create_message_flags,
                 estimated_payload_size,
                 payload_header) {}

  OutgoingMessageStorage(const OutgoingMessageStorage&) = delete;
  OutgoingMessageStorage& operator=(const OutgoingMessageStorage&) = delete;

  // Intentionally empty when `!DCHECK_IS_ON()` so callers emit no teardown
  // code; callers must pass this object to `SendMojoMessage()` or
  // `ProxyToResponder::SendResponse()`.
  ~OutgoingMessageStorage() {
#if DCHECK_IS_ON()
    DCHECK(destroyed_);
#endif
  }

  Message& get() LIFETIME_BOUND {
#if DCHECK_IS_ON()
    DCHECK(!destroyed_);
#endif
    return message_;
  }

  void Destroy() {
    get().~Message();
#if DCHECK_IS_ON()
    destroyed_ = true;
#endif
  }

 private:
  // Use a union rather than a byte array so `-fstack-protector` does not treat
  // every generated caller as having a stack character buffer.
  union {
    Message message_;
  };
#if DCHECK_IS_ON()
  // Guarded to avoid a per-call-site store and extra stack padding in
  // non-DCHECK builds (which also requires guarding the `DCHECK()`s above,
  // since `DCHECK()` still type-checks its condition when disabled).
  bool destroyed_ = false;
#endif
};

// Helpers to send a given mojo message to a given receiver.
// Extracted in a separate function to ensure that operations like emitting
// trace events can be performed without affecting the binary size of the
// generated bindings. Overloads taking `OutgoingMessageStorage&` also destroy
// the contained `Message` before returning.
COMPONENT_EXPORT(MOJO_CPP_BINDINGS)
void SendMojoMessage(MessageReceiverWithResponder& receiver,
                     Message& message,
                     std::unique_ptr<MessageReceiver> responder);

COMPONENT_EXPORT(MOJO_CPP_BINDINGS)
void SendMojoMessage(MessageReceiverWithResponder& receiver,
                     OutgoingMessageStorage& message,
                     std::unique_ptr<MessageReceiver> responder);

COMPONENT_EXPORT(MOJO_CPP_BINDINGS)
void SendMojoMessage(MessageReceiver& receiver,
                     OutgoingMessageStorage& message);

COMPONENT_EXPORT(MOJO_CPP_BINDINGS)
void SendMojoMessage(ResponderThunk& responder, Message& message);

}  // namespace internal
}  // namespace mojo

#endif  // MOJO_PUBLIC_CPP_BINDINGS_LIB_SEND_MESSAGE_HELPER_H_
