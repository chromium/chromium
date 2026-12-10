// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_modal/test_web_contents_modal_dialog_host.h"

#include "ui/gfx/geometry/point.h"

namespace web_modal {

TestWebContentsModalDialogHost::TestWebContentsModalDialogHost(
    gfx::NativeView host_view)
    : host_view_(host_view) {}

TestWebContentsModalDialogHost::~TestWebContentsModalDialogHost() {
  observer_list_.Notify(&ModalDialogHostObserver::OnHostDestroying);
}

gfx::Size TestWebContentsModalDialogHost::GetMaximumDialogSize() {
  return max_dialog_size_;
}

gfx::NativeView TestWebContentsModalDialogHost::GetHostView() const {
  return host_view_;
}

gfx::Point TestWebContentsModalDialogHost::GetDialogPosition(
    const gfx::Size& size) {
  return gfx::Point();
}

void TestWebContentsModalDialogHost::AddObserver(
    ModalDialogHostObserver* observer) {
  observer_list_.AddObserver(observer);
}

void TestWebContentsModalDialogHost::RemoveObserver(
    ModalDialogHostObserver* observer) {
  observer_list_.RemoveObserver(observer);
}

void TestWebContentsModalDialogHost::NotifyPositionRequiresUpdate() {
  observer_list_.Notify(&ModalDialogHostObserver::OnPositionRequiresUpdate);
}

}  // namespace web_modal
