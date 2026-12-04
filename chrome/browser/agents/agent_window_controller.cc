// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_window_controller.h"

#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "content/public/browser/page_navigator.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"

namespace agents {

DEFINE_USER_DATA(AgentWindowController);

// static
AgentWindowController* AgentWindowController::From(
    BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

AgentWindowController::AgentWindowController(BrowserWindowInterface& browser,
                                             AgentService& agent_service)
    : browser_(browser),
      agent_service_(agent_service),
      scoped_unowned_user_data_(browser.GetUnownedUserDataHost(), *this) {}

AgentWindowController::~AgentWindowController() = default;

void AgentWindowController::OpenAgentWebsite(
    const extensions::ExtensionId& extension_id) {
  const Agent* agent = agent_service_->GetAgent(extension_id);
  // The URL is agent-provided. Only allow web URLs so an agent can't trigger
  // chrome://, file:// or external protocol navigations.
  if (!agent || !agent->website_url.is_valid() ||
      !agent->website_url.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  // Open as a browser-initiated navigation, like the Home button, so the tab
  // doesn't join the active tab's group or get captured by an installed app.
  browser_->OpenURL(content::OpenURLParams::CreateBrowserInitiated(
                        agent->website_url,
                        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                        ui::PAGE_TRANSITION_AUTO_BOOKMARK),
                    /*navigation_handle_callback=*/{});
}

}  // namespace agents
