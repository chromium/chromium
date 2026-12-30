// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_XDG_SESSION_MANAGER_H_
#define UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_XDG_SESSION_MANAGER_H_

#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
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

  // Runs `callback` on the server thread when a session is requested, before
  // the session's `created` or `restored` event is sent.
  void set_on_get_session(base::RepeatingClosure callback) {
    on_get_session_ = std::move(callback);
  }
  void RunOnGetSession() {
    if (on_get_session_) {
      on_get_session_.Run();
    }
  }

 private:
  base::RepeatingClosure on_get_session_;
  std::vector<std::string> requests_;
  std::vector<std::string> session_requests_;
  raw_ptr<wl_resource> last_created_session_ = nullptr;
};

}  // namespace wl

#endif  // UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_XDG_SESSION_MANAGER_H_
