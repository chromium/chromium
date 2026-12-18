// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_NOTIFICATION_CENTER_TOOLBAR_BUTTON_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_NOTIFICATION_CENTER_TOOLBAR_BUTTON_H_

#include "chrome/browser/ui/views/agents/agent_notification_center_button_base.h"
#include "chrome/browser/ui/views/toolbar/toolbar_button.h"
#include "ui/base/metadata/metadata_header_macros.h"

namespace agents {

// Toolbar variant of the agent notification center button.
class AgentNotificationCenterToolbarButton
    : public ToolbarButton,
      public AgentNotificationCenterButtonBase {
  METADATA_HEADER(AgentNotificationCenterToolbarButton, ToolbarButton)

 public:
  // `callback` runs on click. `press_started_callback` runs on mouse press or
  // tap down, before `callback`.
  AgentNotificationCenterToolbarButton(
      PressedCallback callback,
      base::RepeatingClosure press_started_callback);
  AgentNotificationCenterToolbarButton(
      const AgentNotificationCenterToolbarButton&) = delete;
  AgentNotificationCenterToolbarButton& operator=(
      const AgentNotificationCenterToolbarButton&) = delete;
  ~AgentNotificationCenterToolbarButton() override;

  // AgentNotificationCenterButtonBase:
  views::LabelButton* GetLabelButton() override;

  // ToolbarButton:
  void UpdateIcon() override;
  void Layout(PassKey) override;
  void AddedToWidget() override;
  void RemovedFromWidget() override;
  void VisibilityChanged(views::View* starting_from, bool is_visible) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void OnGestureEvent(ui::GestureEvent* event) override;

 private:
  // AgentNotificationCenterButtonBase:
  int GetStatusIconSize() const override;
  ui::ColorId GetStatusIconColorId() override;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_NOTIFICATION_CENTER_TOOLBAR_BUTTON_H_
