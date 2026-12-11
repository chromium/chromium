// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_PUBLIC_CPP_BINDINGS_LIB_PENDING_REMOTE_STATE_H_
#define MOJO_PUBLIC_CPP_BINDINGS_LIB_PENDING_REMOTE_STATE_H_

#include <stdint.h>

#include <utility>

#include "base/component_export.h"
#include "mojo/public/cpp/system/message_pipe.h"

namespace mojo {
namespace internal {

// Generic state owned by every templated InterfacePtrInfo or PendingRemote
// instance.
struct COMPONENT_EXPORT(MOJO_CPP_BINDINGS_BASE) MOJO_MOVE_ONLY_TRIVIAL_ABI
    PendingRemoteState {
 public:
  inline PendingRemoteState();
  inline PendingRemoteState(ScopedMessagePipeHandle pipe, uint32_t version);
  PendingRemoteState(const PendingRemoteState&) = delete;
  inline PendingRemoteState(PendingRemoteState&&) noexcept;
  inline ~PendingRemoteState() = default;

  PendingRemoteState& operator=(const PendingRemoteState&) = delete;
  PendingRemoteState& operator=(PendingRemoteState&&) noexcept;

  void reset();

  ScopedMessagePipeHandle pipe;
  uint32_t version = 0;
};

inline PendingRemoteState::PendingRemoteState() = default;

inline PendingRemoteState::PendingRemoteState(ScopedMessagePipeHandle pipe,
                                              uint32_t version)
    : pipe(std::move(pipe)), version(version) {}

inline PendingRemoteState::PendingRemoteState(PendingRemoteState&&) noexcept =
    default;

// Keep PendingRemoteState within two words so PendingRemote<T> can be passed
// and returned in registers rather than spilling to the stack, which
// significantly reduces binary size.
static_assert(sizeof(PendingRemoteState) <= 2 * sizeof(uintptr_t));

}  // namespace internal
}  // namespace mojo

#endif  // MOJO_PUBLIC_CPP_BINDINGS_LIB_PENDING_REMOTE_STATE_H_
