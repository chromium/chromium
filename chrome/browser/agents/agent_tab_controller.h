// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_TAB_CONTROLLER_H_
#define CHROME_BROWSER_AGENTS_AGENT_TAB_CONTROLLER_H_

#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace agents {

// Tab-scoped controller for agents UI. Currently a stub.
class AgentTabController {
 public:
  DECLARE_USER_DATA(AgentTabController);

  static AgentTabController* From(tabs::TabInterface* tab);

  explicit AgentTabController(tabs::TabInterface& tab);
  AgentTabController(const AgentTabController&) = delete;
  AgentTabController& operator=(const AgentTabController&) = delete;
  ~AgentTabController();

 private:
  ui::ScopedUnownedUserData<AgentTabController> scoped_unowned_user_data_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_TAB_CONTROLLER_H_
