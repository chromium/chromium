// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_NOTIFICATION_CENTER_BUTTON_BASE_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_NOTIFICATION_CENTER_BUTTON_BASE_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/agents/agent.h"
#include "ui/color/color_id.h"

namespace gfx {
class Insets;
class Rect;
}  // namespace gfx

namespace views {
class LabelButton;
class Throbber;
}  // namespace views

namespace agents {

struct AgentConversationSummary;

// Shared base class for the button that shows a single status across all
// agents' conversations, inherited by AgentNotificationCenterToolbarButton and
// AgentNotificationCenterTabStripButton.
class AgentNotificationCenterButtonBase {
 public:
  explicit AgentNotificationCenterButtonBase(
      base::RepeatingClosure press_started_callback);
  AgentNotificationCenterButtonBase(const AgentNotificationCenterButtonBase&) =
      delete;
  AgentNotificationCenterButtonBase& operator=(
      const AgentNotificationCenterButtonBase&) = delete;
  virtual ~AgentNotificationCenterButtonBase();

  // Returns the status currently shown by the button. The button uses its own
  // priority order (kNeedsHumanInput for needs-input and unseen failed
  // conversations, kOngoing, kUnseenCompleted, kIdle), which differs from
  // Agent::GetStatus() and never returns kFailed. It counts only unseen
  // failures and finished conversations via AgentConversationSummary.
  Agent::Status GetDisplayState() const;

  // Updates the icon, label, and tooltip from `summary`.
  void UpdateFromSummary(const AgentConversationSummary& summary);

  // Updates outer border insets for button styles that vertically align with
  // tab strip controls. No-op for toolbar buttons.
  virtual void UpdateButtonBorder(const gfx::Insets& border_insets) {}

  // Returns this button as a LabelButton.
  virtual views::LabelButton* GetLabelButton() = 0;

 protected:
  // Adds the spinner to the button. Called from subclass constructors.
  void InitLabelButton();

  // Sets the button's icon for the current status, and colors the icon and
  // spinner with GetStatusIconColorId().
  void UpdateStatusIcon();

  // Centers the spinner in `icon_bounds`, the bounds of the button's icon.
  void LayoutSpinner(const gfx::Rect& icon_bounds);

  // Runs the press started callback.
  void HandlePressStarted();

  // Shows the spinner while working, and runs it only while the button is
  // drawn.
  void UpdateSpinnerAnimation();

  // Stops the spinner animation unconditionally.
  void StopSpinnerAnimation();

  // Returns the size of the status icon.
  virtual int GetStatusIconSize() const = 0;

  // Returns the color of the status icon and spinner.
  virtual ui::ColorId GetStatusIconColorId() = 0;

 private:
  const base::RepeatingClosure press_started_callback_;
  Agent::Status display_state_ = Agent::Status::kIdle;
  raw_ptr<views::Throbber> spinner_ = nullptr;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_NOTIFICATION_CENTER_BUTTON_BASE_H_
