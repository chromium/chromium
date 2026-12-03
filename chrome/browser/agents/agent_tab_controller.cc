// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_tab_controller.h"

#include "components/tabs/public/tab_interface.h"

namespace agents {

DEFINE_USER_DATA(AgentTabController);

// static
AgentTabController* AgentTabController::From(tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

AgentTabController::AgentTabController(tabs::TabInterface& tab)
    : scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {}

AgentTabController::~AgentTabController() = default;

}  // namespace agents
