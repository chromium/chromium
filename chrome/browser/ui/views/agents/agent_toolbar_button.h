// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TOOLBAR_BUTTON_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TOOLBAR_BUTTON_H_

#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/ui/views/toolbar/toolbar_button.h"
#include "extensions/common/extension_id.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/models/image_model.h"

class BrowserWindowInterface;

namespace agents {

class AgentToolbarButtonsContainer;

// Toolbar entry point for a single agent. Clicking opens the agent's website
// in a new tab (or closes the agent's side panel when it is open); hovering
// shows the agent's flyout. Renders a spinning ring while the agent is working
// and a corner badge for unseen completed requests or requests needing user
// input.
class AgentToolbarButton : public ToolbarButton {
  METADATA_HEADER(AgentToolbarButton, ToolbarButton)

 public:
  // How long the pointer must rest on the button before the flyout shows.
  static constexpr base::TimeDelta kHoverDelay = base::Milliseconds(300);

  // `container` owns this button and the window's agent flyout.
  AgentToolbarButton(BrowserWindowInterface* browser,
                     const Agent& agent,
                     AgentToolbarButtonsContainer& container);
  AgentToolbarButton(const AgentToolbarButton&) = delete;
  AgentToolbarButton& operator=(const AgentToolbarButton&) = delete;
  ~AgentToolbarButton() override;

  const extensions::ExtensionId& extension_id() const { return extension_id_; }
  Agent::Status status() const { return status_; }

  // Stops a pending hover from showing the flyout.
  void CancelPendingFlyout();

  // Updates the icon, tooltip, accessible name, and status indicator from
  // `agent`, which must be backed by the same extension.
  void UpdateFromAgent(const Agent& agent);

  // Reflects whether this agent's side panel is currently open in the browser
  // window by toggling the button's active highlight.
  void SetSidePanelActive(bool is_active);

  bool is_side_panel_active() const {
    return side_panel_anchor_highlight_.has_value();
  }

  // ToolbarButton:
  void UpdateIcon() override;
  void Layout(PassKey) override;
  void OnThemeChanged() override;
  void OnMouseEntered(const ui::MouseEvent& event) override;
  void OnMouseExited(const ui::MouseEvent& event) override;

  bool IsShowFlyoutTimerRunningForTesting() const {
    return show_flyout_timer_.IsRunning();
  }
  bool IsSpinnerRunningForTesting() const;
  views::View* StatusOverlayForTesting();

 private:
  class StatusOverlayView;

  void ButtonPressed();
  void ShowFlyout();

  const raw_ptr<BrowserWindowInterface> browser_;
  const extensions::ExtensionId extension_id_;
  std::u16string title_;
  ui::ImageModel icon_;
  Agent::Status status_ = Agent::Status::kIdle;
  const raw_ref<AgentToolbarButtonsContainer> container_;
  raw_ptr<StatusOverlayView> status_overlay_ = nullptr;
  base::OneShotTimer show_flyout_timer_;
  std::optional<views::Button::ScopedAnchorHighlight>
      side_panel_anchor_highlight_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TOOLBAR_BUTTON_H_
