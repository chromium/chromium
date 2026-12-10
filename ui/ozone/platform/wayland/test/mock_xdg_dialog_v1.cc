// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/test/mock_xdg_dialog_v1.h"

#include <wayland-server-core.h>
#include <xdg-dialog-v1-server-protocol.h>

#include "ui/ozone/platform/wayland/test/server_object.h"

namespace wl {

namespace {

constexpr uint32_t kXdgWmDialogVersion = 1;

void SetModal(wl_client* client, wl_resource* resource) {
  auto* dialog = GetUserDataAs<MockXdgDialogV1>(resource);
  dialog->set_is_modal(true);
}

void UnsetModal(wl_client* client, wl_resource* resource) {
  auto* dialog = GetUserDataAs<MockXdgDialogV1>(resource);
  dialog->set_is_modal(false);
}

const struct xdg_dialog_v1_interface kMockXdgDialogV1Impl = {
    &DestroyResource,
    &SetModal,
    &UnsetModal,
};

void GetXdgDialog(wl_client* client,
                  wl_resource* resource,
                  uint32_t id,
                  wl_resource* toplevel) {
  wl_resource* dialog_resource = CreateResourceWithImpl<MockXdgDialogV1>(
      client, &xdg_dialog_v1_interface, wl_resource_get_version(resource),
      &kMockXdgDialogV1Impl, id);
  if (!dialog_resource) {
    return;
  }

  auto* wm_dialog = GetUserDataAs<MockXdgWmDialogV1>(resource);
  auto* dialog = GetUserDataAs<MockXdgDialogV1>(dialog_resource);
  dialog->set_wm_dialog(wm_dialog);
  wm_dialog->set_dialog(dialog);
}

const struct xdg_wm_dialog_v1_interface kMockXdgWmDialogV1Impl = {
    &DestroyResource,
    &GetXdgDialog,
};

}  // namespace

MockXdgDialogV1::MockXdgDialogV1(wl_resource* resource)
    : ServerObject(resource) {}

MockXdgDialogV1::~MockXdgDialogV1() {
  if (wm_dialog_) {
    wm_dialog_->OnDialogDestroyed(this);
  }
}

MockXdgWmDialogV1::MockXdgWmDialogV1()
    : GlobalObject(&xdg_wm_dialog_v1_interface,
                   &kMockXdgWmDialogV1Impl,
                   kXdgWmDialogVersion) {}

MockXdgWmDialogV1::~MockXdgWmDialogV1() = default;

}  // namespace wl
