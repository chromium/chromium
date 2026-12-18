// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_NOTIFICATION_CENTER_TAB_STRIP_BUTTON_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_NOTIFICATION_CENTER_TAB_STRIP_BUTTON_H_

#include <optional>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_button_base.h"
#include "chrome/browser/ui/views/tabs/tab_strip_control_button.h"
#include "ui/base/metadata/metadata_header_macros.h"

class BrowserWindowInterface;

namespace agents {

// Tab strip variant of the agent notification center button, styled to match
// TabStripGlicButton.
class AgentNotificationCenterTabStripButton
    : public TabStripControlButton,
      public AgentNotificationCenterButtonBase {
  METADATA_HEADER(AgentNotificationCenterTabStripButton, TabStripControlButton)

 public:
  // `callback` runs on click. `press_started_callback` runs on mouse press or
  // tap down, before `callback`.
  AgentNotificationCenterTabStripButton(
      BrowserWindowInterface* browser,
      PressedCallback callback,
      base::RepeatingClosure press_started_callback);
  AgentNotificationCenterTabStripButton(
      const AgentNotificationCenterTabStripButton&) = delete;
  AgentNotificationCenterTabStripButton& operator=(
      const AgentNotificationCenterTabStripButton&) = delete;
  ~AgentNotificationCenterTabStripButton() override;

  // AgentNotificationCenterButtonBase:
  void UpdateButtonBorder(const gfx::Insets& border_insets) override;
  views::LabelButton* GetLabelButton() override;

  // TabStripControlButton:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  int GetCornerRadius() const override;
  void UpdateIcon() override;
  void UpdateColors() override;
  void Layout(PassKey) override;
  void AddedToWidget() override;
  void RemovedFromWidget() override;
  void VisibilityChanged(views::View* starting_from, bool is_visible) override;
  void OnThemeChanged() override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void OnGestureEvent(ui::GestureEvent* event) override;

 protected:
  // TabStripControlButton:
  void NotifyClick(const ui::Event& event) override;

 private:
  // AgentNotificationCenterButtonBase:
  int GetStatusIconSize() const override;
  ui::ColorId GetStatusIconColorId() override;

  void ApplyThemeColorIds();

  const raw_ptr<BrowserWindowInterface> browser_;
  std::optional<bool> using_custom_theme_fallback_;
  bool suppress_color_updates_ = false;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_NOTIFICATION_CENTER_TAB_STRIP_BUTTON_H_
