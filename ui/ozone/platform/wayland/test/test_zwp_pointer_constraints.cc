// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/test/test_zwp_pointer_constraints.h"

#include <pointer-constraints-unstable-v1-server-protocol.h>
#include <wayland-server-core.h>

#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/notimplemented.h"

namespace wl {

namespace {

constexpr uint32_t kInterfaceVersion = 1;

void SetCursorPositionHint(wl_client* client,
                           wl_resource* resource,
                           wl_fixed_t surface_x,
                           wl_fixed_t surface_y) {}

void SetRegion(wl_client* client, wl_resource* resource, wl_resource* region) {}

constexpr struct zwp_locked_pointer_v1_interface kLockedPointerImpl = {
    .destroy = DestroyResource,
    .set_cursor_position_hint = SetCursorPositionHint,
    .set_region = SetRegion,
};

void LockPointer(wl_client* client,
                 wl_resource* resource,
                 uint32_t id,
                 wl_resource* surface,
                 wl_resource* pointer,
                 wl_resource* region,
                 uint32_t lifetime) {
  auto* constraints = GetUserDataAs<TestZwpPointerConstraints>(resource);
  wl_resource* locked_resource = CreateResourceWithImpl<TestZwpLockedPointer>(
      client, &zwp_locked_pointer_v1_interface, kInterfaceVersion,
      &kLockedPointerImpl, id, base::NullCallback(), constraints->GetWeakPtr());
  if (locked_resource) {
    constraints->set_locked_pointer(
        GetUserDataAs<TestZwpLockedPointer>(locked_resource));
  }
}

void ConfinePointer(wl_client* client,
                    wl_resource* resource,
                    uint32_t id,
                    wl_resource* surface,
                    wl_resource* pointer,
                    wl_resource* region,
                    uint32_t lifetime) {
  NOTIMPLEMENTED_LOG_ONCE();
}

constexpr struct zwp_pointer_constraints_v1_interface kPointerConstraintsImpl =
    {
        .destroy = DestroyResource,
        .lock_pointer = LockPointer,
        .confine_pointer = ConfinePointer,
};

}  // namespace

TestZwpLockedPointer::TestZwpLockedPointer(
    wl_resource* resource,
    base::WeakPtr<TestZwpPointerConstraints> constraints)
    : ServerObject(resource), constraints_(std::move(constraints)) {}

TestZwpLockedPointer::~TestZwpLockedPointer() {
  if (constraints_ && constraints_->locked_pointer() == this) {
    constraints_->set_locked_pointer(nullptr);
  }
}

void TestZwpLockedPointer::SendLocked() {
  zwp_locked_pointer_v1_send_locked(resource());
}

void TestZwpLockedPointer::SendUnlocked() {
  zwp_locked_pointer_v1_send_unlocked(resource());
}

TestZwpPointerConstraints::TestZwpPointerConstraints()
    : GlobalObject(&zwp_pointer_constraints_v1_interface,
                   &kPointerConstraintsImpl,
                   kInterfaceVersion) {}

TestZwpPointerConstraints::~TestZwpPointerConstraints() = default;

}  // namespace wl
