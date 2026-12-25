// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_BUTTON_BASE_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_BUTTON_BASE_H_

#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/agents/agent.h"
#include "extensions/common/extension_id.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/views/controls/button/button.h"
#include "url/gurl.h"

class BrowserWindowInterface;
class PrefService;

namespace gfx {
class Insets;
class Rect;
}  // namespace gfx

namespace ui {
class Event;
}  // namespace ui

namespace views {
class LabelButton;
class View;
}  // namespace views

namespace agents {

class AgentToolbarButtonsContainer;

// Shared base class for an agent entry-point button, inherited by both
// `AgentToolbarButton` (toolbar) and `AgentTabStripButton` (horizontal tab
// strip). Handles hover flyouts, click activation, active side-panel highlight,
// status-aware tooltips/accessibility names, and the working-ring / status
// badge overlay.
class AgentButtonBase {
 public:
  AgentButtonBase(BrowserWindowInterface* browser,
                  const Agent& agent,
                  AgentToolbarButtonsContainer& container);
  AgentButtonBase(const AgentButtonBase&) = delete;
  AgentButtonBase& operator=(const AgentButtonBase&) = delete;
  virtual ~AgentButtonBase();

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

  // Sets whether the status indicator is shown while the agent isn't idle.
  void SetShowStatusIndicator(bool show);

  bool is_side_panel_active() const {
    return side_panel_anchor_highlight_.has_value();
  }

  bool IsShowFlyoutTimerRunningForTesting() const {
    return show_flyout_timer_.IsRunning();
  }
  bool IsSpinnerRunningForTesting() const;
  views::View* StatusOverlayForTesting();

  // Updates outer border insets for button styles that vertically align with
  // tab strip controls. No-op for toolbar buttons.
  virtual void UpdateButtonBorder(const gfx::Insets& border_insets) {}

  virtual views::LabelButton* GetLabelButton() = 0;

 protected:
  void InitLabelButton();
  void DestroyStatusOverlay();
  void UpdateStatusOverlayBounds();
  void ScheduleStatusOverlayPaint();
  void HandleMouseEntered();
  void HandleMouseExited();
  void HandlePressStarted();
  void HandleButtonPressed(const ui::Event& event);

  virtual void UpdateAgentIcon() = 0;
  // Returns the bounds within `GetLabelButton()` over which the status overlay
  // paints (full local bounds for toolbar buttons; contents bounds excluding
  // outer vertical frame insets for tab strip buttons).
  virtual gfx::Rect GetStatusOverlayBounds() const = 0;
  // Returns the background ColorId painted behind the status overlay halo so
  // badges and spinner dots remain legible over arbitrary agent icons.
  virtual ui::ColorId GetStatusOverlayHaloColorId() = 0;

  BrowserWindowInterface* browser() const { return browser_; }
  const ui::ImageModel& icon() const { return icon_; }

 private:
  class StatusOverlayView;

  const PrefService* GetPrefs() const;
  void OnHoverTimerFired();
  void ShowFlyoutForHover();
  // Shows the status overlay iff `show_status_indicator_` and the agent isn't
  // idle.
  void UpdateStatusOverlayVisibility();

  const raw_ptr<BrowserWindowInterface> browser_;
  const extensions::ExtensionId extension_id_;
  std::u16string title_;
  std::u16string badge_tooltip_;
  GURL flyout_url_;
  bool flyout_disabled_ = false;
  ui::ImageModel icon_;
  Agent::Status status_ = Agent::Status::kIdle;
  const raw_ref<AgentToolbarButtonsContainer> container_;
  raw_ptr<StatusOverlayView> status_overlay_ = nullptr;
  bool show_status_indicator_ = true;
  base::OneShotTimer show_flyout_timer_;
  std::optional<views::Button::ScopedAnchorHighlight>
      side_panel_anchor_highlight_;
  bool suppress_next_flyout_toggle_ = false;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_BUTTON_BASE_H_
