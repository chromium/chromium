// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TOOLBAR_BUTTONS_CONTAINER_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TOOLBAR_BUTTONS_CONTAINER_H_

#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agents/agent_notification_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/views/agents/agent_buttons_container_interface.h"
#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"
#include "components/prefs/pref_change_registrar.h"
#include "extensions/common/extension_id.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/view.h"

class BrowserWindowInterface;

namespace ui {
class Event;
}  // namespace ui

namespace views {
class BoxLayout;
}  // namespace views

namespace agents {

class AgentButtonBase;
class AgentNotificationCenterButtonBase;

// Holds one agent button per agent, and the window's agent flyout so that at
// most one flyout is open or loading at a time. Self-contained so that it can
// be placed in either the toolbar or the horizontal tab strip.
class AgentToolbarButtonsContainer : public views::View,
                                     public AgentService::Observer,
                                     public AgentButtonsContainerInterface,
                                     public AgentNotificationManager::Observer {
  METADATA_HEADER(AgentToolbarButtonsContainer, views::View)

 public:
  enum class Style {
    kToolbar,
    kTabStrip,
  };

  // Which end of the agent buttons the notification center button sits at.
  enum class NotificationCenterButtonEdge {
    kLeading,
    kTrailing,
  };

  AgentToolbarButtonsContainer(BrowserWindowInterface* browser,
                               AgentService& agent_service,
                               Style style = Style::kToolbar);
  AgentToolbarButtonsContainer(const AgentToolbarButtonsContainer&) = delete;
  AgentToolbarButtonsContainer& operator=(const AgentToolbarButtonsContainer&) =
      delete;
  ~AgentToolbarButtonsContainer() override;

  // Controls whether this container is allowed to be shown when agents exist.
  // Used to keep the toolbar and tab strip containers mutually exclusive.
  void SetCanShow(bool can_show);
  bool can_show() const { return can_show_; }

  // Applies vertical border insets (and matching between-button spacing) for
  // tab strip buttons so they align with TabStripGlicButton.
  void UpdateButtonBorders(const gfx::Insets& border_insets);

  // Sets the bubble arrow alignment used by the flyout bubble.
  void SetFlyoutArrow(views::BubbleBorder::Arrow arrow);

  // Moves the notification center button to `edge`.
  void SetNotificationCenterButtonEdge(NotificationCenterButtonEdge edge);

  // Shows the flyout for `button`'s agent, anchored to `button`, replacing any
  // other agent's flyout.
  // When `persistent` is false, the flyout doesn't take focus and closes when
  // the pointer leaves both `button` and the flyout. When `persistent` is true,
  // it stays open until explicitly dismissed.
  void ShowFlyout(AgentButtonBase* button, bool persistent = false);

  // Toggles the persistent flyout for `button`'s agent. If a hover flyout is
  // currently showing for this agent, promotes it to persistent instead of
  // closing it.
  void ToggleFlyout(AgentButtonBase* button);

  // Returns whether a persistent flyout is currently showing for
  // `extension_id`, or was just dismissed by losing focus (e.g. on mouse press
  // over the anchor button).
  bool IsPersistentFlyoutShowingOrRecentlyDismissed(
      const extensions::ExtensionId& extension_id) const;

  AgentService& agent_service() { return *agent_service_; }

  // Forwards a flyout action (such as starting a new conversation or chatting
  // about the active tab) to the agent's extension.
  void NotifyFlyoutAction(const extensions::ExtensionId& extension_id,
                          const AgentService::FlyoutAction& action);

  // Forwards an entry-point action on the agent's toolbar/tabstrip icon to
  // `chrome.agent.action.onEntryPointAction`.
  void NotifyEntryPointAction(const extensions::ExtensionId& extension_id,
                              const AgentService::EntryPointAction& action);

  // Marks all unseen completed and failed conversations for `extension_id` as
  // seen.
  void MarkConversationsSeen(const extensions::ExtensionId& extension_id);

  // Cancels any pending hover flyout timers across all buttons and closes the
  // flyout if it is showing.
  void CloseFlyout();

  // Closes the flyout if it is currently showing for `extension_id`.
  void CloseFlyoutForAgent(const extensions::ExtensionId& extension_id);

  // AgentButtonsContainerInterface:
  bool HandlesAgent(const extensions::ExtensionId& extension_id) const override;
  const std::optional<extensions::ExtensionId>& GetActiveSidePanelExtensionId()
      const override;
  void SetActiveSidePanelExtensionId(
      std::optional<extensions::ExtensionId> extension_id) override;
  void ClearActiveSidePanelExtensionId(
      const extensions::ExtensionId& extension_id) override;

  AgentFlyoutBubbleController& flyout_for_testing() { return flyout_; }

  // views::View:
  void VisibilityChanged(views::View* starting_from, bool is_visible) override;
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;

 private:
  // Updates container visibility from `can_show_` and whether any agent button
  // or the notification center button is visible.
  void UpdateVisibility();

  // Closes the flyout and cancels pending hovers if the buttons aren't drawn,
  // e.g. when switching between the toolbar and tab strip or running out of
  // space, so that the flyout never anchors to an invisible button.
  void MaybeCloseFlyoutWhenHidden();

  // AgentService::Observer:
  void OnAgentsChanged() override;

  // AgentNotificationManager::Observer:
  void OnNotificationsChanged(
      const extensions::ExtensionId& extension_id) override;

  // Reconciles child buttons with `agent_service_->agents()` in place, keeping
  // surviving buttons intact while closing a single-agent flyout only when its
  // owning agent is removed.
  void UpdateButtons();

  // Applies `active_side_panel_extension_id_` to all current buttons.
  void UpdateActiveSidePanelButton();

  // Returns whether a persistent flyout is currently showing for `target`, or
  // was just dismissed by losing focus.
  bool IsPersistentFlyoutShowingOrRecentlyDismissed(
      const AgentFlyoutBubbleController::Target& target) const;

  // Moves the notification center button to `notification_center_button_edge_`.
  void UpdateNotificationCenterButtonPosition();

  // Shows the notification center button with the summary of all agents'
  // conversations, or hides it when there is nothing to report.
  void UpdateNotificationCenterButton();

  // Applies the notification center button preference: shows either the
  // notification center button or each agent button's status indicator.
  void UpdateNotificationCenterButtonPreference();

  // Records whether the next click on the notification center button should
  // close the all-agents flyout instead of toggling it.
  void HandleNotificationCenterButtonPressStarted();

  // Toggles the all-agents flyout anchored to the notification center button.
  void HandleNotificationCenterButtonPressed(const ui::Event& event);

  // Returns whether `extension_id`'s button should be visible (pinned or
  // active side panel).
  bool ShouldShowAgentButton(const extensions::ExtensionId& extension_id) const;

  // Updates each agent button's visibility from pin state and active side
  // panel state without rebuilding sibling buttons.
  void UpdateButtonVisibilities();

  const raw_ptr<BrowserWindowInterface> browser_;
  const raw_ref<AgentService> agent_service_;
  const Style style_;
  raw_ptr<views::BoxLayout> layout_manager_ = nullptr;
  bool can_show_ = true;
  gfx::Insets button_border_insets_;
  // Non-owning pointers to the child views owned by this View. Cleared before
  // removing child views.
  std::vector<raw_ptr<AgentButtonBase>> buttons_;
  // Child view showing a status across all agents' conversations. Cleared
  // before RemoveAllChildViews().
  raw_ptr<AgentNotificationCenterButtonBase> notification_center_button_ =
      nullptr;
  NotificationCenterButtonEdge notification_center_button_edge_ =
      NotificationCenterButtonEdge::kLeading;
  bool suppress_next_notification_center_toggle_ = false;
  // Whether the notification center button preference is on. When it is off,
  // each agent button shows its own status indicator instead.
  bool show_notification_center_button_ = false;
  PrefChangeRegistrar pref_change_registrar_;
  AgentFlyoutBubbleController flyout_;
  std::optional<extensions::ExtensionId> active_side_panel_extension_id_;
  base::ScopedObservation<AgentService, AgentService::Observer>
      agent_service_observation_{this};
  base::ScopedObservation<AgentNotificationManager,
                          AgentNotificationManager::Observer>
      notification_manager_observation_{this};
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TOOLBAR_BUTTONS_CONTAINER_H_
