// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_window_controller.h"

#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"

namespace agents {

DEFINE_USER_DATA(AgentWindowController);

// static
AgentWindowController* AgentWindowController::From(
    BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

AgentWindowController::AgentWindowController(BrowserWindowInterface& browser)
    : scoped_unowned_user_data_(browser.GetUnownedUserDataHost(), *this) {}

AgentWindowController::~AgentWindowController() = default;

}  // namespace agents
