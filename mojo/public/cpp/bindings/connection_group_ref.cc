// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mojo/public/cpp/bindings/connection_group_ref.h"

#include "base/compiler_specific.h"
#include "mojo/public/cpp/bindings/connection_group.h"

namespace mojo {

ConnectionGroupRef::ConnectionGroupRef(const ConnectionGroupRef& other)
    : group_(other.group_) {
  if (group_) {
    group_->AddRef();
    group_->AddGroupRef();
  }
}

ConnectionGroupRef& ConnectionGroupRef::operator=(
    const ConnectionGroupRef& other) {
  *this = ConnectionGroupRef(other);
  return *this;
}

// static
NOINLINE void ConnectionGroupRef::Release(ConnectionGroup* group) {
  group->ReleaseGroupRef();
  group->Release();
}

ConnectionGroupRef::ConnectionGroupRef(ConnectionGroup* group) : group_(group) {
  group_->AddRef();
  group_->AddGroupRef();
}

}  // namespace mojo
