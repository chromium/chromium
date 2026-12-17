// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_XX_PIP_SHELL_H_
#define UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_XX_PIP_SHELL_H_

#include <string>

#include "ui/ozone/platform/wayland/test/global_object.h"
#include "ui/ozone/platform/wayland/test/server_object.h"

struct wl_resource;

namespace wl {

// Manages the xx_pip_shell_v1 global.
class TestXxPipShell : public GlobalObject {
 public:
  TestXxPipShell();
  TestXxPipShell(const TestXxPipShell&) = delete;
  TestXxPipShell& operator=(const TestXxPipShell&) = delete;
  ~TestXxPipShell() override;
};

// Manages an xx_pip_v1 object.
class TestXxPip : public ServerObject {
 public:
  explicit TestXxPip(wl_resource* resource);
  TestXxPip(const TestXxPip&) = delete;
  TestXxPip& operator=(const TestXxPip&) = delete;
  ~TestXxPip() override;

  const std::string& app_id() const { return app_id_; }
  void set_app_id(const std::string& app_id) { app_id_ = app_id; }

 private:
  std::string app_id_;
};

}  // namespace wl

#endif  // UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_XX_PIP_SHELL_H_
