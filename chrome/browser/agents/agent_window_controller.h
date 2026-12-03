// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_WINDOW_CONTROLLER_H_
#define CHROME_BROWSER_AGENTS_AGENT_WINDOW_CONTROLLER_H_

#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;

namespace agents {

// Window-scoped controller for agents UI. Currently a stub.
class AgentWindowController {
 public:
  DECLARE_USER_DATA(AgentWindowController);

  static AgentWindowController* From(BrowserWindowInterface* browser);

  explicit AgentWindowController(BrowserWindowInterface& browser);
  AgentWindowController(const AgentWindowController&) = delete;
  AgentWindowController& operator=(const AgentWindowController&) = delete;
  ~AgentWindowController();

 private:
  ui::ScopedUnownedUserData<AgentWindowController> scoped_unowned_user_data_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_WINDOW_CONTROLLER_H_
