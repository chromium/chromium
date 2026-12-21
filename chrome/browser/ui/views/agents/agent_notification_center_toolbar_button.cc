// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_notification_center_toolbar_button.h"

#include <utility>

#include "chrome/browser/ui/color/chrome_color_id.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/events/event.h"
#include "ui/gfx/text_constants.h"

namespace agents {

AgentNotificationCenterToolbarButton::AgentNotificationCenterToolbarButton(
    PressedCallback callback,
    base::RepeatingClosure press_started_callback)
    : ToolbarButton(std::move(callback)),
      AgentNotificationCenterButtonBase(std::move(press_started_callback)) {
  SetHorizontalAlignment(gfx::ALIGN_LEFT);
  InitLabelButton();
}

AgentNotificationCenterToolbarButton::~AgentNotificationCenterToolbarButton() =
    default;

views::LabelButton* AgentNotificationCenterToolbarButton::GetLabelButton() {
  return this;
}

void AgentNotificationCenterToolbarButton::UpdateIcon() {
  UpdateStatusIcon();
}

void AgentNotificationCenterToolbarButton::Layout(PassKey) {
  LayoutSuperclass<ToolbarButton>(this);
  LayoutSpinner(image_container_view()->bounds());
}

void AgentNotificationCenterToolbarButton::AddedToWidget() {
  SetDefaultBackgroundColorId(kColorToolbarGlicButtonBackgroundDefault);
  ToolbarButton::AddedToWidget();
  UpdateSpinnerAnimation();
}

void AgentNotificationCenterToolbarButton::RemovedFromWidget() {
  StopSpinnerAnimation();
  ToolbarButton::RemovedFromWidget();
}

void AgentNotificationCenterToolbarButton::VisibilityChanged(
    views::View* starting_from,
    bool is_visible) {
  ToolbarButton::VisibilityChanged(starting_from, is_visible);
  UpdateSpinnerAnimation();
}

bool AgentNotificationCenterToolbarButton::OnMousePressed(
    const ui::MouseEvent& event) {
  HandlePressStarted();
  return ToolbarButton::OnMousePressed(event);
}

void AgentNotificationCenterToolbarButton::OnGestureEvent(
    ui::GestureEvent* event) {
  if (event->type() == ui::EventType::kGestureTapDown) {
    HandlePressStarted();
  }
  ToolbarButton::OnGestureEvent(event);
}

int AgentNotificationCenterToolbarButton::GetStatusIconSize() const {
  return GetIconSize();
}

ui::ColorId AgentNotificationCenterToolbarButton::GetStatusIconColorId() {
  return ui::kColorSysPrimary;
}

BEGIN_METADATA(AgentNotificationCenterToolbarButton)
END_METADATA

}  // namespace agents
