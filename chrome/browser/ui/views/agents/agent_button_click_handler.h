// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_BUTTON_CLICK_HANDLER_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_BUTTON_CLICK_HANDLER_H_

#include "base/functional/function_ref.h"
#include "extensions/common/extension_id.h"

class BrowserWindowInterface;

namespace agents {

class AgentService;

struct AgentButtonClickParams {
  bool is_side_panel_active = false;
  // When true and the configured left-click action opens the flyout, closes
  // the flyout instead of toggling it open. Callers must gate this to mouse
  // and gesture events so keyboard activation still opens the flyout.
  bool suppress_flyout_toggle = false;
  bool flyout_disabled = false;
};

// Runs the click action for an agent entry-point button. When
// `params.is_side_panel_active` is true, closes the flyout, marks conversations
// seen, and closes the side panel (falling through to the configured left-click
// action if `SidePanelUI::From(browser)` returns null). Otherwise, follows the
// configured left-click action: toggles the flyout (or emits a click
// entry-point action when `params.flyout_disabled` is true, or closes it when
// `params.suppress_flyout_toggle` is true) or emits the configured flyout and
// entry-point actions via `agent_service`. Callers must cancel any pending
// hover timer before calling.
void DispatchAgentButtonClick(BrowserWindowInterface* browser,
                              AgentService& agent_service,
                              const extensions::ExtensionId& extension_id,
                              const AgentButtonClickParams& params,
                              base::FunctionRef<void()> close_flyout,
                              base::FunctionRef<void()> toggle_flyout);

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_BUTTON_CLICK_HANDLER_H_
