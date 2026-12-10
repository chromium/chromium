// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TOOLBAR_BUTTONS_CONTAINER_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TOOLBAR_BUTTONS_CONTAINER_H_

#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"
#include "extensions/common/extension_id.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view.h"

class BrowserWindowInterface;

namespace agents {

class AgentToolbarButton;

// Holds one AgentToolbarButton per agent, and the window's agent flyout so
// that at most one flyout is open or loading at a time. Self-contained so that
// it can be placed anywhere in the browser chrome.
class AgentToolbarButtonsContainer : public views::View,
                                     public AgentService::Observer {
  METADATA_HEADER(AgentToolbarButtonsContainer, views::View)

 public:
  AgentToolbarButtonsContainer(BrowserWindowInterface* browser,
                               AgentService& agent_service);
  AgentToolbarButtonsContainer(const AgentToolbarButtonsContainer&) = delete;
  AgentToolbarButtonsContainer& operator=(const AgentToolbarButtonsContainer&) =
      delete;
  ~AgentToolbarButtonsContainer() override;

  // Shows the flyout for `button`'s agent, anchored to `button`, replacing any
  // other agent's flyout, and marks that agent's completed conversations seen.
  // The flyout doesn't take focus, and closes when the pointer leaves both
  // `button` and the flyout.
  void ShowFlyout(AgentToolbarButton* button);

  // Marks all unseen completed conversations for `extension_id` as seen.
  void MarkConversationsSeen(const extensions::ExtensionId& extension_id);

  // Closes the flyout if it is showing.
  void CloseFlyout();

  // Returns whether this container currently hosts a button for `extension_id`.
  bool HasButtonFor(const extensions::ExtensionId& extension_id) const;

  // Marks `extension_id`'s button as having an active side panel, clearing any
  // previously active button. Pass std::nullopt to clear all buttons.
  void SetActiveSidePanelExtensionId(
      std::optional<extensions::ExtensionId> extension_id);

  // Clears the active side panel state if it currently matches `extension_id`.
  void ClearActiveSidePanelExtensionId(
      const extensions::ExtensionId& extension_id);

  AgentFlyoutBubbleController& flyout_for_testing() { return flyout_; }

  // views::View:
  void VisibilityChanged(views::View* starting_from, bool is_visible) override;
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;

 private:
  // Closes the flyout and cancels pending hovers if the buttons aren't drawn,
  // e.g. because the toolbar ran out of space, so that the flyout never
  // anchors to an invisible button.
  void MaybeCloseFlyoutWhenHidden();

  // AgentService::Observer:
  void OnAgentsChanged() override;

  // Recreates the buttons if the set of agents changed, and otherwise updates
  // them in place so that an open flyout isn't disturbed.
  void UpdateButtons();

  // Applies `active_side_panel_extension_id_` to all current buttons.
  void UpdateActiveSidePanelButton();

  const raw_ptr<BrowserWindowInterface> browser_;
  const raw_ref<AgentService> agent_service_;
  AgentFlyoutBubbleController flyout_;
  std::optional<extensions::ExtensionId> active_side_panel_extension_id_;
  base::ScopedObservation<AgentService, AgentService::Observer>
      agent_service_observation_{this};
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TOOLBAR_BUTTONS_CONTAINER_H_
