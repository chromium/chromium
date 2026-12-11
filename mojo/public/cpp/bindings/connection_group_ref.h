// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_PUBLIC_CPP_BINDINGS_CONNECTION_GROUP_REF_H_
#define MOJO_PUBLIC_CPP_BINDINGS_CONNECTION_GROUP_REF_H_

#include <utility>

#include "base/compiler_specific.h"
#include "base/component_export.h"
#include "base/memory/raw_ptr_exclusion.h"

namespace mojo {

class ConnectionGroup;

// A single strong reference to a ConnectionGroup. May be freely moved and
// copied. Keeping this class pointer-sized (8 bytes on 64-bit) allows
// PendingReceiverState to fit in 16 bytes (two CPU registers).
class COMPONENT_EXPORT(MOJO_CPP_BINDINGS_BASE) TRIVIAL_ABI ConnectionGroupRef {
 public:
  constexpr ConnectionGroupRef() = default;
  ConnectionGroupRef(const ConnectionGroupRef&);
  ConnectionGroupRef(ConnectionGroupRef&& other) noexcept
      : group_(std::exchange(other.group_, nullptr)) {}
  ~ConnectionGroupRef() { reset(); }

  ConnectionGroupRef& operator=(const ConnectionGroupRef&);
  ConnectionGroupRef& operator=(ConnectionGroupRef&& other) noexcept {
    if (this != &other) {
      if (ConnectionGroup* old_group = std::exchange(
              group_, std::exchange(other.group_, nullptr))) [[unlikely]] {
        Release(old_group);
      }
    }
    return *this;
  }

  explicit operator bool() const { return group_ != nullptr; }
  ConnectionGroup* get() const { return group_; }

  void reset() {
    if (group_) [[unlikely]] {
      Release(std::exchange(group_, nullptr));
    }
  }

 private:
  friend class ConnectionGroup;

  explicit ConnectionGroupRef(ConnectionGroup* group);

  static void Release(ConnectionGroup* group);

  // RAW_PTR_EXCLUSION: Owning ref-counted pointer (equivalent to
  // scoped_refptr); avoids BackupRefPtr overhead and preserves TRIVIAL_ABI
  // across PendingReceiver call sites.
  RAW_PTR_EXCLUSION ConnectionGroup* group_ = nullptr;
};

// Keep ConnectionGroupRef pointer-sized so PendingReceiverState fits in two
// registers and PendingReceiver<T> can be passed in registers rather than on
// the stack, reducing binary size.
static_assert(sizeof(ConnectionGroupRef) == sizeof(void*));

}  // namespace mojo

#endif  // MOJO_PUBLIC_CPP_BINDINGS_CONNECTION_GROUP_REF_H_
