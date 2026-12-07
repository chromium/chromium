// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_FLYOUT_BUBBLE_CONTROLLER_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_FLYOUT_BUBBLE_CONTROLLER_H_

#include <memory>
#include <optional>

#include "base/memory/raw_ptr.h"
#include "extensions/common/extension_id.h"

class BrowserWindowInterface;
class WebUIBubbleManager;

namespace views {
class View;
}  // namespace views

namespace agents {

// Shows the chrome://agents-flyout.top-chrome WebUI for an agent in a bubble.
// There is at most one flyout per window, so showing the flyout for one agent
// replaces the flyout for any other. The anchor is supplied by the caller so
// this is independent of where the agents' entry points live.
class AgentFlyoutBubbleController {
 public:
  explicit AgentFlyoutBubbleController(BrowserWindowInterface* browser);
  AgentFlyoutBubbleController(const AgentFlyoutBubbleController&) = delete;
  AgentFlyoutBubbleController& operator=(const AgentFlyoutBubbleController&) =
      delete;
  ~AgentFlyoutBubbleController();

  // Shows the flyout for the agent backed by `extension_id`, anchored to
  // `anchor`. Does nothing if that agent's flyout is already showing.
  void Show(views::View* anchor, const extensions::ExtensionId& extension_id);

  // Closes the flyout if it is showing.
  void Close();

  bool IsShowing() const;

  // The agent whose flyout is showing or was last shown, if any.
  const std::optional<extensions::ExtensionId>& extension_id() const {
    return extension_id_;
  }

  WebUIBubbleManager* bubble_manager_for_testing() {
    return bubble_manager_.get();
  }

 private:
  const raw_ptr<BrowserWindowInterface> browser_;
  std::optional<extensions::ExtensionId> extension_id_;
  // Created for `extension_id_`, since the agent is part of the WebUI URL.
  std::unique_ptr<WebUIBubbleManager> bubble_manager_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_FLYOUT_BUBBLE_CONTROLLER_H_
