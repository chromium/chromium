// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/test/test_zwp_relative_pointer_manager.h"

#include <relative-pointer-unstable-v1-server-protocol.h>
#include <wayland-server-core.h>

#include <utility>

#include "base/functional/callback_helpers.h"

namespace wl {

namespace {

constexpr uint32_t kInterfaceVersion = 1;

constexpr struct zwp_relative_pointer_v1_interface kRelativePointerImpl = {
    .destroy = DestroyResource,
};

void GetRelativePointer(wl_client* client,
                        wl_resource* resource,
                        uint32_t id,
                        wl_resource* pointer) {
  auto* manager = GetUserDataAs<TestZwpRelativePointerManager>(resource);
  wl_resource* relative_resource =
      CreateResourceWithImpl<TestZwpRelativePointer>(
          client, &zwp_relative_pointer_v1_interface, kInterfaceVersion,
          &kRelativePointerImpl, id, base::NullCallback(),
          manager->GetWeakPtr());
  if (relative_resource) {
    manager->set_relative_pointer(
        GetUserDataAs<TestZwpRelativePointer>(relative_resource));
  }
}

constexpr struct zwp_relative_pointer_manager_v1_interface
    kRelativePointerManagerImpl = {
        .destroy = DestroyResource,
        .get_relative_pointer = GetRelativePointer,
};

}  // namespace

TestZwpRelativePointer::TestZwpRelativePointer(
    wl_resource* resource,
    base::WeakPtr<TestZwpRelativePointerManager> manager)
    : ServerObject(resource), manager_(std::move(manager)) {}

TestZwpRelativePointer::~TestZwpRelativePointer() {
  if (manager_ && manager_->relative_pointer() == this) {
    manager_->set_relative_pointer(nullptr);
  }
}

void TestZwpRelativePointer::SendRelativeMotion(uint32_t utime_hi,
                                                uint32_t utime_lo,
                                                double dx,
                                                double dy,
                                                double dx_unaccel,
                                                double dy_unaccel) {
  zwp_relative_pointer_v1_send_relative_motion(
      resource(), utime_hi, utime_lo, wl_fixed_from_double(dx),
      wl_fixed_from_double(dy), wl_fixed_from_double(dx_unaccel),
      wl_fixed_from_double(dy_unaccel));
}

TestZwpRelativePointerManager::TestZwpRelativePointerManager()
    : GlobalObject(&zwp_relative_pointer_manager_v1_interface,
                   &kRelativePointerManagerImpl,
                   kInterfaceVersion) {}

TestZwpRelativePointerManager::~TestZwpRelativePointerManager() = default;

}  // namespace wl
