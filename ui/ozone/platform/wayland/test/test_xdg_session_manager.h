// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_XDG_SESSION_MANAGER_H_
#define UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_XDG_SESSION_MANAGER_H_

#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "ui/ozone/platform/wayland/test/global_object.h"

namespace wl {

// Manages xdg_session_manager_v1 global. Sessions requested with an id are
// always restored, and the others are created with `kTestSessionId`. Toplevel
// requests are recorded in `requests()`, e.g. "restore_toplevel 1".
class TestXdgSessionManager : public GlobalObject {
 public:
  static constexpr char kTestSessionId[] = "test-session";

  TestXdgSessionManager();
  TestXdgSessionManager(const TestXdgSessionManager&) = delete;
  TestXdgSessionManager& operator=(const TestXdgSessionManager&) = delete;
  ~TestXdgSessionManager() override;

  std::vector<std::string>& requests() { return requests_; }
  std::vector<std::string>& session_requests() { return session_requests_; }
  wl_resource* last_created_session() const { return last_created_session_; }
  void set_last_created_session(wl_resource* resource) {
    last_created_session_ = resource;
  }

 private:
  std::vector<std::string> requests_;
  std::vector<std::string> session_requests_;
  raw_ptr<wl_resource> last_created_session_ = nullptr;
};

}  // namespace wl

#endif  // UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_XDG_SESSION_MANAGER_H_
