// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_WINDOW_CONTROLLER_H_
#define CHROME_BROWSER_AGENTS_AGENT_WINDOW_CONTROLLER_H_

#include "base/memory/raw_ref.h"
#include "extensions/common/extension_id.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;

namespace agents {

class AgentService;

// Window-scoped controller for agents UI.
class AgentWindowController {
 public:
  DECLARE_USER_DATA(AgentWindowController);

  static AgentWindowController* From(BrowserWindowInterface* browser);

  AgentWindowController(BrowserWindowInterface& browser,
                        AgentService& agent_service);
  AgentWindowController(const AgentWindowController&) = delete;
  AgentWindowController& operator=(const AgentWindowController&) = delete;
  ~AgentWindowController();

  // Opens the website of the agent backed by `extension_id` in a new
  // foreground tab. Does nothing if there is no such agent or its website URL
  // is neither a valid http(s) URL nor a page of the agent's own extension.
  // TODO(erikchen): Temporary entry point for prototyping. Agents will open in
  // the side panel instead.
  void OpenAgentWebsite(const extensions::ExtensionId& extension_id);

 private:
  const raw_ref<BrowserWindowInterface> browser_;
  // Safe because the profile-scoped AgentService outlives browser windows.
  const raw_ref<AgentService> agent_service_;

  ui::ScopedUnownedUserData<AgentWindowController> scoped_unowned_user_data_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_WINDOW_CONTROLLER_H_
