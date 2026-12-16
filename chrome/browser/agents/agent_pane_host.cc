// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_pane_host.h"

#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"

namespace agents {

DEFINE_USER_DATA(AgentPaneHost);

// static
AgentPaneHost* AgentPaneHost::From(BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

AgentPaneHost::AgentPaneHost(ui::UnownedUserDataHost& host)
    : scoped_unowned_user_data_(host, *this) {}

AgentPaneHost::~AgentPaneHost() = default;

}  // namespace agents
