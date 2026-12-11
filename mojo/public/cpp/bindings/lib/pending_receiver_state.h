// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_PUBLIC_CPP_BINDINGS_LIB_PENDING_RECEIVER_STATE_H_
#define MOJO_PUBLIC_CPP_BINDINGS_LIB_PENDING_RECEIVER_STATE_H_

#include <stdint.h>

#include <utility>

#include "base/component_export.h"
#include "mojo/public/cpp/bindings/connection_group_ref.h"
#include "mojo/public/cpp/system/message_pipe.h"

namespace mojo {
namespace internal {

// Generic state owned by every templated InterfaceRequest or PendingReceiver
// instance.
struct COMPONENT_EXPORT(MOJO_CPP_BINDINGS_BASE) MOJO_MOVE_ONLY_TRIVIAL_ABI
    PendingReceiverState {
 public:
  inline PendingReceiverState();
  inline explicit PendingReceiverState(ScopedMessagePipeHandle pipe);
  PendingReceiverState(const PendingReceiverState&) = delete;
  inline PendingReceiverState(PendingReceiverState&&) noexcept;
  inline ~PendingReceiverState() = default;

  PendingReceiverState& operator=(const PendingReceiverState&) = delete;
  PendingReceiverState& operator=(PendingReceiverState&&) noexcept = default;

  void reset();

  ScopedMessagePipeHandle pipe;
  ConnectionGroupRef connection_group;
};

inline PendingReceiverState::PendingReceiverState() = default;

inline PendingReceiverState::PendingReceiverState(ScopedMessagePipeHandle pipe)
    : pipe(std::move(pipe)) {}

inline PendingReceiverState::PendingReceiverState(
    PendingReceiverState&&) noexcept = default;

// Keep PendingReceiverState within two words so PendingReceiver<T> can be
// passed and returned in registers rather than spilling to the stack, which
// significantly reduces binary size.
static_assert(sizeof(PendingReceiverState) <= 2 * sizeof(uintptr_t));

}  // namespace internal
}  // namespace mojo

#endif  // MOJO_PUBLIC_CPP_BINDINGS_LIB_PENDING_RECEIVER_STATE_H_
