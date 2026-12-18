// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_notification_center_tab_strip_button.h"

#include <utility>

#include "base/notimplemented.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/vector_icon_types.h"

namespace agents {

AgentNotificationCenterTabStripButton::AgentNotificationCenterTabStripButton(
    BrowserWindowInterface* browser,
    PressedCallback callback,
    base::RepeatingClosure press_started_callback)
    : TabStripControlButton(browser,
                            std::move(callback),
                            gfx::VectorIcon::EmptyIcon()),
      AgentNotificationCenterButtonBase(std::move(press_started_callback)) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

AgentNotificationCenterTabStripButton::
    ~AgentNotificationCenterTabStripButton() = default;

void AgentNotificationCenterTabStripButton::UpdateButtonBorder(
    const gfx::Insets& border_insets) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

views::LabelButton* AgentNotificationCenterTabStripButton::GetLabelButton() {
  return this;
}

gfx::Size AgentNotificationCenterTabStripButton::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  return TabStripControlButton::CalculatePreferredSize(available_size);
}

int AgentNotificationCenterTabStripButton::GetCornerRadius() const {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  return TabStripControlButton::GetCornerRadius();
}

void AgentNotificationCenterTabStripButton::UpdateIcon() {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

void AgentNotificationCenterTabStripButton::UpdateColors() {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  TabStripControlButton::UpdateColors();
}

void AgentNotificationCenterTabStripButton::Layout(PassKey) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

void AgentNotificationCenterTabStripButton::AddedToWidget() {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  TabStripControlButton::AddedToWidget();
}

void AgentNotificationCenterTabStripButton::RemovedFromWidget() {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  TabStripControlButton::RemovedFromWidget();
}

void AgentNotificationCenterTabStripButton::VisibilityChanged(
    views::View* starting_from,
    bool is_visible) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  TabStripControlButton::VisibilityChanged(starting_from, is_visible);
}

void AgentNotificationCenterTabStripButton::OnThemeChanged() {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  TabStripControlButton::OnThemeChanged();
}

bool AgentNotificationCenterTabStripButton::OnMousePressed(
    const ui::MouseEvent& event) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  return TabStripControlButton::OnMousePressed(event);
}

void AgentNotificationCenterTabStripButton::OnGestureEvent(
    ui::GestureEvent* event) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  TabStripControlButton::OnGestureEvent(event);
}

void AgentNotificationCenterTabStripButton::NotifyClick(
    const ui::Event& event) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  TabStripControlButton::NotifyClick(event);
}

int AgentNotificationCenterTabStripButton::GetStatusIconSize() const {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  return 0;
}

ui::ColorId AgentNotificationCenterTabStripButton::GetStatusIconColorId() {
  return GetForegroundColor();
}

BEGIN_METADATA(AgentNotificationCenterTabStripButton)
END_METADATA

}  // namespace agents
