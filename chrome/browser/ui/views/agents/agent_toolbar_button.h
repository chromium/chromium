// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TOOLBAR_BUTTON_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TOOLBAR_BUTTON_H_

#include "chrome/browser/ui/views/agents/agent_button_base.h"
#include "chrome/browser/ui/views/toolbar/toolbar_button.h"
#include "ui/base/metadata/metadata_header_macros.h"

class BrowserWindowInterface;

namespace agents {

struct Agent;
class AgentToolbarButtonsContainer;

// Toolbar entry point for a single agent. Clicking opens the agent's website
// in a new tab (or closes the agent's side panel when it is open); hovering
// shows the agent's flyout. Renders a spinning ring while the agent is working
// and a corner badge for unseen completed requests or requests needing user
// input.
class AgentToolbarButton : public ToolbarButton, public AgentButtonBase {
  METADATA_HEADER(AgentToolbarButton, ToolbarButton)

 public:
  // `container` owns this button and the window's agent flyout.
  AgentToolbarButton(BrowserWindowInterface* browser,
                     const Agent& agent,
                     AgentToolbarButtonsContainer& container);
  AgentToolbarButton(const AgentToolbarButton&) = delete;
  AgentToolbarButton& operator=(const AgentToolbarButton&) = delete;
  ~AgentToolbarButton() override;

  // AgentButtonBase:
  views::LabelButton* GetLabelButton() override;

  // ToolbarButton:
  void UpdateIcon() override;
  void Layout(PassKey) override;
  void OnThemeChanged() override;
  void OnMouseEntered(const ui::MouseEvent& event) override;
  void OnMouseExited(const ui::MouseEvent& event) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void OnGestureEvent(ui::GestureEvent* event) override;

 private:
  // AgentButtonBase:
  void UpdateAgentIcon() override;
  gfx::Rect GetStatusOverlayBounds() const override;
  ui::ColorId GetStatusOverlayHaloColorId() override;

  void ButtonPressed(const ui::Event& event);
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TOOLBAR_BUTTON_H_
