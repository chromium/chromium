// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_ZWP_RELATIVE_POINTER_MANAGER_H_
#define UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_ZWP_RELATIVE_POINTER_MANAGER_H_

#include <cstdint>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "ui/ozone/platform/wayland/test/global_object.h"
#include "ui/ozone/platform/wayland/test/server_object.h"

struct wl_resource;

namespace wl {

class TestZwpRelativePointerManager;

class TestZwpRelativePointer : public ServerObject {
 public:
  TestZwpRelativePointer(wl_resource* resource,
                         base::WeakPtr<TestZwpRelativePointerManager> manager);
  TestZwpRelativePointer(const TestZwpRelativePointer&) = delete;
  TestZwpRelativePointer& operator=(const TestZwpRelativePointer&) = delete;
  ~TestZwpRelativePointer() override;

  void SendRelativeMotion(uint32_t utime_hi,
                          uint32_t utime_lo,
                          double dx,
                          double dy,
                          double dx_unaccel,
                          double dy_unaccel);

 private:
  base::WeakPtr<TestZwpRelativePointerManager> manager_;
};

// Manages the zwp_relative_pointer_manager_v1 global object.
class TestZwpRelativePointerManager : public GlobalObject {
 public:
  TestZwpRelativePointerManager();
  TestZwpRelativePointerManager(const TestZwpRelativePointerManager&) = delete;
  TestZwpRelativePointerManager& operator=(
      const TestZwpRelativePointerManager&) = delete;
  ~TestZwpRelativePointerManager() override;

  TestZwpRelativePointer* relative_pointer() const { return relative_pointer_; }
  void set_relative_pointer(TestZwpRelativePointer* relative_pointer) {
    relative_pointer_ = relative_pointer;
  }

  base::WeakPtr<TestZwpRelativePointerManager> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  raw_ptr<TestZwpRelativePointer> relative_pointer_ = nullptr;
  base::WeakPtrFactory<TestZwpRelativePointerManager> weak_ptr_factory_{this};
};

}  // namespace wl

#endif  // UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_ZWP_RELATIVE_POINTER_MANAGER_H_
