// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/key_press_handler_registration.h"

#include <utility>

#include "content/public/browser/render_frame_host.h"

namespace autofill {

KeyPressHandlerRegistration::KeyPressHandlerRegistration() = default;

KeyPressHandlerRegistration::~KeyPressHandlerRegistration() {
  Unregister();
}

void KeyPressHandlerRegistration::Register(
    content::GlobalRenderFrameHostId rfh_id,
    KeyPressHandler handler) {
  Unregister();
  if (auto* rfh = content::RenderFrameHost::FromID(rfh_id)) {
    rfh_ = rfh_id;
    handler_ = std::move(handler);
    rfh->GetRenderWidgetHost()->AddKeyPressEventCallback(handler_);
  }
}

void KeyPressHandlerRegistration::Unregister() {
  if (auto* rfh = content::RenderFrameHost::FromID(rfh_)) {
    rfh->GetRenderWidgetHost()->RemoveKeyPressEventCallback(handler_);
  }
  rfh_ = {};
  handler_.Reset();
}

}  // namespace autofill
