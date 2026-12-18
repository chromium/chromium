// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_notification_center_toolbar_button.h"

#include <utility>

#include "base/notimplemented.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "ui/base/metadata/metadata_impl_macros.h"

namespace agents {

AgentNotificationCenterToolbarButton::AgentNotificationCenterToolbarButton(
    PressedCallback callback,
    base::RepeatingClosure press_started_callback)
    : ToolbarButton(std::move(callback)),
      AgentNotificationCenterButtonBase(std::move(press_started_callback)) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

AgentNotificationCenterToolbarButton::~AgentNotificationCenterToolbarButton() =
    default;

views::LabelButton* AgentNotificationCenterToolbarButton::GetLabelButton() {
  return this;
}

void AgentNotificationCenterToolbarButton::UpdateIcon() {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

void AgentNotificationCenterToolbarButton::Layout(PassKey) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

void AgentNotificationCenterToolbarButton::AddedToWidget() {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  ToolbarButton::AddedToWidget();
}

void AgentNotificationCenterToolbarButton::RemovedFromWidget() {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  ToolbarButton::RemovedFromWidget();
}

void AgentNotificationCenterToolbarButton::VisibilityChanged(
    views::View* starting_from,
    bool is_visible) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  ToolbarButton::VisibilityChanged(starting_from, is_visible);
}

bool AgentNotificationCenterToolbarButton::OnMousePressed(
    const ui::MouseEvent& event) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  return ToolbarButton::OnMousePressed(event);
}

void AgentNotificationCenterToolbarButton::OnGestureEvent(
    ui::GestureEvent* event) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  ToolbarButton::OnGestureEvent(event);
}

int AgentNotificationCenterToolbarButton::GetStatusIconSize() const {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  return 0;
}

ui::ColorId AgentNotificationCenterToolbarButton::GetStatusIconColorId() {
  return kColorToolbarButtonIcon;
}

BEGIN_METADATA(AgentNotificationCenterToolbarButton)
END_METADATA

}  // namespace agents
