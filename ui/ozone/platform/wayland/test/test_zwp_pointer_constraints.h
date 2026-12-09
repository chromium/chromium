// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_ZWP_POINTER_CONSTRAINTS_H_
#define UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_ZWP_POINTER_CONSTRAINTS_H_

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "ui/ozone/platform/wayland/test/global_object.h"
#include "ui/ozone/platform/wayland/test/server_object.h"

struct wl_resource;

namespace wl {

class TestZwpPointerConstraints;

class TestZwpLockedPointer : public ServerObject {
 public:
  TestZwpLockedPointer(wl_resource* resource,
                       base::WeakPtr<TestZwpPointerConstraints> constraints);
  TestZwpLockedPointer(const TestZwpLockedPointer&) = delete;
  TestZwpLockedPointer& operator=(const TestZwpLockedPointer&) = delete;
  ~TestZwpLockedPointer() override;

  void SendLocked();
  void SendUnlocked();

 private:
  base::WeakPtr<TestZwpPointerConstraints> constraints_;
};

// Manages the zwp_pointer_constraints_v1 global object.
class TestZwpPointerConstraints : public GlobalObject {
 public:
  TestZwpPointerConstraints();
  TestZwpPointerConstraints(const TestZwpPointerConstraints&) = delete;
  TestZwpPointerConstraints& operator=(const TestZwpPointerConstraints&) =
      delete;
  ~TestZwpPointerConstraints() override;

  TestZwpLockedPointer* locked_pointer() const { return locked_pointer_; }
  void set_locked_pointer(TestZwpLockedPointer* locked_pointer) {
    locked_pointer_ = locked_pointer;
  }

  base::WeakPtr<TestZwpPointerConstraints> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  raw_ptr<TestZwpLockedPointer> locked_pointer_ = nullptr;
  base::WeakPtrFactory<TestZwpPointerConstraints> weak_ptr_factory_{this};
};

}  // namespace wl

#endif  // UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_ZWP_POINTER_CONSTRAINTS_H_
