// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/cpp/bindings/lib/pending_remote_state.h"

namespace mojo {
namespace internal {

PendingRemoteState& PendingRemoteState::operator=(
    PendingRemoteState&& other) noexcept {
  reset();
  pipe = std::move(other.pipe);
  version = other.version;
  other.version = 0;
  return *this;
}

void PendingRemoteState::reset() {
  pipe.reset();
  version = 0;
}

}  // namespace internal
}  // namespace mojo
