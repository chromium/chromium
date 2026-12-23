// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_BUTTONS_CONTAINER_INTERFACE_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_BUTTONS_CONTAINER_INTERFACE_H_

#include <optional>

#include "extensions/common/extension_id.h"

namespace agents {

// Abstract interface for the active container hosting agent entry-point
// buttons, implemented by both the Views and WebUI toolbar containers.
class AgentButtonsContainerInterface {
 public:
  // Returns whether `extension_id` is an agent tracked by `AgentService`, even
  // if its button is currently unpinned.
  virtual bool HandlesAgent(
      const extensions::ExtensionId& extension_id) const = 0;

  virtual const std::optional<extensions::ExtensionId>&
  GetActiveSidePanelExtensionId() const = 0;

  // Marks `extension_id`'s button as having an active side panel, clearing any
  // previously active button. Pass std::nullopt to clear all buttons.
  virtual void SetActiveSidePanelExtensionId(
      std::optional<extensions::ExtensionId> extension_id) = 0;

  // Clears the active side panel state if it currently matches `extension_id`.
  virtual void ClearActiveSidePanelExtensionId(
      const extensions::ExtensionId& extension_id) = 0;

 protected:
  ~AgentButtonsContainerInterface() = default;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_BUTTONS_CONTAINER_INTERFACE_H_
