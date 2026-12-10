// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_TEST_MOCK_XDG_DIALOG_V1_H_
#define UI_OZONE_PLATFORM_WAYLAND_TEST_MOCK_XDG_DIALOG_V1_H_

#include "base/memory/raw_ptr.h"
#include "ui/ozone/platform/wayland/test/global_object.h"
#include "ui/ozone/platform/wayland/test/server_object.h"

namespace wl {

class MockXdgWmDialogV1;

class MockXdgDialogV1 : public ServerObject {
 public:
  explicit MockXdgDialogV1(wl_resource* resource);
  MockXdgDialogV1(const MockXdgDialogV1&) = delete;
  MockXdgDialogV1& operator=(const MockXdgDialogV1&) = delete;
  ~MockXdgDialogV1() override;

  bool is_modal() const { return is_modal_; }
  void set_is_modal(bool is_modal) { is_modal_ = is_modal; }
  void set_wm_dialog(MockXdgWmDialogV1* wm_dialog) { wm_dialog_ = wm_dialog; }

 private:
  bool is_modal_ = false;
  raw_ptr<MockXdgWmDialogV1> wm_dialog_ = nullptr;
};

class MockXdgWmDialogV1 : public GlobalObject {
 public:
  MockXdgWmDialogV1();
  MockXdgWmDialogV1(const MockXdgWmDialogV1&) = delete;
  MockXdgWmDialogV1& operator=(const MockXdgWmDialogV1&) = delete;
  ~MockXdgWmDialogV1() override;

  MockXdgDialogV1* dialog() const { return dialog_; }
  void set_dialog(MockXdgDialogV1* dialog) { dialog_ = dialog; }

  void OnDialogDestroyed(MockXdgDialogV1* dialog) {
    if (dialog_ == dialog) {
      dialog_ = nullptr;
    }
  }

 private:
  raw_ptr<MockXdgDialogV1> dialog_ = nullptr;
};

}  // namespace wl

#endif  // UI_OZONE_PLATFORM_WAYLAND_TEST_MOCK_XDG_DIALOG_V1_H_
